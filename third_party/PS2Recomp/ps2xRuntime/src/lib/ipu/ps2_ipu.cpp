// PS2 IPU (MPEG-2 macroblock decoder), written for PS2Recomp from the MPEG-2 specification
// (ISO/IEC 13818-2) and the documented IPU register/command interface.
//
// Model:
//  - IN FIFO: stream bytes in memory order, read MSB first. It is filled lazily from DMA
//    channel 4 (TO_IPU): commands pull more quadwords when they need bits, and idle top-up
//    keeps up to 8 quadwords buffered, like the hardware FIFO.
//  - Commands run to completion transactionally: if the input runs dry, the bit position
//    and DC predictors roll back and the command retries when more data arrives (next
//    channel-4 kick). Output is committed only when a command completes.
//  - OUT FIFO: drained to RAM through DMA channel 3 (FROM_IPU) while it runs. BUSY stays set
//    while more than 8 quadwords of output are pending (the hardware OUT FIFO size).
// REO_IPU_LOG=1 logs commands.
#include "ipu/ps2_ipu.h"
#include "ipu/ps2_ipu_native.h"
#include <atomic>
#include "ipu/ps2_ipu_vlc.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <limits>
#include <stdexcept>
#if defined(_M_X64) || defined(__SSE2__)
#include <emmintrin.h>
#endif

namespace ps2_ipu
{
    // Heartbeat diagnostics: commands issued (CSC = one converted movie frame).
    std::atomic<uint32_t> g_dbgCsc{0u};
    std::atomic<uint32_t> g_dbgBdec{0u};
    namespace
    {
        using namespace ps2_ipu_vlc;

        constexpr uint32_t IPU_CMD = 0x10002000u;
        constexpr uint32_t IPU_CTRL = 0x10002010u;
        constexpr uint32_t IPU_BP = 0x10002020u;
        constexpr uint32_t IPU_TOP = 0x10002030u;
        constexpr uint32_t IPU_OUT_FIFO = 0x10007000u;
        constexpr uint32_t IPU_IN_FIFO = 0x10007010u;
        constexpr uint32_t D3 = 0x1000B000u; // FROM_IPU
        constexpr uint32_t D4 = 0x1000B400u; // TO_IPU
        constexpr uint32_t CHCR_STR = 0x100u;

        constexpr uint32_t CTRL_ECD = 1u << 14;
        constexpr uint32_t CTRL_SCD = 1u << 15;
        constexpr uint32_t CTRL_RST = 1u << 30;

        enum Cmd : uint32_t
        {
            BCLR = 0,
            IDEC = 1,
            BDEC = 2,
            VDEC = 3,
            FDEC = 4,
            SETIQ = 5,
            SETVQ = 6,
            CSC = 7,
            PACK = 8,
            SETTH = 9,
        };

        struct NeedData
        {
        };
        struct VlcError
        {
        };

        Host g_host;
        bool g_log = std::getenv("REO_IPU_LOG") != nullptr;

        std::vector<uint8_t> g_in;   // IN FIFO bytes
        int64_t g_bitPos = 0;        // bit position from the start of g_in
        ps2_ipu_native::Binding g_nativeInput;
        uint64_t g_nativeFirstByte=0,g_nativeDmaSerial=0;
        bool g_nativeFirstKnown=false,g_nativeUntracked=false;
        void resetNativeInputView(){g_nativeFirstByte=0;g_nativeFirstKnown=false;g_nativeUntracked=false;}
        std::vector<uint8_t> g_out;  // OUT FIFO bytes
        uint32_t g_ctrl = 0;
        uint32_t g_cmdCode = 0;
        uint32_t g_cmdSerial = 0; // diagnostics: increments per command write
        bool g_cmdPending = false;
        uint32_t g_lastCmd = 0xFFFFFFFFu;
        uint32_t g_result = 0;
        int32_t g_dc[3] = {128, 128, 128};
        uint8_t g_iqIntra[64];       // natural order
        uint8_t g_iqNonIntra[64];
        uint16_t g_vqclut[16] = {};
        uint32_t g_th0 = 0, g_th1 = 0;
        uint32_t g_inWordAcc = 0;    // IN FIFO 32-bit writes accumulate into quadwords
        uint8_t g_inWordBuf[16];

        // ---- DMA channel 4 (TO_IPU) chain state ----
        bool g_d4End = false;
        uint32_t g_d4Stack[2];
        int g_d4Sp = 0;

        const uint8_t kZigZag[64] = {
            0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5,
            12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28,
            35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
            58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};
        const uint8_t kAlternate[64] = {
            0, 8, 16, 24, 1, 9, 2, 10, 17, 25, 32, 40, 48, 56, 57, 49,
            41, 33, 26, 18, 3, 11, 4, 12, 19, 27, 34, 42, 50, 58, 35, 43,
            51, 59, 20, 28, 5, 13, 6, 14, 21, 29, 36, 44, 52, 60, 37, 45,
            53, 61, 22, 30, 7, 15, 23, 31, 38, 46, 54, 62, 39, 47, 55, 63};
        const uint8_t kNonLinearQ[32] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 10, 12, 14, 16, 18, 20, 22,
                                         24, 28, 32, 36, 40, 44, 48, 52, 56, 64, 72, 80, 88, 96, 104, 112};
        // Default intra quantiser matrix (13818-2 6.3.11), natural order.
        const uint8_t kDefaultIntra[64] = {
            8, 16, 19, 22, 26, 27, 29, 34, 16, 16, 22, 24, 27, 29, 34, 37,
            19, 22, 26, 27, 29, 34, 34, 38, 22, 22, 26, 27, 29, 34, 37, 40,
            22, 26, 27, 29, 32, 35, 40, 48, 26, 27, 29, 32, 35, 40, 48, 58,
            26, 27, 29, 34, 38, 46, 56, 69, 27, 29, 35, 38, 46, 56, 69, 83};

        // ---- VLC lookup (16-bit window -> entry index, -1 none) ----
        struct Lut
        {
            std::vector<int16_t> idx;
            int maxLen = 0;
        };

        template <typename E>
        Lut buildLut(const E *e, size_t n)
        {
            Lut l;
            l.idx.assign(65536, -1);
            for (size_t i = 0; i < n; ++i)
            {
                const int len = e[i].len;
                l.maxLen = std::max(l.maxLen, len);
                const uint32_t first = static_cast<uint32_t>(e[i].code) << (16 - len);
                const uint32_t count = 1u << (16 - len);
                for (uint32_t k = 0; k < count; ++k)
                    l.idx[first + k] = static_cast<int16_t>(i);
            }
            return l;
        }

#define REO_IPU_LUT(tab) static const Lut tab##Lut = buildLut(tab, sizeof(tab) / sizeof(tab[0]))

        // ---- bit reader over the IN FIFO ----
        int64_t availBits() { return static_cast<int64_t>(g_in.size()) * 8 - g_bitPos; }

        bool pullQwFromDma4();

        void ensure(int64_t bits)
        {
            while (availBits() < bits)
            {
                if (!pullQwFromDma4())
                    throw NeedData{};
            }
        }

        // Peek up to 32 bits MSB first; bits past the end of the FIFO read as zero.
        uint32_t peekPadded(int n)
        {
            if (g_bitPos >= 0 && n > 0 && n <= 32)
            {
                // A window spans at most five bytes. Retain zero padding at
                // FIFO boundaries without extracting every bit individually.
                const size_t first = static_cast<size_t>(g_bitPos >> 3);
                const unsigned offset = static_cast<unsigned>(g_bitPos & 7);
                const unsigned count = (offset + n + 7) / 8;
                uint64_t window = 0;
                for (unsigned i = 0; i < count; ++i)
                    window = (window << 8) | (first + i < g_in.size() ? g_in[first + i] : 0u);
                return static_cast<uint32_t>((window >> (count * 8 - offset - n)) & ((uint64_t{1} << n) - 1));
            }
            uint32_t v = 0;
            for (int i = 0; i < n; ++i)
            {
                const int64_t p = g_bitPos + i;
                uint32_t bit = 0;
                if (p >= 0 && p < static_cast<int64_t>(g_in.size()) * 8)
                    bit = (g_in[static_cast<size_t>(p >> 3)] >> (7 - (p & 7))) & 1u;
                v = (v << 1) | bit;
            }
            return v;
        }

        uint32_t getBits(int n)
        {
            if (n == 0)
                return 0;
            ensure(n);
            const uint32_t v = peekPadded(n);
            g_bitPos += n;
            return v;
        }

        void advance(int n)
        {
            ensure(n);
            g_bitPos += n;
        }

        // Decode one symbol: pulls data until the code is complete (prefix-free argument:
        // a match whose length fits in the available bits is the real code).
        template <typename E>
        const E &decode(const E *tab, const Lut &lut)
        {
            for (;;)
            {
                const int64_t have = availBits();
                const uint32_t w = peekPadded(16);
                const int16_t i = lut.idx[w];
                if (i >= 0 && tab[i].len <= have)
                {
                    g_bitPos += tab[i].len;
                    return tab[i];
                }
                if (have >= lut.maxLen)
                    throw VlcError{};
                if (!pullQwFromDma4())
                    throw NeedData{};
            }
        }

        // ---- DMA ----
        uint32_t rd(uint32_t a) { return g_host.readIo ? g_host.readIo(a) : 0u; }
        void wr(uint32_t a, uint32_t v)
        {
            if (g_host.writeIo)
                g_host.writeIo(a, v);
        }

        void d4Complete()
        {
            wr(D4, rd(D4) & ~CHCR_STR);
            if (g_host.dmaComplete)
                g_host.dmaComplete(4);
        }

        // Make channel 4 point at a transfer with QWC > 0; false when the channel is idle/done.
        bool d4Prepare()
        {
            for (int guard = 0; guard < 4096; ++guard)
            {
                const uint32_t chcr = rd(D4);
                if (!(chcr & CHCR_STR))
                    return false;
                if (rd(D4 + 0x20) & 0xFFFFu)
                    return true;
                const uint32_t mode = (chcr >> 2) & 3u;
                if (mode != 1u || g_d4End)
                {
                    d4Complete();
                    return false;
                }
                const uint32_t tadr = rd(D4 + 0x30);
                const uint8_t *t = g_host.mem ? g_host.mem(tadr, 16) : nullptr;
                if (!t)
                {
                    d4Complete();
                    return false;
                }
                uint64_t tag;
                std::memcpy(&tag, t, 8);
                const uint32_t qwc = static_cast<uint32_t>(tag & 0xFFFFu);
                const uint32_t id = static_cast<uint32_t>((tag >> 28) & 7u);
                const bool irq = ((tag >> 31) & 1u) != 0;
                const uint32_t addr = static_cast<uint32_t>(tag >> 32) & 0xFFFFFFF0u;
                wr(D4, (chcr & 0xFFFFu) | (static_cast<uint32_t>(tag) & 0xFFFF0000u));
                uint32_t madr = tadr + 16u, ntadr = tadr + 16u;
                switch (id)
                {
                case 0: madr = addr; g_d4End = true; break;                 // refe
                case 1: ntadr = madr + qwc * 16u; break;                     // cnt
                case 2: ntadr = addr; break;                                 // next
                case 3: case 4: madr = addr; break;                          // ref, refs
                case 5:                                                      // call
                    if (g_d4Sp < 2) g_d4Stack[g_d4Sp++] = madr + qwc * 16u;
                    ntadr = addr;
                    break;
                case 6:                                                      // ret
                    if (g_d4Sp > 0) ntadr = g_d4Stack[--g_d4Sp];
                    else g_d4End = true;
                    break;
                default: g_d4End = true; break;                              // end
                }
                if (irq && (chcr & 0x80u))
                    g_d4End = true;
                wr(D4 + 0x10, madr);
                wr(D4 + 0x20, qwc);
                wr(D4 + 0x30, ntadr);
            }
            return false;
        }

        bool pullQwFromDma4()
        {
            if (!d4Prepare())
                return false;
            const uint32_t madr = rd(D4 + 0x10);
            static uint32_t s_cscLoggedFor = 0xFFFFFFFFu;
            static int s_cscLogs = 0;
            if (g_log && g_cmdPending && (g_cmdCode >> 28) == 7u && s_cscLoggedFor != g_cmdSerial && s_cscLogs < 50)
            {
                s_cscLoggedFor = g_cmdSerial;
                ++s_cscLogs;
                const uint32_t bytes = (g_cmdCode & 0x7FFu) * 384u;
                const uint8_t *p = g_host.mem ? g_host.mem(madr, bytes) : nullptr;
                size_t nz = 0;
                if (p)
                    for (uint32_t i = 0; i < bytes; ++i)
                        nz += p[i] != 0;
                std::fprintf(stderr, "[IPU] CSC input madr 0x%08X qwc %u: %zu of %u bytes nonzero (chcr 0x%08X)\n",
                             madr, rd(D4 + 0x20) & 0xFFFFu, nz, bytes, rd(D4));
            }
            const uint8_t *src = g_host.mem ? g_host.mem(madr, 16) : nullptr;
            if (!src)
            {
                d4Complete();
                return false;
            }
            uint64_t elementaryOffset=0;
            if(g_nativeInput.owner){
                if(g_nativeUntracked||!g_nativeInput.resolve(g_nativeInput.owner,madr,16u,elementaryOffset)||
                   elementaryOffset>uint64_t(std::numeric_limits<int64_t>::max()/8)-16u)
                    throw std::runtime_error("Native IPU input lacks actual compressed ring lineage");
                if(g_nativeFirstKnown&&elementaryOffset!=g_nativeFirstByte+g_in.size()){
                    char detail[256];std::snprintf(detail,sizeof(detail),"Native IPU compressed DMA is not a contiguous original input view: madr=%08x offset=%llu expected=%llu first=%llu in=%zu",
                        madr,(unsigned long long)elementaryOffset,(unsigned long long)(g_nativeFirstByte+g_in.size()),(unsigned long long)g_nativeFirstByte,g_in.size());
                    throw std::runtime_error(detail);}
                if(g_nativeDmaSerial==UINT64_MAX)throw std::overflow_error("Native compressed DMA serial exhausted");
                // Input completion means a real compressed-byte ownership copy.
                // Backpressure leaves the actual source MADR/QWC untouched.
                if(!g_nativeInput.accept(g_nativeInput.owner,g_nativeInput.generation,g_nativeDmaSerial+1u,
                                        elementaryOffset,madr,src,16u))return false;
            }
            g_in.insert(g_in.end(), src, src + 16);
            if(g_nativeInput.owner){if(!g_nativeFirstKnown){g_nativeFirstByte=elementaryOffset;g_nativeFirstKnown=true;}++g_nativeDmaSerial;}
            wr(D4 + 0x10, madr + 16u);
            const uint32_t q = (rd(D4 + 0x20) & 0xFFFFu) - 1u;
            wr(D4 + 0x20, q);
            if (q == 0)
            {
                const uint32_t mode = (rd(D4) >> 2) & 3u;
                if (mode != 1u || g_d4End)
                    d4Complete();
            }
            return true;
        }

        void dropConsumed()
        {
            const int64_t q = std::min<int64_t>(g_bitPos / 128, static_cast<int64_t>(g_in.size() / 16));
            if (q > 0)
            {
                g_in.erase(g_in.begin(), g_in.begin() + q * 16);
                g_bitPos -= q * 128;
                if(g_nativeFirstKnown)g_nativeFirstByte+=uint64_t(q)*16u;
            }
        }

        void drainOut()
        {
            while (g_out.size() >= 16)
            {
                const uint32_t chcr = rd(D3);
                if (!(chcr & CHCR_STR))
                    return;
                uint32_t qwc = rd(D3 + 0x20) & 0xFFFFu;
                if (qwc == 0)
                {
                    wr(D3, chcr & ~CHCR_STR);
                    if (g_host.dmaComplete)
                        g_host.dmaComplete(3);
                    return;
                }
                const uint32_t n = std::min<uint32_t>(qwc, static_cast<uint32_t>(g_out.size() / 16));
                const uint32_t madr = rd(D3 + 0x10);
                uint8_t *dst = g_host.mem ? g_host.mem(madr, n * 16u) : nullptr;
                if (dst)
                    std::memcpy(dst, g_out.data(), n * 16u);
                g_out.erase(g_out.begin(), g_out.begin() + n * 16u);
                wr(D3 + 0x10, madr + n * 16u);
                qwc -= n;
                wr(D3 + 0x20, qwc);
                if (qwc == 0)
                {
                    wr(D3, rd(D3) & ~CHCR_STR);
                    if (g_host.dmaComplete)
                        g_host.dmaComplete(3);
                }
            }
        }

        // ---- decoding helpers ----
        bool isMpeg1() { return (g_ctrl & (1u << 23)) != 0; }
        bool isNonLinearQ() { return (g_ctrl & (1u << 22)) != 0; }
        bool isIntraVlc1() { return (g_ctrl & (1u << 21)) != 0; }
        bool isAlternateScan() { return (g_ctrl & (1u << 20)) != 0; }
        uint32_t dcPrecision() { return (g_ctrl >> 16) & 3u; }
        uint32_t pictureType() { return (g_ctrl >> 24) & 7u; }

        int32_t signExtendDc(uint32_t v, int size)
        {
            if (size == 0)
                return 0;
            if (v & (1u << (size - 1)))
                return static_cast<int32_t>(v);
            return static_cast<int32_t>(v) - ((1 << size) - 1);
        }

        // Reads one block's coefficients in scan order into qf[64]. Returns false if VLC error.
        void readBlock(int16_t *qf, int block, bool intra)
        {
            REO_IPU_LUT(kDcSizeLuma);
            REO_IPU_LUT(kDcSizeChroma);
            REO_IPU_LUT(kDct0);
            REO_IPU_LUT(kDct1);
            std::memset(qf, 0, 64 * sizeof(int16_t));
            int i = 0;
            if (intra)
            {
                const int cc = (block < 4) ? 0 : (block - 3);
                const Vlc &s = (cc == 0) ? decode(kDcSizeLuma, kDcSizeLumaLut) : decode(kDcSizeChroma, kDcSizeChromaLut);
                const int size = s.value;
                const int32_t diff = signExtendDc(getBits(size), size);
                g_dc[cc] += diff;
                qf[0] = static_cast<int16_t>(g_dc[cc]);
                i = 1;
            }
            const bool table1 = intra && isIntraVlc1() && !isMpeg1();
            bool first = !intra;
            for (;;)
            {
                int run, level;
                if (first)
                {
                    first = false;
                    ensure(1);
                    if (peekPadded(1) == 1u)
                    {
                        // '1s' at the first coefficient of a non-intra block: run 0, level 1.
                        advance(1);
                        run = 0;
                        level = getBits(1) ? -1 : 1;
                        goto store;
                    }
                }
                {
                    const DctVlc &e = table1 ? decode(kDct1, kDct1Lut) : decode(kDct0, kDct0Lut);
                    if (e.special == 1)
                        break; // EOB
                    if (e.special == 2)
                    {
                        run = static_cast<int>(getBits(6));
                        if (isMpeg1())
                        {
                            int l = static_cast<int>(getBits(8));
                            if (l == 0)
                                l = static_cast<int>(getBits(8));
                            else if (l == 128)
                                l = static_cast<int>(getBits(8)) - 256;
                            else if (l > 128)
                                l -= 256;
                            level = l;
                        }
                        else
                        {
                            int l = static_cast<int>(getBits(12));
                            if (l & 0x800)
                                l -= 0x1000;
                            level = l;
                        }
                    }
                    else
                    {
                        run = e.run;
                        level = getBits(1) ? -e.level : e.level;
                    }
                }
            store:
                i += run;
                if (i > 63)
                    throw VlcError{};
                qf[i] = static_cast<int16_t>(level);
                ++i;
            }
        }

        void dequantise(const int16_t *qfScan, int32_t *f, bool intra, uint32_t qsc)
        {
            const uint8_t *scan = isAlternateScan() ? kAlternate : kZigZag;
            const uint8_t *w = intra ? g_iqIntra : g_iqNonIntra;
            const int qs = isNonLinearQ() ? kNonLinearQ[qsc & 31u] : static_cast<int>(2u * (qsc & 31u));
            std::fill(f, f + 64, 0);
            int32_t sum = 0;
            for (int i = 0; i < 64; ++i)
            {
                const int n = scan[i];
                const int32_t q = qfScan[i];
                int32_t v;
                if (intra && i == 0)
                    v = q * (8 >> dcPrecision());
                else if (q == 0)
                    v = 0;
                else if (intra)
                    v = (2 * q * w[n] * qs) / 32;
                else
                    v = ((2 * q + (q > 0 ? 1 : -1)) * w[n] * qs) / 32;
                if (isMpeg1() && !(intra && i == 0) && v != 0 && (v & 1) == 0)
                    v -= (v > 0) ? 1 : -1; // MPEG-1 oddification
                v = std::clamp<int32_t>(v, -2048, 2047);
                f[n] = v;
                sum += v;
            }
            if (!isMpeg1() && (sum & 1) == 0)
                f[63] ^= 1; // MPEG-2 mismatch control
        }

#if defined(_M_X64) || defined(__SSE2__)
        void roundIdctPair(__m128d sum,int16_t* out) {
            sum=_mm_min_pd(_mm_max_pd(sum,_mm_set1_pd(-256.0)),_mm_set1_pd(255.0));
            const __m128i whole=_mm_cvttpd_epi32(sum);
            const __m128d integral=_mm_cvtepi32_pd(whole);
            const __m128d fraction=_mm_sub_pd(sum,integral);
            const __m128d up=_mm_and_pd(_mm_cmpge_pd(fraction,_mm_set1_pd(0.5)),_mm_set1_pd(1.0));
            const __m128d down=_mm_and_pd(_mm_cmple_pd(fraction,_mm_set1_pd(-0.5)),_mm_set1_pd(1.0));
            const __m128i rounded=_mm_cvttpd_epi32(_mm_add_pd(integral,_mm_sub_pd(up,down)));
            const int packed=_mm_cvtsi128_si32(_mm_packs_epi32(rounded,_mm_setzero_si128()));
            std::memcpy(out,&packed,sizeof(packed));
        }
#endif

        void idct(const int32_t *in, int16_t *out)
        {
            static double c[8][8];
            alignas(16) static double ct[8][8];
            static bool init = false;
            if (!init)
            {
                for (int x = 0; x < 8; ++x)
                    for (int u = 0; u < 8; ++u)
                        ct[u][x] = c[x][u] = (u == 0 ? std::sqrt(0.125) : 0.5) * std::cos((2 * x + 1) * u * 3.14159265358979323846 / 16.0);
                init = true;
            }
            double tmp[64];
#if defined(_M_X64) || defined(__SSE2__)
            // Transform two independent outputs per instruction. Each lane
            // retains the scalar multiply/add order and double precision, so
            // rounding and MPEG mismatch-control output remain unchanged.
            for (int y=0;y<8;++y)
                for (int x=0;x<8;x+=2) {
                    __m128d sum=_mm_setzero_pd();
                    for (int u=0;u<8;++u)
                        sum=_mm_add_pd(sum,_mm_mul_pd(_mm_load_pd(ct[u]+x),_mm_set1_pd(in[y*8+u])));
                    _mm_storeu_pd(tmp+y*8+x,sum);
                }
            for (int x=0;x<8;x+=2)
                for (int y=0;y<8;++y) {
                    __m128d sum=_mm_setzero_pd();
                    for (int v=0;v<8;++v)
                        sum=_mm_add_pd(sum,_mm_mul_pd(_mm_set1_pd(c[y][v]),_mm_loadu_pd(tmp+v*8+x)));
                    // Truncate then inspect the exact fractional remainder.
                    // Adding +/-0.5 first can misround a value just below a tie.
                    roundIdctPair(sum,out+y*8+x);
                }
#else
            for (int y = 0; y < 8; ++y)       // rows: horizontal transform
                for (int x = 0; x < 8; ++x)
                {
                    double s = 0;
                    for (int u = 0; u < 8; ++u)
                        s += c[x][u] * in[y * 8 + u];
                    tmp[y * 8 + x] = s;
                }
            for (int x = 0; x < 8; ++x)       // columns
                for (int y = 0; y < 8; ++y)
                {
                    double s = 0;
                    for (int v = 0; v < 8; ++v)
                        s += c[y][v] * tmp[v * 8 + x];
                    const long r = std::lround(s);
                    out[y * 8 + x] = static_cast<int16_t>(std::clamp<long>(r, -256, 255));
                }
#endif
        }

        // One macroblock: 6 blocks after IDCT, as RAW16 in output order (Y 16x16, Cb, Cr).
        void decodeMacroblock(int16_t *raw16, bool intra, bool dcr, bool fieldDct, uint32_t qsc, uint8_t cbp)
        {
            if (dcr)
            {
                const int32_t reset = 1 << (7 + dcPrecision());
                g_dc[0] = g_dc[1] = g_dc[2] = reset;
            }
            int16_t blocks[6][64];
            for (int b = 0; b < 6; ++b)
            {
                if (!(cbp & (1u << (5 - b))))
                {
                    std::memset(blocks[b], 0, sizeof(blocks[b]));
                    continue;
                }
                int16_t qf[64];
                int32_t f[64];
                readBlock(qf, b, intra);
                dequantise(qf, f, intra, qsc);
                idct(f, blocks[b]);
            }
            for (int y = 0; y < 16; ++y)
            {
                int b0, row;
                if (fieldDct)
                {
                    b0 = (y & 1) ? 2 : 0; // odd lines from blocks 2/3
                    row = y >> 1;
                }
                else
                {
                    b0 = (y < 8) ? 0 : 2;
                    row = y & 7;
                }
                std::memcpy(raw16 + y * 16, blocks[b0] + row * 8, 16);
                std::memcpy(raw16 + y * 16 + 8, blocks[b0 + 1] + row * 8, 16);
            }
            std::memcpy(raw16 + 256, blocks[4], 128);
            std::memcpy(raw16 + 320, blocks[5], 128);
        }

        void cscMacroblock(const uint8_t *in384, bool rgb16, bool dither, std::vector<uint8_t> &out)
        {
            const uint8_t *py = in384, *pcb = in384 + 256, *pcr = in384 + 320;
            static const int kDither[4][4] = {{-4, 0, -3, 1}, {2, -2, 3, -1}, {-3, 1, -4, 0}, {3, -1, 2, -2}};
            for (int y = 0; y < 16; ++y)
                for (int x = 0; x < 16; ++x)
                {
                    const int Y = py[y * 16 + x] - 16;
                    const int cb = pcb[(y >> 1) * 8 + (x >> 1)] - 128;
                    const int cr = pcr[(y >> 1) * 8 + (x >> 1)] - 128;
                    // ITU-R BT.601 (studio swing): 1.164, 1.596, 0.391, 0.813, 2.018 in 1/128ths.
                    int r = (0x95 * Y + 0xCC * cr) >> 7;
                    int g = (0x95 * Y - 0x32 * cb - 0x68 * cr) >> 7;
                    int b = (0x95 * Y + 0x102 * cb) >> 7;
                    r = std::clamp(r, 0, 255);
                    g = std::clamp(g, 0, 255);
                    b = std::clamp(b, 0, 255);
                    const uint32_t th0 = g_th0 & 0x1FFu, th1 = g_th1 & 0x1FFu;
                    uint32_t a;
                    if (static_cast<uint32_t>(r) < th0 && static_cast<uint32_t>(g) < th0 && static_cast<uint32_t>(b) < th0)
                        a = 0;
                    else if (static_cast<uint32_t>(r) < th1 && static_cast<uint32_t>(g) < th1 && static_cast<uint32_t>(b) < th1)
                        a = 0x40;
                    else
                        a = 0x80;
                    if (rgb16)
                    {
                        if (dither)
                        {
                            const int d = kDither[y & 3][x & 3];
                            r = std::clamp(r + d, 0, 255);
                            g = std::clamp(g + d, 0, 255);
                            b = std::clamp(b + d, 0, 255);
                        }
                        const uint16_t p = static_cast<uint16_t>((r >> 3) | ((g >> 3) << 5) | ((b >> 3) << 10) | (a ? 0x8000u : 0u));
                        out.push_back(static_cast<uint8_t>(p));
                        out.push_back(static_cast<uint8_t>(p >> 8));
                    }
                    else
                    {
                        out.push_back(static_cast<uint8_t>(r));
                        out.push_back(static_cast<uint8_t>(g));
                        out.push_back(static_cast<uint8_t>(b));
                        out.push_back(static_cast<uint8_t>(a));
                    }
                }
        }

        void appendRaw16(const int16_t *raw16, std::vector<uint8_t> &out)
        {
            const uint8_t *p = reinterpret_cast<const uint8_t *>(raw16);
            out.insert(out.end(), p, p + 768);
        }

        // Runs the pending command; throws NeedData / VlcError. Output goes to `out`.
        void runCommand(std::vector<uint8_t> &out)
        {
            REO_IPU_LUT(kMbai);
            REO_IPU_LUT(kMbTypeI);
            REO_IPU_LUT(kMbTypeP);
            REO_IPU_LUT(kMbTypeB);
            REO_IPU_LUT(kMbTypeD);
            REO_IPU_LUT(kMotionCode);
            REO_IPU_LUT(kDmVector);
            REO_IPU_LUT(kCbp);
            const uint32_t code = g_cmdCode;
            const uint32_t cmd = code >> 28;
            const int fb = static_cast<int>(code & 0x3Fu);
            if(g_nativeInput.owner&&(cmd==BDEC||cmd==CSC||cmd==PACK||cmd==VDEC))
                throw std::runtime_error("Owned native movie reached CPU numerical IPU graphics");
            switch (cmd)
            {
            case BCLR:
                g_in.clear();
                resetNativeInputView();
                g_bitPos = code & 0x7Fu;
                break;
            case BDEC:
            {
                advance(fb);
                const bool mbi = (code >> 27) & 1u, dcr = (code >> 26) & 1u, dt = (code >> 25) & 1u;
                const uint32_t qsc = (code >> 16) & 31u;
                uint8_t cbp = 0x3F;
                if (!mbi)
                    cbp = static_cast<uint8_t>(decode(kCbp, kCbpLut).value);
                int16_t raw16[384];
                decodeMacroblock(raw16, mbi, dcr, dt, qsc, cbp);
                g_ctrl = (g_ctrl & ~0x3F00u) | (static_cast<uint32_t>(cbp) << 8);
                appendRaw16(raw16, out);
                break;
            }
            case VDEC:
            {
                advance(fb);
                const uint32_t tbl = (code >> 26) & 3u;
                const Vlc *e = nullptr;
                switch (tbl)
                {
                case 0: e = &decode(kMbai, kMbaiLut); break;
                case 1:
                    switch (pictureType())
                    {
                    case 1: e = &decode(kMbTypeI, kMbTypeILut); break;
                    case 2: e = &decode(kMbTypeP, kMbTypePLut); break;
                    case 3: e = &decode(kMbTypeB, kMbTypeBLut); break;
                    default: e = &decode(kMbTypeD, kMbTypeDLut); break;
                    }
                    break;
                case 2: e = &decode(kMotionCode, kMotionCodeLut); break;
                default: e = &decode(kDmVector, kDmVectorLut); break;
                }
                g_result = (static_cast<uint32_t>(e->len) << 16) | (static_cast<uint16_t>(e->value));
                break;
            }
            case FDEC:
                advance(fb);
                ensure(32);
                g_result = peekPadded(32);
                break;
            case SETIQ:
            {
                advance(fb);
                uint8_t *m = ((code >> 27) & 1u) ? g_iqNonIntra : g_iqIntra;
                uint8_t tmp[64];
                for (int i = 0; i < 64; ++i)
                    tmp[i] = static_cast<uint8_t>(getBits(8));
                for (int i = 0; i < 64; ++i)
                    m[kZigZag[i]] = tmp[i];
                break;
            }
            case SETVQ:
                advance(fb);
                for (int i = 0; i < 16; ++i)
                {
                    const uint32_t lo = getBits(8), hi = getBits(8);
                    g_vqclut[i] = static_cast<uint16_t>(lo | (hi << 8));
                }
                break;
            case CSC:
            {
                const uint32_t mbc = code & 0x7FFu;
                const bool ofm = (code >> 27) & 1u, dte = (code >> 26) & 1u;
                for (uint32_t m = 0; m < mbc; ++m)
                {
                    uint8_t mb[384];
                    for (int i = 0; i < 384; ++i)
                        mb[i] = static_cast<uint8_t>(getBits(8));
                    cscMacroblock(mb, ofm, dte, out);
                }
                break;
            }
            case SETTH:
                g_th0 = code & 0x1FFu;
                g_th1 = (code >> 16) & 0x1FFu;
                break;
            default:
                std::fprintf(stderr, "[IPU] unimplemented command %u (0x%08X)\n", cmd, code);
                break;
            }
        }

        void reset()
        {
            g_in.clear();
            resetNativeInputView();
            g_bitPos = 0;
            g_out.clear();
            g_cmdPending = false;
            g_lastCmd = 0xFFFFFFFFu;
            g_result = 0;
            g_ctrl &= ~(CTRL_ECD | CTRL_SCD | 0x3F00u);
            g_inWordAcc = 0;
        }

        bool busy() { return g_cmdPending || g_out.size() > 8u * 16u; }

        void pump()
        {
            for (int guard = 0; guard < 100000; ++guard)
            {
                drainOut();
                if (g_cmdPending && g_out.size() <= 8u * 16u)
                {
                    const int64_t bit0 = g_bitPos;
                    const int32_t dc0[3] = {g_dc[0], g_dc[1], g_dc[2]};
                    std::vector<uint8_t> out;
                    try
                    {
                        runCommand(out);
                        g_cmdPending = false;
                        if (g_log)
                        {
                            static int s_outLogs = 0;
                            const uint32_t op = g_cmdCode >> 28;
                            if ((op == 2u || op == 7u) && s_outLogs++ < 400)
                            {
                                size_t nz = 0;
                                for (uint8_t b : out)
                                    nz += b != 0;
                                std::fprintf(stderr, "[IPU] OUT cmd 0x%08X: %zu B, %zu nonzero, ch3 madr 0x%08X qwc %u str %u\n",
                                             g_cmdCode, out.size(), nz, rd(D3 + 0x10), rd(D3 + 0x20) & 0xFFFFu,
                                             (rd(D3) & CHCR_STR) ? 1u : 0u);
                            }
                        }
                        g_out.insert(g_out.end(), out.begin(), out.end());
                        dropConsumed();
                        continue;
                    }
                    catch (const NeedData &)
                    {
                        g_bitPos = bit0;
                        std::memcpy(g_dc, dc0, sizeof(g_dc));
                    }
                    catch (const VlcError &)
                    {
                        g_cmdPending = false;
                        g_ctrl |= CTRL_ECD;
                        if (g_log)
                            std::fprintf(stderr, "[IPU] VLC error in 0x%08X\n", g_cmdCode);
                        dropConsumed();
                    }
                }
                // Idle top-up: the hardware keeps pulling channel 4 into its 8-qword FIFO.
                if (!g_cmdPending && g_in.size() < 8u * 16u + static_cast<size_t>((g_bitPos / 128) * 16))
                {
                    if (pullQwFromDma4())
                        continue;
                }
                break;
            }
            drainOut();
        }

        struct FifoState
        {
            uint32_t bp, ifc, fp;
        };
        FifoState fifoState()
        {
            FifoState s{};
            const uint32_t qw = static_cast<uint32_t>(g_in.size() / 16);
            s.bp = static_cast<uint32_t>(g_bitPos & 127);
            const uint32_t consumedQw = static_cast<uint32_t>(g_bitPos / 128);
            uint32_t ifc = qw > consumedQw ? qw - consumedQw : 0u;
            if (s.bp != 0 && ifc != 0)
            {
                s.fp = 1;
                --ifc;
            }
            s.ifc = std::min<uint32_t>(ifc, 8u);
            return s;
        }

        uint32_t peekTop()
        {
            const int64_t have = availBits();
            if (have <= 0)
                return 0;
            const int n = static_cast<int>(std::min<int64_t>(32, have));
            return peekPadded(n) << (32 - n);
        }
    } // namespace

    void setHost(const Host &host)
    {
        g_nativeInput={};g_nativeDmaSerial=0;resetNativeInputView();
        g_host = host;
        std::memcpy(g_iqIntra, kDefaultIntra, 64);
        std::memset(g_iqNonIntra, 16, 64);
    }

    bool isIpuRegister(uint32_t a)
    {
        return (a >= IPU_CMD && a < IPU_TOP + 0x10u) || (a >= IPU_OUT_FIFO && a < IPU_IN_FIFO + 0x10u);
    }

    uint32_t read32(uint32_t a)
    {
        pump();
        switch (a)
        {
        case IPU_CMD:
            return (g_lastCmd == VDEC || g_lastCmd == FDEC) ? g_result : peekTop();
        case IPU_CMD + 4:
            return busy() ? 0x80000000u : 0u;
        case IPU_CTRL:
        {
            const FifoState s = fifoState();
            const uint32_t ofc = std::min<uint32_t>(static_cast<uint32_t>(g_out.size() / 16), 8u);
            return (g_ctrl & 0x3FFFFF00u) | (busy() ? 0x80000000u : 0u) | (ofc << 4) | s.ifc;
        }
        case IPU_BP:
        {
            const FifoState s = fifoState();
            return (s.fp << 16) | (s.ifc << 8) | s.bp;
        }
        case IPU_TOP:
            return busy() ? 0u : peekTop();
        case IPU_TOP + 4:
            return (busy() || availBits() < 32) ? 0x80000000u : 0u;
        default:
            break;
        }
        if (a >= IPU_OUT_FIFO && a < IPU_OUT_FIFO + 0x10u)
        {
            uint32_t v = 0;
            if (g_out.size() >= 4)
            {
                std::memcpy(&v, g_out.data(), 4);
                g_out.erase(g_out.begin(), g_out.begin() + 4);
            }
            return v;
        }
        return 0;
    }

    void write32(uint32_t a, uint32_t v)
    {
        switch (a)
        {
        case IPU_CMD:
            ++g_cmdSerial;
            if ((v >> 28) == 7u)
                g_dbgCsc.fetch_add(1u, std::memory_order_relaxed);
            else if ((v >> 28) == 2u)
                g_dbgBdec.fetch_add(1u, std::memory_order_relaxed);
            if (g_log)
                std::fprintf(stderr, "[IPU] CMD 0x%08X (ctrl 0x%08X, in %zu B bp %lld, out %zu B)\n", v, g_ctrl,
                             g_in.size(), static_cast<long long>(g_bitPos), g_out.size());
            g_ctrl &= ~(CTRL_ECD | CTRL_SCD);
            g_cmdCode = v;
            g_lastCmd = v >> 28;
            g_cmdPending = true;
            pump();
            return;
        case IPU_CTRL:
            if (v & CTRL_RST)
                reset();
            g_ctrl = (g_ctrl & ~0x3FFF0000u) | (v & 0x3FFF0000u);
            return;
        default:
            break;
        }
        if (a >= IPU_IN_FIFO && a < IPU_IN_FIFO + 0x10u)
        {
            if(g_nativeInput.owner)throw std::runtime_error("Native compressed input cannot acquire untracked PIO bytes");
            std::memcpy(g_inWordBuf + (a & 0xCu), &v, 4);
            if ((a & 0xCu) == 0xCu)
            {
                g_in.insert(g_in.end(), g_inWordBuf, g_inWordBuf + 16);
                pump();
            }
        }
    }

    void dmaKick(uint32_t channelBase)
    {
        if (channelBase == D4)
        {
            // Chain mode transfers any loaded QWC first, then follows the tag at TADR.
            g_d4End = false;
            g_d4Sp = 0;
        }
        pump();
    }
}

namespace ps2_ipu_native::detail {
using namespace ps2_ipu;
bool hostMatches(const uint8_t* ram){return ram&&g_host.mem&&g_host.mem(0u,1u)==ram;}
bool ownsMemory(const uint8_t* ram){return g_nativeInput.owner&&hostMatches(ram);}
bool ownsRuntime(PS2Runtime& runtime){return g_nativeInput.owner&&g_nativeInput.runtime==&runtime;}
static void requireOwner(PS2Runtime& runtime,void* owner,uint64_t generation){
    if(!owner||!generation||g_nativeInput.owner!=owner||g_nativeInput.runtime!=&runtime||g_nativeInput.generation!=generation)
        throw std::invalid_argument("Foreign or stale native compressed IPU owner");
}
void attachLocked(const Binding& binding){
    if(!binding.runtime||!binding.owner||!binding.generation||!binding.resolve||!binding.accept||
       g_nativeInput.owner||g_cmdPending||!g_out.empty())
        throw std::invalid_argument("Native compressed IPU attach is not a quiescent actual owner");
    g_nativeInput=binding;g_nativeDmaSerial=0;resetNativeInputView();g_nativeUntracked=!g_in.empty();
}
void detachLocked(PS2Runtime& runtime,void* owner,uint64_t generation){
    requireOwner(runtime,owner,generation);g_nativeInput={};g_nativeDmaSerial=0;resetNativeInputView();
}
bool cursorLocked(PS2Runtime& runtime,void* owner,uint64_t generation,Cursor& cursor){
    requireOwner(runtime,owner,generation);
    if(g_nativeUntracked||!g_nativeFirstKnown||g_bitPos<0)return false;
    cursor={generation,g_nativeFirstByte*8u+uint64_t(g_bitPos),g_nativeDmaSerial};return true;
}
void thresholdsLocked(PS2Runtime& runtime,void* owner,uint64_t generation,uint32_t& th0,uint32_t& th1){requireOwner(runtime,owner,generation);th0=g_th0;th1=g_th1;}
bool advanceToLocked(PS2Runtime& runtime,void* owner,uint64_t generation,uint64_t target){
    requireOwner(runtime,owner,generation);
    if(g_cmdPending||!g_out.empty()||g_nativeUntracked)
        throw std::invalid_argument("Native compressed cursor skip overtook original IPU command/output");
    Cursor current;
    if(!cursorLocked(runtime,owner,generation,current)){
        if(!pullQwFromDma4())return false;
        if(!cursorLocked(runtime,owner,generation,current))throw std::runtime_error("Native compressed input has no logical cursor");
    }
    if(target<current.elementaryBit||target-current.elementaryBit>512u*1024u*8u)
        throw std::invalid_argument("Native compressed cursor target is backward or exceeds the real bounded ring");
    // Consume compressed bits in bounded FIFO-sized pieces. This executes no
    // motion compensation, coefficient decode, IDCT, CSC or decoded RAM copy.
    while(current.elementaryBit<target){
        if(availBits()<=0){if(!pullQwFromDma4())return false;}
        const uint64_t count=std::min<uint64_t>(uint64_t(availBits()),target-current.elementaryBit);
        if(!count)throw std::runtime_error("Native compressed cursor made no real DMA progress");
        g_bitPos+=int64_t(count);dropConsumed();
        if(!cursorLocked(runtime,owner,generation,current))throw std::runtime_error("Native compressed lineage was lost during skip");
    }
    return true;
}
}
