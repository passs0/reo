#include "runtime/ps2_gs_rasterizer.h"
#include "runtime/ps2_gs_gpu.h"
#include "runtime/ps2_gs_common.h"
#include "runtime/ps2_gs_psmct16.h"
#include "runtime/ps2_gs_psmct32.h"
#include "runtime/ps2_gs_psmt4.h"
#include "runtime/ps2_gs_psmt8.h"
#include "ps2_log.h"
#include <atomic>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>
#include <utility>
#include <optional>
#include <climits>

bool ps2GsWorkerStopRequested(); // Explicit teardown only; normal draws are unchanged.

namespace
{
    // Experimental packet-local ordered primitive metadata. No live ABI change.
    struct TriangleBatchState {
        GS* owner=nullptr;
        unsigned depth=0,count=0;
        std::array<std::array<GSVertex,3>,64> triangles{};
        std::function<void()> render;
    };
    thread_local TriangleBatchState t_triangleBatch;
    thread_local const GSVertex* t_batchVertices=nullptr;
    thread_local bool t_batchRowClip=false;
    thread_local int t_batchY0=0,t_batchY1=0;
    std::atomic<uint64_t> s_batchParallel{0},s_batchParallelTriangles{0},s_batchSerialTriangles{0};
    // Isolated deterministic cancellation oracle. Set only before/after joined
    // packets; zero in benchmarks. No per-pixel instrumentation is introduced.
    uint64_t s_batchTestRowLimit=0;
    std::atomic<uint64_t> s_batchTestRows{0};
    std::atomic<bool> s_batchTestCancelled{false};
    bool triangleBatchTestCancelRow() {
        if(!s_batchTestRowLimit)return false;
        if(s_batchTestCancelled.load(std::memory_order_relaxed))return true;
        if(s_batchTestRows.fetch_add(1,std::memory_order_relaxed)>=s_batchTestRowLimit) {
            s_batchTestCancelled.store(true,std::memory_order_relaxed);return true;
        }
        return false;
    }
    bool triangleBatchEnabled() {
        static const bool enabled=[] {
            const char* value=std::getenv("REO_GS_TRI_BATCH");
            return value&&std::atoi(value)!=0&&
                !std::getenv("REO_GS_TRI_PROBE_AT")&&!std::getenv("REO_GS_PIPELINE_AT");
        }();
        return enabled;
    }
    void flushTriangleBatch(GS* gs) {
        auto& b=t_triangleBatch;
        if(b.owner!=gs||!b.count)return;
        // Copy the callback, not GS/state. It remains valid through joined work.
        auto render=b.render;
        if(!ps2GsWorkerStopRequested()&&render)render();
        b.count=0;b.render={};
    }
    struct BatchTriangleScope {
        const GSVertex* previous=t_batchVertices;
        bool oldClip=t_batchRowClip;
        int oldY0=t_batchY0,oldY1=t_batchY1;
        BatchTriangleScope(const GSVertex* vertices,bool clip,int y0,int y1) {
            t_batchVertices=vertices;t_batchRowClip=clip;t_batchY0=y0;t_batchY1=y1;
        }
        ~BatchTriangleScope() {
            t_batchVertices=previous;t_batchRowClip=oldClip;t_batchY0=oldY0;t_batchY1=oldY1;
        }
    };

    struct TriangleProbeCounts
    {
        uint64_t covered = 0, shaded = 0, dateRejected = 0, zRejected = 0;
        uint64_t alphaNoFramebuffer = 0, boundsRejected = 0, invalidDepth = 0;
        uint64_t depthWrites = 0, framebufferWrites = 0, framebufferMasked = 0;
        uint64_t earlyRejected = 0;
    };
    thread_local TriangleProbeCounts *t_triangleProbe = nullptr;

    // Diagnostic selection, timing and output happen once per triangle. The
    // nullable TLS counter never changes test order or performs another VRAM
    // read. No clock, atomic increment or logging occurs inside the pixel loop.
    struct TriangleProbe
    {
        using Clock = std::chrono::steady_clock;
        TriangleProbeCounts counts;
        TriangleProbeCounts *previous = nullptr;
        Clock::time_point started{};
        const GSContext *context = nullptr;
        const GSVertex *vertices = nullptr;
        unsigned index = 0, limit = 0, type = 0;
        double elapsed = 0;
        bool active = false, textured = false, parallel = false;

        TriangleProbe(const GSContext &ctx, const GSPrimReg &prim, const GSVertex *v)
        {
            static const char *atEnv = std::getenv("REO_GS_TRI_PROBE_AT");
            if (!atEnv) return;
            static const double at = std::max(0.0, std::strtod(atEnv, nullptr));
            static const double seconds = [] {
                const char *e = std::getenv("REO_GS_TRI_PROBE_SECONDS");
                return std::clamp(e ? std::strtod(e, nullptr) : 5.0, 0.001, 60.0);
            }();
            static const unsigned configuredLimit = [] {
                const char *e = std::getenv("REO_GS_TRI_PROBE_COUNT");
                return unsigned(std::clamp(e ? std::atoi(e) : 512, 1, 4096));
            }();
            static const bool onlyTextured = [] {
                const char *e = std::getenv("REO_GS_TRI_PROBE_TEXTURED");
                return !e || std::atoi(e) != 0;
            }();
            static const bool onlyDepthTested = [] {
                const char *e = std::getenv("REO_GS_TRI_PROBE_ZTEST");
                return e && std::atoi(e) != 0;
            }();
            static const unsigned onlyZbp = [] {
                const char *e = std::getenv("REO_GS_TRI_PROBE_ZBP");
                return e ? unsigned(std::strtoul(e, nullptr, 0)) : 0xFFFFFFFFu;
            }();
            static unsigned samples = 0;
            static bool finished = false;
            if (finished || samples >= configuredLimit || (onlyTextured && !prim.tme)) return;
            if (onlyDepthTested && ((ctx.test & (1ull << 16)) == 0 || ((ctx.test >> 17) & 3u) == 1u)) return;
            if (onlyZbp != 0xFFFFFFFFu && (ctx.zbuf & 0x1FFu) != onlyZbp) return;
            // The diagnostic clock starts at the first triangle matching all
            // requested pipeline filters, rather than spending a room window
            // on earlier menu/intro triangles. This never reads guest RAM.
            static const auto epoch = Clock::now();
            static const bool reported = [] {
                const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(epoch.time_since_epoch()).count();
                std::fprintf(stderr, "[GS-TRI-PROBE-CONFIG] epoch_ns=%lld at=%.6f seconds=%.6f limit=%u textured=%u ztest=%u zbp=%u\n",
                    static_cast<long long>(ns), at, seconds, configuredLimit, unsigned(onlyTextured), unsigned(onlyDepthTested), onlyZbp);
                return true;
            }();
            (void)reported;
            const auto now = Clock::now();
            const double sinceEpoch = std::chrono::duration<double>(now - epoch).count();
            if (sinceEpoch >= at + seconds) { finished = true; return; }
            if (sinceEpoch < at) return;
            active = true; index = ++samples; limit = configuredLimit;
            started = now; elapsed = sinceEpoch; context = &ctx; vertices = v;
            type = unsigned(prim.type); textured = prim.tme;
            previous = t_triangleProbe; t_triangleProbe = &counts;
        }
        ~TriangleProbe()
        {
            if (!active) return;
            t_triangleProbe = previous;
            const auto us = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - started).count();
            static TriangleProbeCounts total;
            static uint64_t totalUs = 0, totalParallel = 0;
#define ADD_TRI_COUNT(field) total.field += counts.field
            ADD_TRI_COUNT(covered); ADD_TRI_COUNT(shaded); ADD_TRI_COUNT(dateRejected); ADD_TRI_COUNT(zRejected);
            ADD_TRI_COUNT(alphaNoFramebuffer); ADD_TRI_COUNT(boundsRejected); ADD_TRI_COUNT(invalidDepth);
            ADD_TRI_COUNT(depthWrites); ADD_TRI_COUNT(framebufferWrites); ADD_TRI_COUNT(framebufferMasked);
            ADD_TRI_COUNT(earlyRejected);
#undef ADD_TRI_COUNT
            totalUs += uint64_t(std::max<int64_t>(0, us));
            totalParallel += unsigned(parallel);
            // Every selected primitive contributes to totals. Detail for the
            // first eight or slow triangles gives actual vertex provenance.
            if (index <= 8 || us >= 10000)
            {
                const auto &c = *context;
                std::fprintf(stderr, "[GS-TRI-PROBE] n=%u elapsed=%.6f us=%lld type=%u textured=%u covered=%llu shaded=%llu z_reject=%llu date_reject=%llu alpha_no_fb=%llu bounds_reject=%llu invalid_depth=%llu z_write=%llu fb_write=%llu fb_masked=%llu early_reject=%llu test=%llx zbuf=%llx frame=%x/%u/%x/%x tex=%x/%x tex1=%llx clamp=%llx alpha=%llx xyoffset=%u,%u scissor=%u,%u,%u,%u parallel=%u\n",
                    index, elapsed, static_cast<long long>(us), type, unsigned(textured),
                    static_cast<unsigned long long>(counts.covered), static_cast<unsigned long long>(counts.shaded),
                    static_cast<unsigned long long>(counts.zRejected), static_cast<unsigned long long>(counts.dateRejected),
                    static_cast<unsigned long long>(counts.alphaNoFramebuffer), static_cast<unsigned long long>(counts.boundsRejected),
                    static_cast<unsigned long long>(counts.invalidDepth), static_cast<unsigned long long>(counts.depthWrites),
                    static_cast<unsigned long long>(counts.framebufferWrites), static_cast<unsigned long long>(counts.framebufferMasked),
                    static_cast<unsigned long long>(counts.earlyRejected),
                    static_cast<unsigned long long>(c.test), static_cast<unsigned long long>(c.zbuf),
                    c.frame.fbp, c.frame.fbw, unsigned(c.frame.psm), c.frame.fbmsk, c.tex0.tbp0, unsigned(c.tex0.psm),
                    static_cast<unsigned long long>(c.tex1), static_cast<unsigned long long>(c.clamp),
                    static_cast<unsigned long long>(c.alpha), c.xyoffset.ofx, c.xyoffset.ofy,
                    c.scissor.x0, c.scissor.y0, c.scissor.x1, c.scissor.y1, unsigned(parallel));
                for (unsigned i = 0; i < 3; ++i)
                {
                    const auto &v = vertices[i];
                    std::fprintf(stderr, "[GS-TRI-VERTEX] n=%u v=%u xyz=%.9g,%.9g,%u stq=%.9g,%.9g,%.9g rgba=%u,%u,%u,%u\n",
                        index, i, double(v.x), double(v.y), v.z, double(v.s), double(v.t), double(v.q),
                        unsigned(v.r), unsigned(v.g), unsigned(v.b), unsigned(v.a));
                }
            }
            // Cumulative output is outside rasterization and has a finite
            // budget even if the requested time window outlasts the game.
            std::fprintf(stderr, "[GS-TRI-TOTAL] n=%u limit=%u elapsed=%.6f us=%llu covered=%llu shaded=%llu z_reject=%llu date_reject=%llu alpha_no_fb=%llu bounds_reject=%llu invalid_depth=%llu z_write=%llu fb_write=%llu fb_masked=%llu early_reject=%llu parallel=%llu\n",
                index, limit, elapsed, static_cast<unsigned long long>(totalUs),
                static_cast<unsigned long long>(total.covered), static_cast<unsigned long long>(total.shaded),
                static_cast<unsigned long long>(total.zRejected), static_cast<unsigned long long>(total.dateRejected),
                static_cast<unsigned long long>(total.alphaNoFramebuffer), static_cast<unsigned long long>(total.boundsRejected),
                static_cast<unsigned long long>(total.invalidDepth), static_cast<unsigned long long>(total.depthWrites),
                static_cast<unsigned long long>(total.framebufferWrites), static_cast<unsigned long long>(total.framebufferMasked),
                static_cast<unsigned long long>(total.earlyRejected), static_cast<unsigned long long>(totalParallel));
        }
    };

    thread_local uint32_t t_pixelDepth = 0;
    struct PixelDepthScope
    {
        uint32_t previous;
        explicit PixelDepthScope(uint32_t z = 0) : previous(t_pixelDepth) { t_pixelDepth = z; }
        ~PixelDepthScope() { t_pixelDepth = previous; }
    };

    uint32_t depthFromDouble(double z)
    {
        return z <= 0.0 ? 0u : z >= 4294967295.0 ? 0xFFFFFFFFu : static_cast<uint32_t>(z);
    }

    bool needsPixelDepthOrDate(const GSContext &ctx)
    {
        return (ctx.test & (1ull << 14)) != 0 ||
               ((ctx.test & (1ull << 16)) != 0 &&
                (((ctx.test >> 17) & 3u) != 1u || (ctx.zbuf & (1ull << 32)) == 0));
    }

    // Untextured CT32/24 sprites have no cross-pixel texture/palette reads.
    // CT32/24 and Z32/24 use bijective page swizzles: distinct logical rows
    // own distinct words if X remains within the physical framebuffer width.
    // Prove complete touched pages nonwrapping and disjoint, so destination
    // blending/DATE and Z reads/writes cannot observe another band's output.
    bool spriteDepthParallelSafe(const GSContext &ctx, uint32_t vramSize,
                                 int x0, int y0, int x1, int y1)
    {
        if ((ctx.frame.psm != GS_PSM_CT32 && ctx.frame.psm != GS_PSM_CT24) ||
            ((ctx.zbuf >> 24) & 15u) > 1u || ctx.frame.fbw == 0u ||
            x0 < 0 || y0 < 0 || x1 < x0 || y1 < y0 ||
            uint64_t(x1) >= uint64_t(ctx.frame.fbw) * 64u)
            return false;
        const uint64_t first = uint64_t(y0 / 32) * ctx.frame.fbw + unsigned(x0 / 64);
        const uint64_t last = uint64_t(y1 / 32) * ctx.frame.fbw + unsigned(x1 / 64);
        const uint64_t fbBegin = (uint64_t(ctx.frame.fbp) + first) * 8192u;
        const uint64_t fbEnd = (uint64_t(ctx.frame.fbp) + last + 1u) * 8192u;
        const uint64_t zBegin = ((ctx.zbuf & 0x1FFu) + first) * 8192u;
        const uint64_t zEnd = ((ctx.zbuf & 0x1FFu) + last + 1u) * 8192u;
        return fbEnd <= vramSize && zEnd <= vramSize &&
               (fbEnd <= zBegin || zEnd <= fbBegin);
    }

    uint32_t depthAddress(uint32_t block, uint32_t width, uint8_t format, uint32_t x, uint32_t y)
    {
        if (format == 2u || format == 10u)
            return format == 2u ? GSPSMCT16::addrPSMZ16(block, width, x, y)
                                 : GSPSMCT16::addrPSMZ16S(block, width, x, y);
        // Z32/Z24 have CT32's columns, with the page block index XOR 0x18.
        const uint32_t page = (block >> 5) + (y >> 5) * width + (x >> 6);
        const uint32_t blockId = (block & 31u) +
            (GSPSMCT32::blockTable32[(y >> 3) & 3u][(x >> 3) & 7u] ^ 24u);
        return (page << 13) + ((blockId >> 5) << 13) + (blockId & 31u) * 256u +
            uint32_t(GSPSMCT32::columnTable32[y & 7u][x & 7u]) * 4u;
    }

    // Per-sprite palette cache (drawSprite): lookupCLUT() decoded once per index instead of
    // per texel sample. Only enabled when the sprite cannot overwrite the palette in VRAM.
    struct ClutCache
    {
        bool valid = false;
        uint32_t table[256];
    };
    thread_local ClutCache t_clutCache;

    // A triangle can cache a palette entry only after proving its actual read
    // span is outside every page its framebuffer/depth writes could touch.
    // Index texels stay live; entries overlapping either output stay live too.
    struct TrianglePaletteCache
    {
        uint32_t colors[256];
        uint8_t states[256]; // 0 unknown, 1 live/aliased, 2 cached
        uint64_t frameStart = 0, frameEnd = 0;
        uint64_t depthStart = 0, depthEnd = 0;
        uint32_t vramSize = 0;
        bool depthWrites = false, allDepthPages = false;

        bool apart(uint64_t offset, uint32_t bytes) const
        {
            const uint64_t end = offset + bytes;
            if (end > vramSize || (offset < frameEnd && end > frameStart)) return false;
            if (!depthWrites) return true;
            if (allDepthPages) return false;
            if (depthEnd <= vramSize)
                return end <= depthStart || offset >= depthEnd;
            // Depth writes wrap, unlike the framebuffer and CLUT reads.
            return end <= depthStart && offset >= depthEnd - vramSize;
        }
    };
    thread_local TrianglePaletteCache *t_trianglePalette = nullptr;

    struct TrianglePaletteScope
    {
        TrianglePaletteCache cache;
        TrianglePaletteCache *previous = t_trianglePalette;
        TrianglePaletteScope(const GSContext &ctx, uint32_t vramSize, bool enabled,
                             int minX, int minY, int maxX, int maxY)
        {
            if (!enabled) return;
            std::fill_n(cache.states, 256, uint8_t(0));
            cache.vramSize = vramSize;
            const uint64_t width = ctx.frame.fbw ? ctx.frame.fbw : 1u;
            const bool frame16 = ctx.frame.psm == GS_PSM_CT16 || ctx.frame.psm == GS_PSM_CT16S;
            // Every swizzled byte in a page remains inside its 8192-byte page.
            // Include the holes between rows/columns: this is a conservative
            // superset, including widths smaller than the triangle's X range.
            const uint64_t firstFramePage = ctx.frame.fbp + uint64_t(minY / (frame16 ? 64 : 32)) * width + minX / 64;
            const uint64_t lastFramePage = ctx.frame.fbp + uint64_t(maxY / (frame16 ? 64 : 32)) * width + maxX / 64;
            cache.frameStart = firstFramePage * 8192u;
            cache.frameEnd = (lastFramePage + 1u) * 8192u;
            if (!frame16 && ctx.frame.psm != GS_PSM_CT32 && ctx.frame.psm != GS_PSM_CT24)
            {
                cache.frameStart = 0;
                cache.frameEnd = vramSize;
            }
            cache.depthWrites = (ctx.test & (1ull << 16)) != 0 && (ctx.zbuf & (1ull << 32)) == 0;
            if (cache.depthWrites)
            {
                const unsigned format = unsigned((ctx.zbuf >> 24) & 15u);
                const bool depth16 = format == 2u || format == 10u;
                const uint64_t firstDepthPage = (ctx.zbuf & 0x1FFu) + uint64_t(minY / (depth16 ? 64 : 32)) * width + minX / 64;
                const uint64_t lastDepthPage = (ctx.zbuf & 0x1FFu) + uint64_t(maxY / (depth16 ? 64 : 32)) * width + maxX / 64;
                const uint64_t span = (lastDepthPage - firstDepthPage + 1u) * 8192u;
                cache.allDepthPages = !vramSize || (vramSize % 8192u) != 0 || span >= vramSize ||
                    (format != 0u && format != 1u && !depth16);
                if (!cache.allDepthPages)
                {
                    cache.depthStart = (firstDepthPage * 8192u) % vramSize;
                    cache.depthEnd = cache.depthStart + span;
                }
            }
            t_trianglePalette = &cache;
        }
        ~TrianglePaletteScope() { t_trianglePalette = previous; }
    };

    struct DecodedTexelCache
    {
        int x = 0, y = 0, width = 0, height = 0;
        std::vector<uint32_t> pixels;
    };
    thread_local const DecodedTexelCache *t_decodedTexels = nullptr;

    struct DecodedTexelScope
    {
        const DecodedTexelCache *previous;
        explicit DecodedTexelScope(const DecodedTexelCache *cache) : previous(t_decodedTexels)
        {
            t_decodedTexels = cache;
        }
        ~DecodedTexelScope() { t_decodedTexels = previous; }
    };

    struct ClutCacheScope
    {
        ~ClutCacheScope() { t_clutCache.valid = false; }
    };

    // Sprite workers retain TLS between tasks. A triangle must not inherit a
    // sprite's palette or decoded texture, and its depth/probe are band-local.
    struct TriangleBandTlsScope
    {
        bool enabled;
        uint32_t depth = 0;
        bool clutValid = false;
        const DecodedTexelCache *decoded = nullptr;
        TriangleProbeCounts *probe = nullptr;
        TrianglePaletteCache *palette = nullptr;
        TriangleBandTlsScope(bool active, TriangleProbeCounts *counts) : enabled(active)
        {
            if (!enabled) return;
            depth = t_pixelDepth; clutValid = t_clutCache.valid;
            decoded = t_decodedTexels; probe = t_triangleProbe; palette = t_trianglePalette;
            t_pixelDepth = 0; t_clutCache.valid = false;
            t_decodedTexels = nullptr; t_triangleProbe = counts; t_trianglePalette = nullptr;
        }
        ~TriangleBandTlsScope()
        {
            if (!enabled) return;
            t_pixelDepth = depth; t_clutCache.valid = clutValid;
            t_decodedTexels = decoded; t_triangleProbe = probe; t_trianglePalette = palette;
        }
    };

    // Row-band parallelism for large sprites (D39). Every pixel of a sprite is written once
    // and blending reads only that pixel's own destination, so splitting rows across
    // threads gives bit-identical results (callers exclude texture/frame overlap).
    class RowPool
    {
    public:
        static RowPool &get()
        {
            static RowPool pool;
            return pool;
        }

        // Runs fn(yBegin, yEnd) over [y0, y1] in bands; returns when all bands are done.
        void run(int y0, int y1, const std::function<void(int, int)> &fn)
        {
            std::lock_guard<std::mutex> runLock(m_runMutex);
            startWorkers();
            if (m_threads.empty() || y1 - y0 < 16)
            {
                fn(y0, y1);
                return;
            }
            {
                std::lock_guard<std::mutex> lock(m_m);
                m_fn = &fn;
                m_next.store(y0);
                m_end = y1;
                m_band = std::max(4, (y1 - y0 + 1) / static_cast<int>(4 * (m_threads.size() + 1)));
                m_pending = static_cast<int>(m_threads.size());
                ++m_generation;
            }
            m_cv.notify_all();
            work();
            std::unique_lock<std::mutex> lock(m_m);
            m_doneCv.wait(lock, [this] { return m_pending == 0; });
            m_fn = nullptr;
        }

        // Called only after the GS worker/current sprite has joined. The run
        // mutex additionally protects standalone synchronous callers.
        void shutdown()
        {
            std::lock_guard<std::mutex> runLock(m_runMutex);
            {
                std::lock_guard<std::mutex> lock(m_m);
                m_stop = true;
            }
            m_cv.notify_all();
            for (auto &worker : m_threads)
                if (worker.joinable()) worker.join();
            m_threads.clear();
            m_generation = 0;
            m_pending = 0;
            m_fn = nullptr;
        }

        ~RowPool() { shutdown(); }

    private:
        RowPool()
        {
        }

        void startWorkers()
        {
            if (!m_threads.empty()) return;
            m_stop = false;
            static const bool off = std::getenv("REO_GS_NO_PARALLEL") != nullptr;
            const unsigned hw = std::thread::hardware_concurrency();
            const unsigned n = off ? 0u : std::min(6u, hw > 4u ? hw / 2u : 1u);
            for (unsigned i = 0; i < n; ++i)
                m_threads.emplace_back([this] { workerMain(); });
        }

        void work()
        {
            for (;;)
            {
                if (ps2GsWorkerStopRequested()) return;
                const int b = m_next.fetch_add(m_band);
                if (b > m_end)
                    return;
                (*m_fn)(b, std::min(m_end, b + m_band - 1));
            }
        }

        void workerMain()
        {
            uint64_t seen = 0;
            for (;;)
            {
                {
                    std::unique_lock<std::mutex> lock(m_m);
                    m_cv.wait(lock, [&] { return m_stop || m_generation != seen; });
                    if (m_stop) return;
                    seen = m_generation;
                }
                work();
                std::lock_guard<std::mutex> lock(m_m);
                if (--m_pending == 0)
                    m_doneCv.notify_all();
            }
        }

        std::vector<std::thread> m_threads;
        std::mutex m_runMutex, m_m;
        std::condition_variable m_cv, m_doneCv;
        const std::function<void(int, int)> *m_fn = nullptr;
        std::atomic<int> m_next{0};
        int m_end = 0, m_band = 1, m_pending = 0;
        uint64_t m_generation = 0;
        bool m_stop = false;
    };
}

void ps2GsJoinRasterWorkers()
{
    RowPool::get().shutdown();
}

#include <atomic>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>

using namespace GSInternal;

namespace
{
    float fabsQ(float q)
    {
        return (std::fabs(q) > 1.0e-8f) ? q : 1.0f;
    }

    uint32_t decodePSMCT16(uint16_t pixel)
    {
        const uint32_t r = ((pixel >> 0) & 0x1Fu) << 3;
        const uint32_t g = ((pixel >> 5) & 0x1Fu) << 3;
        const uint32_t b = ((pixel >> 10) & 0x1Fu) << 3;
        const uint32_t a = (pixel & 0x8000u) ? 0x80u : 0u;
        return r | (g << 8) | (b << 16) | (a << 24);
    }

    uint32_t applyTexa(const GSTexaReg &texa, uint8_t psm, uint32_t texel)
    {
        if (psm == GS_PSM_CT32)
            return texel;

        const uint8_t r = static_cast<uint8_t>(texel & 0xFFu);
        const uint8_t g = static_cast<uint8_t>((texel >> 8) & 0xFFu);
        const uint8_t b = static_cast<uint8_t>((texel >> 16) & 0xFFu);
        const bool rgbZero = r == 0u && g == 0u && b == 0u;
        uint8_t a = static_cast<uint8_t>((texel >> 24) & 0xFFu);

        switch (psm)
        {
        case GS_PSM_CT24:
            a = (texa.aem && rgbZero) ? 0u : texa.ta0;
            break;
        case GS_PSM_CT16:
        case GS_PSM_CT16S:
            if ((a & 0x80u) != 0u)
                a = texa.ta1;
            else
                a = (texa.aem && rgbZero) ? 0u : texa.ta0;
            break;
        default:
            break;
        }

        return (texel & 0x00FFFFFFu) | (static_cast<uint32_t>(a) << 24);
    }

    uint16_t encodePSMCT16(uint8_t r, uint8_t g, uint8_t b, uint8_t a)
    {
        return static_cast<uint16_t>(((r >> 3) & 0x1Fu) |
                                     (((g >> 3) & 0x1Fu) << 5) |
                                     (((b >> 3) & 0x1Fu) << 10) |
                                     ((a >= 0x40u) ? 0x8000u : 0u));
    }

    uint32_t addrPSMCT16Family(uint32_t basePtr, uint32_t width, uint8_t psm, uint32_t x, uint32_t y)
    {
        switch (psm)
        {
        case GS_PSM_CT16:
            return GSPSMCT16::addrPSMCT16(basePtr, width, x, y);
        case GS_PSM_CT16S:
            return GSPSMCT16::addrPSMCT16S(basePtr, width, x, y);
        case GS_PSM_Z16:
            return GSPSMCT16::addrPSMZ16(basePtr, width, x, y);
        case GS_PSM_Z16S:
            return GSPSMCT16::addrPSMZ16S(basePtr, width, x, y);
        default:
            return 0u;
        }
    }

    enum class EarlyTriangleResult { Survives, Bounds, Date, Depth, InvalidDepth };

    // Experimental read-only rejection. Survivors still run the complete tested
    // writer, preserving alpha-failure handling, destination snapshots, masks
    // and live texture/frame/depth aliases. No texture or palette cache is added.
    EarlyTriangleResult testTriangleBeforeShading(const GSContext &ctx, const uint8_t *vram,
                                                  uint32_t vramSize, int x, int y, uint32_t z)
    {
        if (x < ctx.scissor.x0 || x > ctx.scissor.x1 || y < ctx.scissor.y0 || y > ctx.scissor.y1)
            return EarlyTriangleResult::Bounds;
        const uint32_t width = ctx.frame.fbw ? ctx.frame.fbw : 1u;
        const bool frame16 = ctx.frame.psm == GS_PSM_CT16 || ctx.frame.psm == GS_PSM_CT16S;
        const uint32_t frameBytes = frame16 ? 2u : 4u;
        const uint32_t frameBlock = GSInternal::framePageBaseToBlock(ctx.frame.fbp);
        const uint32_t frameOffset = ctx.frame.psm == GS_PSM_CT32 || ctx.frame.psm == GS_PSM_CT24
            ? GSPSMCT32::addrPSMCT32(frameBlock, width, uint32_t(x), uint32_t(y))
            : addrPSMCT16Family(frameBlock, width, ctx.frame.psm, uint32_t(x), uint32_t(y));
        if (frameOffset + frameBytes > vramSize) return EarlyTriangleResult::Bounds;
        if ((ctx.test & (1ull << 14)) != 0)
        {
            if (ctx.frame.psm == GS_PSM_CT24) return EarlyTriangleResult::Date;
            uint32_t destination = 0;
            std::memcpy(&destination, vram + frameOffset, frameBytes);
            if (((destination >> (frame16 ? 15u : 31u)) & 1u) != ((ctx.test >> 15) & 1u))
                return EarlyTriangleResult::Date;
        }
        if ((ctx.test & (1ull << 16)) == 0) return EarlyTriangleResult::Survives;
        const unsigned function = unsigned((ctx.test >> 17) & 3u);
        if (function == 0) return EarlyTriangleResult::Depth;
        const uint8_t format = uint8_t((ctx.zbuf >> 24) & 15u);
        if (format != 0 && format != 1 && format != 2 && format != 10)
            return EarlyTriangleResult::InvalidDepth;
        const uint32_t bytes = format == 2 || format == 10 ? 2u : 4u;
        const uint32_t mask = format == 1 ? 0xFFFFFFu : bytes == 2 ? 0xFFFFu : 0xFFFFFFFFu;
        const uint32_t block = uint32_t(ctx.zbuf & 0x1FFu) << 5;
        if (!vramSize) return EarlyTriangleResult::Bounds;
        const uint32_t offset = depthAddress(block, width, format, uint32_t(x), uint32_t(y)) % vramSize;
        if (offset + bytes > vramSize) return EarlyTriangleResult::Bounds;
        if (function > 1)
        {
            uint32_t destination = 0;
            std::memcpy(&destination, vram + offset, bytes);
            destination &= mask;
            const uint32_t source = std::min(z, mask); // Triangle format overflow clamps.
            if (function == 2 ? source < destination : source <= destination)
                return EarlyTriangleResult::Depth;
        }
        return EarlyTriangleResult::Survives;
    }

    std::atomic<uint32_t> s_debugPrimitiveCount{0};
    std::atomic<uint32_t> s_debugPixelCount{0};
    std::atomic<uint32_t> s_debugContext1PrimitiveCount{0};
    std::atomic<uint32_t> s_debugFbp150PixelCount{0};
    bool passesAlphaTest(uint64_t testReg, uint8_t alpha)
    {
        if ((testReg & 0x1u) == 0u)
            return true;

        const uint8_t atst = static_cast<uint8_t>((testReg >> 1) & 0x7u);
        const uint8_t aref = static_cast<uint8_t>((testReg >> 4) & 0xFFu);

        switch (atst)
        {
        case 0:
            return false;
        case 1:
            return true;
        case 2:
            return alpha < aref;
        case 3:
            return alpha <= aref;
        case 4:
            return alpha == aref;
        case 5:
            return alpha >= aref;
        case 6:
            return alpha > aref;
        case 7:
            return alpha != aref;
        default:
            return true;
        }
    }

    struct AlphaTestResult
    {
        bool writeFramebuffer;
        bool preserveDestinationAlpha;
        bool writeDepth;
    };

    AlphaTestResult classifyAlphaTest(uint64_t testReg, uint8_t alpha)
    {
        const bool pass = passesAlphaTest(testReg, alpha);
        if (pass)
            return {true, false, true};

        // TEST.AFAIL controls what happens when the alpha comparison fails.
        switch (static_cast<uint8_t>((testReg >> 12) & 0x3u))
        {
        case 1: // FB_ONLY
            return {true, false, false};
        case 3: // RGB_ONLY
            return {true, true, false};
        case 2: // ZB_ONLY
            return {false, false, true};
        case 0: // KEEP
        default:
            return {false, false, false};
        }
    }

    struct TextureCombineResult
    {
        uint8_t r;
        uint8_t g;
        uint8_t b;
        uint8_t a;
    };

    TextureCombineResult combineTexture(const GSTex0Reg &tex,
                                        uint8_t vr,
                                        uint8_t vg,
                                        uint8_t vb,
                                        uint8_t va,
                                        uint8_t tr,
                                        uint8_t tg,
                                        uint8_t tb,
                                        uint8_t ta)
    {
        const bool textureHasAlpha = tex.tcc != 0u;
        TextureCombineResult out{tr, tg, tb, textureHasAlpha ? ta : va};

        switch (tex.tfx)
        {
        case 0: // MODULATE
            out.r = clampU8((tr * vr) >> 7);
            out.g = clampU8((tg * vg) >> 7);
            out.b = clampU8((tb * vb) >> 7);
            out.a = textureHasAlpha ? clampU8((ta * va) >> 7) : va;
            break;
        case 1: // DECAL
            out.r = tr;
            out.g = tg;
            out.b = tb;
            out.a = textureHasAlpha ? ta : va;
            break;
        case 2: // HIGHLIGHT
            out.r = clampU8(((tr * vr) >> 7) + va);
            out.g = clampU8(((tg * vg) >> 7) + va);
            out.b = clampU8(((tb * vb) >> 7) + va);
            out.a = textureHasAlpha ? clampU8(ta + va) : va;
            break;
        case 3: // HIGHLIGHT2
            out.r = clampU8(((tr * vr) >> 7) + va);
            out.g = clampU8(((tg * vg) >> 7) + va);
            out.b = clampU8(((tb * vb) >> 7) + va);
            out.a = textureHasAlpha ? ta : va;
            break;
        default:
            out.r = tr;
            out.g = tg;
            out.b = tb;
            out.a = textureHasAlpha ? ta : va;
            break;
        }

        return out;
    }

    uint32_t swizzleClutIndexCSM1(uint32_t index)
    {
        return (index & 0xE7u) | ((index & 0x08u) << 1u) | ((index & 0x10u) >> 1u);
    }

    uint32_t resolveClutIndex(uint8_t index, uint8_t csm, uint8_t csa, uint8_t sourcePsm)
    {
        uint32_t clutIndex = static_cast<uint32_t>(index);

        if (sourcePsm == GS_PSM_T4)
        {
            clutIndex = (static_cast<uint32_t>(csa) << 4u) | (clutIndex & 0x0Fu);
            if (csm == 0u)
                clutIndex = swizzleClutIndexCSM1(clutIndex);
        }
        else if (sourcePsm == GS_PSM_T8 && csm == 0u)
        {
            clutIndex = swizzleClutIndexCSM1(clutIndex);
        }

        return clutIndex;
    }

    bool tex1UsesLinearFilter(uint64_t tex1)
    {
        const uint8_t mmag = static_cast<uint8_t>((tex1 >> 5) & 0x1u);
        const uint8_t mmin = static_cast<uint8_t>((tex1 >> 6) & 0x7u);
        return mmag != 0u || mmin == 1u || (mmin & 0x4u) != 0u;
    }

    int resolveTextureCoordinate(int coordinate, int size, uint64_t clamp, bool vertical)
    {
        const unsigned mode = unsigned((clamp >> (vertical ? 2 : 0)) & 3u);
        const int minimum = int((clamp >> (vertical ? 24 : 4)) & 0x3FFu);
        const int maximum = int((clamp >> (vertical ? 34 : 14)) & 0x3FFu);
        switch (mode)
        {
        case 0: return int(uint32_t(coordinate) & uint32_t(size - 1)); // REPEAT
        case 1: return clampInt(coordinate, 0, size - 1); // CLAMP
        case 2: return std::min(std::max(coordinate, minimum), maximum); // REGION_CLAMP
        default: return int((uint32_t(coordinate) & uint32_t(minimum)) | uint32_t(maximum)); // REGION_REPEAT
        }
    }

    bool textureCoordinatesStayInDeclaredSize(uint64_t clamp)
    {
        // Region modes can address valid VRAM beyond TEX0.TW/TH. Existing
        // sprite tile/page proofs cover only the declared texture rectangle.
        return (clamp & 2u) == 0 && (clamp & 8u) == 0;
    }

    struct TriangleByteRange
    {
        uint64_t begin = 0, end = 0;
        bool overlaps(const TriangleByteRange &other) const
        {
            return begin < other.end && other.begin < end;
        }
    };

    // Complete output-coordinate domain after CLAMP, independent of the
    // interpolated UV/STQ and including all four resolved bilinear taps.
    std::pair<uint32_t, uint32_t> triangleTextureDomain(uint64_t clamp, bool vertical, uint8_t exponent)
    {
        const unsigned mode = unsigned((clamp >> (vertical ? 2 : 0)) & 3u);
        const uint32_t minimum = uint32_t((clamp >> (vertical ? 24 : 4)) & 1023u);
        const uint32_t maximum = uint32_t((clamp >> (vertical ? 34 : 14)) & 1023u);
        if (mode < 2u) return {0u, (1u << exponent) - 1u};
        if (mode == 2u) return {std::min(minimum, maximum), std::max(minimum, maximum)};
        return {maximum, minimum | maximum};
    }

    bool triangleParallelSafe(const GSContext &ctx, const GSPrimReg &prim,
                              const GSVertex *vertices, const GSTexClutReg &texclut, uint32_t vramSize,
                              int minX, int minY, int maxX, int maxY)
    {
        for (unsigned i = 0; i < 3u; ++i)
            if (!std::isfinite(vertices[i].x) || !std::isfinite(vertices[i].y) ||
                std::fabs(vertices[i].x) > 1048576.0f ||
                std::fabs(vertices[i].y) > 1048576.0f) return false;
        const uint64_t width = ctx.frame.fbw ? ctx.frame.fbw : 1u;
        if (minX < 0 || minY < 0 || maxX < minX || maxY < minY ||
            uint64_t(maxX) >= width * 64u || maxY - minY < 16 ||
            uint64_t(maxX - minX + 1) * uint64_t(maxY - minY + 1) < 32768u ||
            (ctx.frame.psm != GS_PSM_CT32 && ctx.frame.psm != GS_PSM_CT24) ||
            !vramSize || (vramSize % 8192u) != 0u)
            return false;

        const auto outputRange = [&](uint64_t base) {
            return TriangleByteRange{
                (base + uint64_t(minY / 32) * width + uint64_t(minX / 64)) * 8192u,
                (base + uint64_t(maxY / 32) * width + uint64_t(maxX / 64) + 1u) * 8192u};
        };
        const TriangleByteRange frame = outputRange(ctx.frame.fbp);
        if (frame.end > vramSize) return false;
        TriangleByteRange depth;
        if ((ctx.test & (1ull << 16)) != 0u)
        {
            const unsigned format = unsigned((ctx.zbuf >> 24) & 15u);
            const unsigned test = unsigned((ctx.test >> 17) & 3u);
            if (format > 1u || test == 0u) return false;
            if (test > 1u || (ctx.zbuf & (1ull << 32)) == 0u)
            {
                depth = outputRange(ctx.zbuf & 511u);
                // Z addressing wraps at VRAM size. Reject it here rather than
                // permitting two output rows to wrap onto the same pixel.
                if (depth.end > vramSize || frame.overlaps(depth)) return false;
            }
        }

        const auto apartFromOutputs = [&](TriangleByteRange read) {
            return read.end <= vramSize && !read.overlaps(frame) && !read.overlaps(depth);
        };
        if (!prim.tme) return true;
        const auto &tex = ctx.tex0;
        if (tex.tw > 15u || tex.th > 15u) return false;

        // Accepted barycentric weights are >=-1e-4 and sum to one. Bounds
        // below include extra rounding/extrapolation margin and reject float
        // to integer overflow without changing the serial sampler's math.
        const auto &a = vertices[0], &b = vertices[1], &c = vertices[2];
        if (prim.fst)
        {
            const auto fixedSafe = [](uint16_t a, uint16_t b, uint16_t c) {
                const double low = std::min({a, b, c}), high = std::max({a, b, c});
                const double margin = (high - low) * 0.0004 + 0.05;
                return low - margin > -1.0 && high + margin < 65536.0;
            };
            if (!fixedSafe(a.u, b.u, c.u) || !fixedSafe(a.v, b.v, c.v)) return false;
        }
        else
        {
            double maxS = 0, maxT = 0, maxQ = 0, minQ = 1.0e300;
            const bool positive = a.q > 0;
            for (const GSVertex *v : {&a, &b, &c})
            {
                if (!std::isfinite(v->s) || !std::isfinite(v->t) || !std::isfinite(v->q) ||
                    (v->q > 0) != positive) return false;
                maxS = std::max(maxS, double(std::fabs(v->s)));
                maxT = std::max(maxT, double(std::fabs(v->t)));
                maxQ = std::max(maxQ, double(std::fabs(v->q)));
                minQ = std::min(minQ, double(std::fabs(v->q)));
            }
            const double lowerQ = minQ - maxQ * 0.001;
            if (maxS > 1.0e20 || maxT > 1.0e20 || maxQ > 1.0e20 || lowerQ <= 1.0e-8 || maxS * 1.001 * double(1u << tex.tw) / lowerQ >= 1.0e9 ||
                maxT * 1.001 * double(1u << tex.th) / lowerQ >= 1.0e9) return false;
        }

        uint32_t pageWidth = 64, pageHeight = 32, stride = tex.tbw ? tex.tbw : 1u;
        switch (tex.psm)
        {
        case GS_PSM_CT32: case GS_PSM_CT24: break;
        case GS_PSM_CT16: case GS_PSM_CT16S: pageHeight = 64; break;
        case GS_PSM_T8: pageWidth = 128; pageHeight = 64; stride = std::max(uint32_t(tex.tbw) >> 1u, 1u); break;
        case GS_PSM_T4: pageWidth = 128; pageHeight = 128; stride = std::max(uint32_t(tex.tbw) >> 1u, 1u); break;
        default: return false;
        }
        const auto u = triangleTextureDomain(ctx.clamp, false, tex.tw);
        const auto v = triangleTextureDomain(ctx.clamp, true, tex.th);
        const uint64_t basePage = tex.tbp0 >> 5u;
        const TriangleByteRange texture{
            (basePage + uint64_t(v.first / pageHeight) * stride + u.first / pageWidth) * 8192u,
            (basePage + uint64_t(v.second / pageHeight) * stride + u.second / pageWidth + 1u +
             ((tex.tbp0 & 31u) != 0u ? 1u : 0u)) * 8192u};
        if (!apartFromOutputs(texture)) return false;

        if (tex.psm == GS_PSM_T4 || tex.psm == GS_PSM_T8)
        {
            const bool sixteen = tex.cpsm == GS_PSM_CT16 || tex.cpsm == GS_PSM_CT16S;
            if (!sixteen && tex.cpsm != GS_PSM_CT32 && tex.cpsm != GS_PSM_CT24) return false;
            const uint32_t clutWidth = texclut.cbw ? texclut.cbw : 1u;
            const uint32_t entries = tex.psm == GS_PSM_T4 ? 16u : 256u;
            for (uint32_t i = 0; i < entries; ++i)
            {
                const uint32_t index = resolveClutIndex(uint8_t(i), tex.csm, tex.csa, tex.psm);
                const uint32_t x = texclut.cou + (index & 15u), y = texclut.cov + (index >> 4u);
                const uint64_t offset = sixteen ? addrPSMCT16Family(tex.cbp, clutWidth, tex.cpsm, x, y)
                                                : GSPSMCT32::addrPSMCT32(tex.cbp, clutWidth, x, y);
                if (!apartFromOutputs({offset, offset + (sixteen ? 2u : 4u)})) return false;
            }
        }
        return true;
    }
    bool triangleBatchSafe(const GSContext &ctx, const GSPrimReg &prim,
                              const GSVertex *vertices, const GSTexClutReg &texclut, uint32_t vramSize,
                              int minX, int minY, int maxX, int maxY)
    {
        for (unsigned i = 0; i < 3u; ++i)
            if (!std::isfinite(vertices[i].x) || !std::isfinite(vertices[i].y) ||
                std::fabs(vertices[i].x) > 1048576.0f ||
                std::fabs(vertices[i].y) > 1048576.0f) return false;
        const uint64_t width = ctx.frame.fbw ? ctx.frame.fbw : 1u;
        if (minX < 0 || minY < 0 || maxX < minX || maxY < minY ||
            ctx.frame.fbw == 0u || uint64_t(maxX) >= width * 64u ||
            (ctx.frame.psm != GS_PSM_CT32 && ctx.frame.psm != GS_PSM_CT24) ||
            !vramSize || (vramSize % 8192u) != 0u)
            return false;

        const auto outputRange = [&](uint64_t base) {
            return TriangleByteRange{
                (base + uint64_t(minY / 32) * width + uint64_t(minX / 64)) * 8192u,
                (base + uint64_t(maxY / 32) * width + uint64_t(maxX / 64) + 1u) * 8192u};
        };
        const TriangleByteRange frame = outputRange(ctx.frame.fbp);
        if (frame.end > vramSize) return false;
        TriangleByteRange depth;
        if ((ctx.test & (1ull << 16)) != 0u)
        {
            const unsigned format = unsigned((ctx.zbuf >> 24) & 15u);
            const unsigned test = unsigned((ctx.test >> 17) & 3u);
            if (format > 1u || test == 0u) return false;
            if (test > 1u || (ctx.zbuf & (1ull << 32)) == 0u)
            {
                depth = outputRange(ctx.zbuf & 511u);
                // Z addressing wraps at VRAM size. Reject it here rather than
                // permitting two output rows to wrap onto the same pixel.
                if (depth.end > vramSize || frame.overlaps(depth)) return false;
            }
        }

        const auto apartFromOutputs = [&](TriangleByteRange read) {
            return read.end <= vramSize && !read.overlaps(frame) && !read.overlaps(depth);
        };
        if (!prim.tme) return true;
        const auto &tex = ctx.tex0;
        if (tex.tw > 15u || tex.th > 15u) return false;

        // Accepted barycentric weights are >=-1e-4 and sum to one. Bounds
        // below include extra rounding/extrapolation margin and reject float
        // to integer overflow without changing the serial sampler's math.
        const auto &a = vertices[0], &b = vertices[1], &c = vertices[2];
        if (prim.fst)
        {
            const auto fixedSafe = [](uint16_t a, uint16_t b, uint16_t c) {
                const double low = std::min({a, b, c}), high = std::max({a, b, c});
                const double margin = (high - low) * 0.0004 + 0.05;
                return low - margin > -1.0 && high + margin < 65536.0;
            };
            if (!fixedSafe(a.u, b.u, c.u) || !fixedSafe(a.v, b.v, c.v)) return false;
        }
        else
        {
            double maxS = 0, maxT = 0, maxQ = 0, minQ = 1.0e300;
            const bool positive = a.q > 0;
            for (const GSVertex *v : {&a, &b, &c})
            {
                if (!std::isfinite(v->s) || !std::isfinite(v->t) || !std::isfinite(v->q) ||
                    (v->q > 0) != positive) return false;
                maxS = std::max(maxS, double(std::fabs(v->s)));
                maxT = std::max(maxT, double(std::fabs(v->t)));
                maxQ = std::max(maxQ, double(std::fabs(v->q)));
                minQ = std::min(minQ, double(std::fabs(v->q)));
            }
            const double lowerQ = minQ - maxQ * 0.001;
            if (maxS > 1.0e20 || maxT > 1.0e20 || maxQ > 1.0e20 || lowerQ <= 1.0e-8 || maxS * 1.001 * double(1u << tex.tw) / lowerQ >= 1.0e9 ||
                maxT * 1.001 * double(1u << tex.th) / lowerQ >= 1.0e9) return false;
        }

        uint32_t pageWidth = 64, pageHeight = 32, stride = tex.tbw ? tex.tbw : 1u;
        switch (tex.psm)
        {
        case GS_PSM_CT32: case GS_PSM_CT24: break;
        case GS_PSM_CT16: case GS_PSM_CT16S: pageHeight = 64; break;
        case GS_PSM_T8: pageWidth = 128; pageHeight = 64; stride = std::max(uint32_t(tex.tbw) >> 1u, 1u); break;
        case GS_PSM_T4: pageWidth = 128; pageHeight = 128; stride = std::max(uint32_t(tex.tbw) >> 1u, 1u); break;
        default: return false;
        }
        const auto u = triangleTextureDomain(ctx.clamp, false, tex.tw);
        const auto v = triangleTextureDomain(ctx.clamp, true, tex.th);
        const uint64_t basePage = tex.tbp0 >> 5u;
        const TriangleByteRange texture{
            (basePage + uint64_t(v.first / pageHeight) * stride + u.first / pageWidth) * 8192u,
            (basePage + uint64_t(v.second / pageHeight) * stride + u.second / pageWidth + 1u +
             ((tex.tbp0 & 31u) != 0u ? 1u : 0u)) * 8192u};
        if (!apartFromOutputs(texture)) return false;

        if (tex.psm == GS_PSM_T4 || tex.psm == GS_PSM_T8)
        {
            const bool sixteen = tex.cpsm == GS_PSM_CT16 || tex.cpsm == GS_PSM_CT16S;
            if (!sixteen && tex.cpsm != GS_PSM_CT32 && tex.cpsm != GS_PSM_CT24) return false;
            const uint32_t clutWidth = texclut.cbw ? texclut.cbw : 1u;
            const uint32_t entries = tex.psm == GS_PSM_T4 ? 16u : 256u;
            for (uint32_t i = 0; i < entries; ++i)
            {
                const uint32_t index = resolveClutIndex(uint8_t(i), tex.csm, tex.csa, tex.psm);
                const uint32_t x = texclut.cou + (index & 15u), y = texclut.cov + (index >> 4u);
                const uint64_t offset = sixteen ? addrPSMCT16Family(tex.cbp, clutWidth, tex.cpsm, x, y)
                                                : GSPSMCT32::addrPSMCT32(tex.cbp, clutWidth, x, y);
                if (!apartFromOutputs({offset, offset + (sixteen ? 2u : 4u)})) return false;
            }
        }
        return true;
    }

    bool spriteTextureDepthParallelSafe(const GSContext &ctx, const GSTexClutReg &texclut,
                                       uint32_t vramSize, int x0, int y0, int x1, int y1,
                                       float u0, float v0, float u1, float v1)
    {
        if (!spriteDepthParallelSafe(ctx, vramSize, x0, y0, x1, y1)) return false;
        // Clipped sample centers stay inside the sprite's endpoint interval.
        // This conservative finite bound keeps both STQ integer conversions
        // and FST's UV*16/lround conversion safely inside signed integer range.
        for (float coordinate : {u0, v0, u1, v1})
            if (!std::isfinite(coordinate) || std::fabs(coordinate) > 1000000.0f) return false;
        const auto outputRange = [&](uint64_t base) {
            return TriangleByteRange{
                (base + uint64_t(y0 / 32) * ctx.frame.fbw + unsigned(x0 / 64)) * 8192u,
                (base + uint64_t(y1 / 32) * ctx.frame.fbw + unsigned(x1 / 64) + 1u) * 8192u};
        };
        const auto frame = outputRange(ctx.frame.fbp);
        const auto depth = outputRange(ctx.zbuf & 511u);
        const auto apart = [&](TriangleByteRange read) {
            return read.end <= vramSize && !read.overlaps(frame) && !read.overlaps(depth);
        };
        const auto &tex = ctx.tex0;
        if (tex.tw > 15u || tex.th > 15u) return false;
        uint32_t pageWidth = 64, pageHeight = 32, stride = tex.tbw ? tex.tbw : 1u;
        switch (tex.psm)
        {
        case GS_PSM_CT32: case GS_PSM_CT24: break;
        case GS_PSM_CT16: case GS_PSM_CT16S: pageHeight = 64; break;
        case GS_PSM_T8:
            if (tex.tbw == 0u) return false;
            pageWidth = 128; pageHeight = 64;
            stride = std::max(uint32_t(tex.tbw) >> 1u, 1u); break;
        case GS_PSM_T4:
            pageWidth = 128; pageHeight = 128;
            stride = std::max(uint32_t(tex.tbw) >> 1u, 1u); break;
        default: return false;
        }
        // This includes every possible resolved nearest/bilinear tap, including
        // region modes beyond TEX0.TW/TH and non-page-aligned TBP spill pages.
        const auto u = triangleTextureDomain(ctx.clamp, false, tex.tw);
        const auto v = triangleTextureDomain(ctx.clamp, true, tex.th);
        const uint64_t base = tex.tbp0 >> 5u;
        if (!apart({(base + uint64_t(v.first / pageHeight) * stride + u.first / pageWidth) * 8192u,
                    (base + uint64_t(v.second / pageHeight) * stride + u.second / pageWidth + 1u +
                     ((tex.tbp0 & 31u) != 0u ? 1u : 0u)) * 8192u})) return false;
        if (tex.psm == GS_PSM_T4 || tex.psm == GS_PSM_T8)
        {
            const bool sixteen = tex.cpsm == GS_PSM_CT16 || tex.cpsm == GS_PSM_CT16S;
            if (!sixteen && tex.cpsm != GS_PSM_CT32 && tex.cpsm != GS_PSM_CT24) return false;
            const uint32_t width = texclut.cbw ? texclut.cbw : 1u;
            const unsigned entries = tex.psm == GS_PSM_T4 ? 16u : 256u;
            for (unsigned i = 0; i < entries; ++i)
            {
                const uint32_t index = resolveClutIndex(uint8_t(i), tex.csm, tex.csa, tex.psm);
                const uint32_t x = texclut.cou + (index & 15u), y = texclut.cov + (index >> 4u);
                const uint64_t offset = sixteen ? addrPSMCT16Family(tex.cbp, width, tex.cpsm, x, y)
                                                : GSPSMCT32::addrPSMCT32(tex.cbp, width, x, y);
                if (!apart({offset, offset + (sixteen ? 2u : 4u)})) return false;
            }
        }
        return true;
    }

    uint8_t lerpChannel(uint8_t c00, uint8_t c10, uint8_t c01, uint8_t c11, float fx, float fy)
    {
        const float top = static_cast<float>(c00) + (static_cast<float>(c10) - static_cast<float>(c00)) * fx;
        const float bottom = static_cast<float>(c01) + (static_cast<float>(c11) - static_cast<float>(c01)) * fx;
        return clampU8(static_cast<int>(std::lround(top + (bottom - top) * fy)));
    }
}


void ps2GsTriangleBatchBegin(GS* gs) {
    if(!triangleBatchEnabled())return;
    auto& b=t_triangleBatch;
    if(b.depth)flushTriangleBatch(b.owner);
    else b.owner=gs;
    ++b.depth;
}
void ps2GsTriangleBatchEnd(GS* gs) {
    if(!triangleBatchEnabled())return;
    auto& b=t_triangleBatch;
    if(b.depth==1&&b.owner==gs)flushTriangleBatch(gs);
    if(b.depth&&!--b.depth) {b.owner=nullptr;b.count=0;b.render={};}
}
void ps2GsTriangleBatchBarrier(GS* gs) {if(triangleBatchEnabled())flushTriangleBatch(gs);}
uint64_t ps2GsTriangleBatchStat(unsigned index) {
    return index==0?s_batchParallel.load():index==1?s_batchParallelTriangles.load():s_batchSerialTriangles.load();
}
void ps2GsTriangleBatchTestCancelAfterRows(uint64_t rows) {
    s_batchTestRows=0;s_batchTestCancelled=false;s_batchTestRowLimit=rows;
}

void GSRasterizer::drawPrimitive(GS *gs)
{
    const PixelDepthScope primitiveDepth;
    if(gs->m_prim.type!=GS_PRIM_TRIANGLE&&gs->m_prim.type!=GS_PRIM_TRISTRIP&&gs->m_prim.type!=GS_PRIM_TRIFAN)
        ps2GsTriangleBatchBarrier(gs);
    // Opt-in late original draw states. Record each distinct pipeline key once,
    // bounded independently of primitive count, without pixel-loop logging.
    static const char *pipelineAt = std::getenv("REO_GS_PIPELINE_AT");
    if (pipelineAt)
    {
        using Clock = std::chrono::steady_clock;
        static const auto epoch = Clock::now();
        static const double at = std::max(0.0, std::strtod(pipelineAt, nullptr));
        static const unsigned limit = [] {
            const char *env = std::getenv("REO_GS_PIPELINE_COUNT");
            return unsigned(std::clamp(env ? std::atoi(env) : 128, 1, 512));
        }();
        static std::vector<std::array<uint64_t, 10>> seen;
        const double elapsed = std::chrono::duration<double>(Clock::now() - epoch).count();
        if (seen.size() < limit && elapsed >= at)
        {
            const auto &c = gs->activeContext();
            const uint64_t flags = gs->m_prim.type | (uint64_t(gs->m_prim.ctxt) << 8) |
                (uint64_t(gs->m_prim.tme) << 9) | (uint64_t(gs->m_prim.fst) << 10) |
                (uint64_t(gs->m_prim.abe) << 11);
            const std::array<uint64_t, 10> key{flags, c.test, c.zbuf, c.alpha,
                c.frame.fbp, c.frame.psm, c.frame.fbmsk, c.tex0.psm, c.fba, c.clamp};
            if (std::find(seen.begin(), seen.end(), key) == seen.end())
            {
                seen.push_back(key);
                std::fprintf(stderr, "[GS-PIPELINE] n=%zu elapsed=%.6f flags=%llx test=%llx zbuf=%llx alpha=%llx frame=%x/%u/%x/%x tex=%x/%x fba=%llx z=%u,%u,%u clamp=%llx\n",
                    seen.size(), elapsed, static_cast<unsigned long long>(flags),
                    static_cast<unsigned long long>(c.test), static_cast<unsigned long long>(c.zbuf),
                    static_cast<unsigned long long>(c.alpha), c.frame.fbp, c.frame.fbw,
                    unsigned(c.frame.psm), c.frame.fbmsk, c.tex0.tbp0, unsigned(c.tex0.psm),
                    static_cast<unsigned long long>(c.fba), gs->m_vtxQueue[0].z,
                    gs->m_vtxQueue[1].z, gs->m_vtxQueue[2].z, static_cast<unsigned long long>(c.clamp));
            }
        }
    }
    const auto &ctx = gs->activeContext();
    PS2_IF_AGRESSIVE_LOGS({
        const uint32_t primitiveIndex = s_debugPrimitiveCount.fetch_add(1u, std::memory_order_relaxed);
        if (primitiveIndex < 64u)
        {
            std::cout << "[gs:prim] idx=" << primitiveIndex
                      << " type=" << static_cast<uint32_t>(gs->m_prim.type)
                      << " tme=" << static_cast<uint32_t>(gs->m_prim.tme)
                      << " abe=" << static_cast<uint32_t>(gs->m_prim.abe)
                      << " fst=" << static_cast<uint32_t>(gs->m_prim.fst)
                      << " ctxt=" << static_cast<uint32_t>(gs->m_prim.ctxt)
                      << " fbp=" << ctx.frame.fbp
                      << " fbw=" << ctx.frame.fbw
                      << " psm=0x" << std::hex << static_cast<uint32_t>(ctx.frame.psm) << std::dec
                      << " tex0=("
                      << "tbp0=" << ctx.tex0.tbp0
                      << " tbw=" << static_cast<uint32_t>(ctx.tex0.tbw)
                      << " psm=0x" << std::hex << static_cast<uint32_t>(ctx.tex0.psm) << std::dec
                      << " tw=" << static_cast<uint32_t>(ctx.tex0.tw)
                      << " th=" << static_cast<uint32_t>(ctx.tex0.th)
                      << " tcc=" << static_cast<uint32_t>(ctx.tex0.tcc)
                      << " tfx=" << static_cast<uint32_t>(ctx.tex0.tfx)
                      << " cbp=" << ctx.tex0.cbp
                      << " cpsm=0x" << std::hex << static_cast<uint32_t>(ctx.tex0.cpsm) << std::dec
                      << " csm=" << static_cast<uint32_t>(ctx.tex0.csm)
                      << " csa=" << static_cast<uint32_t>(ctx.tex0.csa)
                      << ")"
                      << " texclut=("
                      << "cbw=" << static_cast<uint32_t>(gs->m_texclut.cbw)
                      << " cou=" << static_cast<uint32_t>(gs->m_texclut.cou)
                      << " cov=" << gs->m_texclut.cov
                      << ")"
                      << " ofx=" << (ctx.xyoffset.ofx >> 4)
                      << " ofy=" << (ctx.xyoffset.ofy >> 4)
                      << " scissor=(" << ctx.scissor.x0
                      << "," << ctx.scissor.y0
                      << ")-(" << ctx.scissor.x1
                      << "," << ctx.scissor.y1 << ")"
                      << " test=0x" << std::hex << ctx.test
                      << " alpha=0x" << ctx.alpha
                      << std::dec
                      << " v0=(" << gs->m_vtxQueue[0].x << "," << gs->m_vtxQueue[0].y << ")"
                      << " uv0=(" << (gs->m_vtxQueue[0].u >> 4) << "," << (gs->m_vtxQueue[0].v >> 4) << ")"
                      << " stq0=(" << gs->m_vtxQueue[0].s << "," << gs->m_vtxQueue[0].t << "," << gs->m_vtxQueue[0].q << ")"
                      << " v1=(" << gs->m_vtxQueue[1].x << "," << gs->m_vtxQueue[1].y << ")"
                      << " uv1=(" << (gs->m_vtxQueue[1].u >> 4) << "," << (gs->m_vtxQueue[1].v >> 4) << ")"
                      << " stq1=(" << gs->m_vtxQueue[1].s << "," << gs->m_vtxQueue[1].t << "," << gs->m_vtxQueue[1].q << ")"
                      << " v2=(" << gs->m_vtxQueue[2].x << "," << gs->m_vtxQueue[2].y << ")"
                      << " uv2=(" << (gs->m_vtxQueue[2].u >> 4) << "," << (gs->m_vtxQueue[2].v >> 4) << ")"
                      << " stq2=(" << gs->m_vtxQueue[2].s << "," << gs->m_vtxQueue[2].t << "," << gs->m_vtxQueue[2].q << ")"
                      << " rgba0=(" << static_cast<uint32_t>(gs->m_vtxQueue[0].r) << ","
                      << static_cast<uint32_t>(gs->m_vtxQueue[0].g) << ","
                      << static_cast<uint32_t>(gs->m_vtxQueue[0].b) << ","
                      << static_cast<uint32_t>(gs->m_vtxQueue[0].a) << ")"
                      << " rgba1=(" << static_cast<uint32_t>(gs->m_vtxQueue[1].r) << ","
                      << static_cast<uint32_t>(gs->m_vtxQueue[1].g) << ","
                      << static_cast<uint32_t>(gs->m_vtxQueue[1].b) << ","
                      << static_cast<uint32_t>(gs->m_vtxQueue[1].a) << ")"
                      << " rgba2=(" << static_cast<uint32_t>(gs->m_vtxQueue[2].r) << ","
                      << static_cast<uint32_t>(gs->m_vtxQueue[2].g) << ","
                      << static_cast<uint32_t>(gs->m_vtxQueue[2].b) << ","
                      << static_cast<uint32_t>(gs->m_vtxQueue[2].a) << ")"
                      << std::endl;
        }
    });

    PS2_IF_AGRESSIVE_LOGS({
        if ((gs->m_prim.ctxt != 0u || ctx.frame.fbp == 150u) &&
            s_debugContext1PrimitiveCount.fetch_add(1u, std::memory_order_relaxed) < 32u)
        {
            std::cout << "[gs:copy-prim]"
                      << " type=" << static_cast<uint32_t>(gs->m_prim.type)
                      << " tme=" << static_cast<uint32_t>(gs->m_prim.tme)
                      << " abe=" << static_cast<uint32_t>(gs->m_prim.abe)
                      << " fst=" << static_cast<uint32_t>(gs->m_prim.fst)
                      << " ctxt=" << static_cast<uint32_t>(gs->m_prim.ctxt)
                      << " fbp=" << ctx.frame.fbp
                      << " fbw=" << ctx.frame.fbw
                      << " psm=0x" << std::hex << static_cast<uint32_t>(ctx.frame.psm) << std::dec
                      << " tex0=("
                      << "tbp0=" << ctx.tex0.tbp0
                      << " tbw=" << static_cast<uint32_t>(ctx.tex0.tbw)
                      << " psm=0x" << std::hex << static_cast<uint32_t>(ctx.tex0.psm) << std::dec
                      << " tcc=" << static_cast<uint32_t>(ctx.tex0.tcc)
                      << " tfx=" << static_cast<uint32_t>(ctx.tex0.tfx)
                      << " cbp=" << ctx.tex0.cbp
                      << " cpsm=0x" << std::hex << static_cast<uint32_t>(ctx.tex0.cpsm) << std::dec
                      << " csm=" << static_cast<uint32_t>(ctx.tex0.csm)
                      << " csa=" << static_cast<uint32_t>(ctx.tex0.csa)
                      << ")"
                      << " texclut=("
                      << "cbw=" << static_cast<uint32_t>(gs->m_texclut.cbw)
                      << " cou=" << static_cast<uint32_t>(gs->m_texclut.cou)
                      << " cov=" << gs->m_texclut.cov
                      << ")"
                      << " ofx=" << (ctx.xyoffset.ofx >> 4)
                      << " ofy=" << (ctx.xyoffset.ofy >> 4)
                      << " scissor=(" << ctx.scissor.x0
                      << "," << ctx.scissor.y0
                      << ")-(" << ctx.scissor.x1
                      << "," << ctx.scissor.y1 << ")"
                      << " test=0x" << std::hex << ctx.test
                      << " alpha=0x" << ctx.alpha
                      << std::dec << std::endl;
        }
    });

    if (gs->m_hasPreferredDisplaySource && ctx.frame.fbp == gs->m_preferredDisplayDestFbp)
    {
        gs->m_hasPreferredDisplaySource = false;
    }

    switch (gs->m_prim.type)
    {
    case GS_PRIM_SPRITE:
        drawSprite(gs);
        break;
    case GS_PRIM_TRIANGLE:
    case GS_PRIM_TRISTRIP:
    case GS_PRIM_TRIFAN:
        if(triangleBatchEnabled()&&t_triangleBatch.owner==gs&&t_triangleBatch.depth==1) {
            auto& b=t_triangleBatch;
            if(b.count==b.triangles.size())flushTriangleBatch(gs);
            if(!b.count) b.render=[this,gs] {
                auto& batch=t_triangleBatch;
                const unsigned count=batch.count;
                const auto& context=gs->activeContext();
                int x0=INT_MAX,y0=INT_MAX,x1=INT_MIN,y1=INT_MIN;
                uint64_t work=0;
                bool geometry=true;
                std::array<std::pair<int,int>,64> rowBounds{};
                const int ofx=context.xyoffset.ofx>>4,ofy=context.xyoffset.ofy>>4;
                for(unsigned i=0;i<count;++i) {
                    const auto& vertices=batch.triangles[i];
                    for(const auto& v:vertices)
                        if(!std::isfinite(v.x)||!std::isfinite(v.y)||
                           std::fabs(v.x)>1048576.f||std::fabs(v.y)>1048576.f)geometry=false;
                    if(!geometry)break;
                    int ax=clampInt(int(std::floor(std::min({vertices[0].x,vertices[1].x,vertices[2].x})-float(ofx))),context.scissor.x0,context.scissor.x1);
                    int bx=clampInt(int(std::ceil(std::max({vertices[0].x,vertices[1].x,vertices[2].x})-float(ofx))),context.scissor.x0,context.scissor.x1);
                    int ay=clampInt(int(std::floor(std::min({vertices[0].y,vertices[1].y,vertices[2].y})-float(ofy))),context.scissor.y0,context.scissor.y1);
                    int by=clampInt(int(std::ceil(std::max({vertices[0].y,vertices[1].y,vertices[2].y})-float(ofy))),context.scissor.y0,context.scissor.y1);
                    rowBounds[i]={ay,by};
                    x0=std::min(x0,ax);x1=std::max(x1,bx);y0=std::min(y0,ay);y1=std::max(y1,by);
                    work+=uint64_t(bx-ax+1)*uint64_t(by-ay+1);
                }
                // One wake/join for enough real bbox work, never a sparse union alone.
                bool parallel=geometry&&count>=8&&work>=4096&&y1-y0>=16;
                if(parallel)for(unsigned i=0;i<count;++i)
                    if(!triangleBatchSafe(context,gs->m_prim,batch.triangles[i].data(),gs->m_texclut,
                                          gs->m_vramSize,x0,y0,x1,y1)) {parallel=false;break;}
                if(parallel) {
                    ++s_batchParallel;s_batchParallelTriangles.fetch_add(count,std::memory_order_relaxed);
                    const auto bands=[&](int begin,int end) {
                        const TriangleBandTlsScope tls(true,nullptr);
                        // All triangles are visited in their original order in every
                        // unique physical row domain. State remains worker-owned.
                        for(unsigned i=0;i<count&&!ps2GsWorkerStopRequested();++i) {
                            if(rowBounds[i].second<begin||rowBounds[i].first>end)continue;
                            const PixelDepthScope primitiveDepth;
                            const BatchTriangleScope scope(batch.triangles[i].data(),true,begin,end);
                            drawTriangle(gs);
                        }
                    };
                    RowPool::get().run(y0,y1,bands);
                } else {
                    s_batchSerialTriangles.fetch_add(count,std::memory_order_relaxed);
                    for(unsigned i=0;i<count&&!ps2GsWorkerStopRequested();++i) {
                        const PixelDepthScope primitiveDepth;
                        const BatchTriangleScope scope(batch.triangles[i].data(),false,0,0);
                        drawTriangle(gs);
                    }
                }
            };
            // Copy before strip/fan/ADC assembly consumes or replaces any vertex.
            std::copy_n(gs->m_vtxQueue,3,b.triangles[b.count++].begin());
        } else drawTriangle(gs);

        break;
    case GS_PRIM_LINE:
    case GS_PRIM_LINESTRIP:
        drawLine(gs);
        break;
    case GS_PRIM_POINT:
    {
        const GSVertex &v = gs->m_vtxQueue[0];
        const auto &ctx = gs->activeContext();
        int px = static_cast<int>(v.x) - (ctx.xyoffset.ofx >> 4);
        int py = static_cast<int>(v.y) - (ctx.xyoffset.ofy >> 4);
        t_pixelDepth = v.z;
        writePixel(gs, px, py, v.r, v.g, v.b, v.a);
        break;
    }
    default:
        break;
    }
}

// Pixel outcome counters for the [hot] heartbeat (diagnostic).
std::atomic<uint32_t> g_pxCalls{0}, g_pxScissor{0}, g_pxAlpha{0};
void GSRasterizer::writePixel(GS *gs, int x, int y, uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    g_pxCalls.fetch_add(1, std::memory_order_relaxed);
    const auto &ctx = gs->activeContext();
    if (x < ctx.scissor.x0 || x > ctx.scissor.x1 ||
        y < ctx.scissor.y0 || y > ctx.scissor.y1)
    {
        g_pxScissor.fetch_add(1, std::memory_order_relaxed);
        if (t_triangleProbe) ++t_triangleProbe->boundsRejected;
        return;
    }

    const AlphaTestResult alphaTest = classifyAlphaTest(ctx.test, a);
    const uint32_t widthBlocks = (ctx.frame.fbw != 0u) ? ctx.frame.fbw : 1u;
    const uint32_t bytesPerPixel =
        (ctx.frame.psm == GS_PSM_CT16 || ctx.frame.psm == GS_PSM_CT16S) ? 2u : 4u;

    uint32_t off = 0u;
    if (ctx.frame.psm == GS_PSM_CT32 || ctx.frame.psm == GS_PSM_CT24)
    {
        off = GSPSMCT32::addrPSMCT32(GSInternal::framePageBaseToBlock(ctx.frame.fbp),
                                     widthBlocks,
                                     static_cast<uint32_t>(x),
                                     static_cast<uint32_t>(y));
    }
    else
    {
        off = addrPSMCT16Family(GSInternal::framePageBaseToBlock(ctx.frame.fbp),
                                widthBlocks,
                                ctx.frame.psm,
                                static_cast<uint32_t>(x),
                                static_cast<uint32_t>(y));
    }

    if (off + bytesPerPixel > gs->m_vramSize)
    {
        if (t_triangleProbe) ++t_triangleProbe->boundsRejected;
        return;
    }

    // Tests, blending and framebuffer masks use the original destination value,
    // including when a depth write happens to address the same VRAM bytes.
    uint32_t destinationFramebuffer = 0;
    if ((ctx.test & (1ull << 14)) != 0 || gs->m_prim.abe ||
        ctx.frame.fbmsk != 0 || alphaTest.preserveDestinationAlpha)
        std::memcpy(&destinationFramebuffer, gs->m_vram + off, bytesPerPixel);

    // DATE rejects both framebuffer and depth writes, including AFAIL ZB_ONLY.
    // Hardware ignores the complete draw when DATE is enabled for CT24.
    if ((ctx.test & (1ull << 14)) != 0)
    {
        if (ctx.frame.psm == GS_PSM_CT24)
        {
            if (t_triangleProbe) ++t_triangleProbe->dateRejected;
            return;
        }
        const unsigned alphaBit = bytesPerPixel == 2u ? 15u : 31u;
        if (((destinationFramebuffer >> alphaBit) & 1u) != ((ctx.test >> 15) & 1u))
        {
            if (t_triangleProbe) ++t_triangleProbe->dateRejected;
            return;
        }
    }

    if ((ctx.test & (1ull << 16)) != 0)
    {
        const uint8_t ztst = static_cast<uint8_t>((ctx.test >> 17) & 3u);
        if (ztst == 0u) // NEVER rejects every output, even with ZMSK set.
        {
            if (t_triangleProbe) ++t_triangleProbe->zRejected;
            return;
        }
        const uint8_t format = static_cast<uint8_t>((ctx.zbuf >> 24) & 15u);
        if (format != 0u && format != 1u && format != 2u && format != 10u)
        {
            if (t_triangleProbe) ++t_triangleProbe->invalidDepth;
            return;
        }
        const uint32_t zBytes = (format == 2u || format == 10u) ? 2u : 4u;
        const uint32_t zMask = format == 1u ? 0xFFFFFFu : zBytes == 2u ? 0xFFFFu : 0xFFFFFFFFu;
        const uint32_t zBlock = static_cast<uint32_t>(ctx.zbuf & 0x1FFu) << 5;
        const uint32_t zOff = depthAddress(zBlock, widthBlocks, format, static_cast<uint32_t>(x),
                                         static_cast<uint32_t>(y)) % gs->m_vramSize;
        if (zOff + zBytes > gs->m_vramSize)
        {
            if (t_triangleProbe) ++t_triangleProbe->boundsRejected;
            return;
        }
        // Sprites bypass interpolated-depth clamping and use vertex 1's raw Z.
        // Other primitives clamp to the destination format before comparison.
        const uint32_t sourceZ = gs->m_prim.type == GS_PRIM_SPRITE
            ? t_pixelDepth : std::min(t_pixelDepth, zMask);
        if (ztst > 1u)
        {
            uint32_t destinationZ = 0;
            std::memcpy(&destinationZ, gs->m_vram + zOff, zBytes);
            destinationZ &= zMask;
            if (ztst == 2u ? sourceZ < destinationZ : sourceZ <= destinationZ)
            {
                if (t_triangleProbe) ++t_triangleProbe->zRejected;
                return;
            }
        }
        if ((ctx.zbuf & (1ull << 32)) == 0 && alphaTest.writeDepth)
        {
            // Z24 writes only its low three bytes, preserving the high plane.
            std::memcpy(gs->m_vram + zOff, &sourceZ, format == 1u ? 3u : zBytes);
            if (t_triangleProbe) ++t_triangleProbe->depthWrites;
        }
    }

    if (!alphaTest.writeFramebuffer)
    {
        g_pxAlpha.fetch_add(1, std::memory_order_relaxed);
        if (t_triangleProbe) ++t_triangleProbe->alphaNoFramebuffer;
        return;
    }

    // A fully masked framebuffer has no write transaction. In particular, it
    // must not overwrite an overlapping depth write with the old color word.
    const uint32_t framebufferBits = bytesPerPixel == 2u ? 0xFFFFu :
        ctx.frame.psm == GS_PSM_CT24 ? 0xFFFFFFu : 0xFFFFFFFFu;
    if ((ctx.frame.fbmsk & framebufferBits) == framebufferBits)
    {
        if (t_triangleProbe) ++t_triangleProbe->framebufferMasked;
        return;
    }

    PS2_IF_AGRESSIVE_LOGS({
        const uint32_t pixelIndex = s_debugPixelCount.fetch_add(1, std::memory_order_relaxed);
        if (pixelIndex < 32u)
        {
            std::cout << "[gs:pixel] idx=" << pixelIndex
                      << " xy=(" << x << "," << y << ")"
                      << " rgba=(" << static_cast<uint32_t>(r) << ","
                      << static_cast<uint32_t>(g) << ","
                      << static_cast<uint32_t>(b) << ","
                      << static_cast<uint32_t>(a) << ")"
                      << " fbp=" << ctx.frame.fbp
                      << " fbw=" << ctx.frame.fbw
                      << " psm=0x" << std::hex << static_cast<uint32_t>(ctx.frame.psm) << std::dec
                      << " off=0x" << std::hex << off << std::dec
                      << std::endl;
        }
    });

    PS2_IF_AGRESSIVE_LOGS({
        if (ctx.frame.fbp == 150u &&
            s_debugFbp150PixelCount.fetch_add(1u, std::memory_order_relaxed) < 32u)
        {
            std::cout << "[gs:fbp150-pixel]"
                      << " xy=(" << x << "," << y << ")"
                      << " rgba=(" << static_cast<uint32_t>(r) << ","
                      << static_cast<uint32_t>(g) << ","
                      << static_cast<uint32_t>(b) << ","
                      << static_cast<uint32_t>(a) << ")"
                      << " scissor=(" << ctx.scissor.x0
                      << "," << ctx.scissor.y0
                      << ")-(" << ctx.scissor.x1
                      << "," << ctx.scissor.y1 << ")"
                      << " off=0x" << std::hex << off << std::dec << std::endl;
        }
    });

    const uint8_t srcR = r;
    const uint8_t srcG = g;
    const uint8_t srcB = b;

    if (gs->m_prim.abe)
    {
        const uint32_t existing = bytesPerPixel == 2u
            ? decodePSMCT16(static_cast<uint16_t>(destinationFramebuffer))
            : destinationFramebuffer;
        uint8_t dr = existing & 0xFF;
        uint8_t dg = (existing >> 8) & 0xFF;
        uint8_t db = (existing >> 16) & 0xFF;
        uint8_t da = (existing >> 24) & 0xFF;

        // PABE disables alpha blending when the source alpha MSB is clear.
        if (!(gs->m_pabe && (a & 0x80u) == 0u))
        {
            uint64_t alphaReg = ctx.alpha;
            uint8_t asel = alphaReg & 3;
            uint8_t bsel = (alphaReg >> 2) & 3;
            uint8_t csel = (alphaReg >> 4) & 3;
            uint8_t dsel = (alphaReg >> 6) & 3;
            uint8_t fix = static_cast<uint8_t>((alphaReg >> 32) & 0xFF);

            auto pickRGB = [&](uint8_t sel, int cs, int cd) -> int
            {
                if (sel == 0)
                    return cs;
                if (sel == 1)
                    return cd;
                return 0;
            };
            int cAlpha = (csel == 0) ? a : (csel == 1) ? da
                                                       : fix;

            r = clampU8(((pickRGB(asel, r, dr) - pickRGB(bsel, r, dr)) * cAlpha >> 7) + pickRGB(dsel, r, dr));
            g = clampU8(((pickRGB(asel, g, dg) - pickRGB(bsel, g, dg)) * cAlpha >> 7) + pickRGB(dsel, g, dg));
            b = clampU8(((pickRGB(asel, b, db) - pickRGB(bsel, b, db)) * cAlpha >> 7) + pickRGB(dsel, b, db));
        }
        else
        {
            r = srcR;
            g = srcG;
            b = srcB;
        }
    }

    uint32_t mask = ctx.frame.fbmsk;
    if (!alphaTest.preserveDestinationAlpha &&
        (ctx.fba & 0x1ull) != 0ull &&
        ctx.frame.psm != GS_PSM_CT24)
    {
        a = static_cast<uint8_t>(a | 0x80u);
    }

    if (bytesPerPixel == 2u)
    {
        uint16_t pixel = encodePSMCT16(r, g, b, a);
        if (alphaTest.preserveDestinationAlpha)
            mask |= 0x8000u;
        if ((mask & 0xFFFFu) != 0u)
        {
            pixel = static_cast<uint16_t>((pixel & ~mask) | (destinationFramebuffer & mask));
        }
        std::memcpy(gs->m_vram + off, &pixel, 2);
        if (t_triangleProbe) ++t_triangleProbe->framebufferWrites;
        return;
    }

    uint32_t pixel = static_cast<uint32_t>(r) | (static_cast<uint32_t>(g) << 8) | (static_cast<uint32_t>(b) << 16) | (static_cast<uint32_t>(a) << 24);

    if (mask != 0)
    {
        pixel = (pixel & ~mask) | (destinationFramebuffer & mask);
    }

    if (alphaTest.preserveDestinationAlpha)
    {
        pixel = (pixel & 0x00FFFFFFu) | (destinationFramebuffer & 0xFF000000u);
    }

    std::memcpy(gs->m_vram + off, &pixel, 4);
    if (t_triangleProbe) ++t_triangleProbe->framebufferWrites;
}

uint32_t GSRasterizer::readTexelPSMCT32(GS *gs, uint32_t tbp0, uint32_t tbw, int texU, int texV)
{
    if (tbw == 0)
        tbw = 1;
    uint32_t off = GSPSMCT32::addrPSMCT32(tbp0, tbw, static_cast<uint32_t>(texU), static_cast<uint32_t>(texV));
    if (off + 4 > gs->m_vramSize)
        return 0xFFFF00FFu;
    uint32_t texel;
    std::memcpy(&texel, gs->m_vram + off, 4);
    return texel;
}

uint32_t GSRasterizer::readTexelPSMCT16(GS *gs, uint32_t tbp0, uint32_t tbw, int texU, int texV)
{
    if (tbw == 0)
        tbw = 1;
    const uint8_t psm = gs->activeContext().tex0.psm;
    uint32_t off = addrPSMCT16Family(tbp0, tbw, psm, static_cast<uint32_t>(texU), static_cast<uint32_t>(texV));
    if (off + 2 > gs->m_vramSize)
        return 0xFFFF00FFu;
    uint16_t texel;
    std::memcpy(&texel, gs->m_vram + off, 2);
    return decodePSMCT16(texel);
}

uint32_t GSRasterizer::readTexelPSMT4(GS *gs, uint32_t tbp0, uint32_t tbw, int texU, int texV)
{
    if (tbw == 0)
        tbw = 1;
    uint32_t nibbleAddr = GSPSMT4::addrPSMT4(tbp0, tbw, static_cast<uint32_t>(texU), static_cast<uint32_t>(texV));
    uint32_t byteOff = nibbleAddr >> 1;
    if (byteOff >= gs->m_vramSize)
        return 0;
    uint8_t packed = gs->m_vram[byteOff];
    uint32_t shift = (nibbleAddr & 1u) << 2;
    uint32_t idx = (packed >> shift) & 0xFu;
    return idx;
}

uint32_t GSRasterizer::lookupCLUT(GS *gs,
                                  uint8_t index,
                                  uint32_t cbp,
                                  uint8_t cpsm,
                                  uint8_t csm,
                                  uint8_t csa,
                                  uint8_t sourcePsm)
{
    TrianglePaletteCache *const trianglePalette = t_trianglePalette;
    if (trianglePalette && trianglePalette->states[index] == 2u)
        return trianglePalette->colors[index];
    const uint32_t clutIndex = resolveClutIndex(index, csm, csa, sourcePsm);
    const uint32_t clutWidth = (gs->m_texclut.cbw != 0u) ? static_cast<uint32_t>(gs->m_texclut.cbw) : 1u;
    const uint32_t clutX = static_cast<uint32_t>(gs->m_texclut.cou) + (clutIndex & 0x0Fu);
    const uint32_t clutY = static_cast<uint32_t>(gs->m_texclut.cov) + (clutIndex >> 4);

    if (cpsm == GS_PSM_CT32 || cpsm == GS_PSM_CT24)
    {
        const uint32_t off = GSPSMCT32::addrPSMCT32(cbp, clutWidth, clutX, clutY);
        if (off + 4 > gs->m_vramSize)
            return 0xFFFF00FFu;
        uint32_t color;
        std::memcpy(&color, gs->m_vram + off, 4);
        color = applyTexa(gs->m_texa, cpsm, color);
        if (trianglePalette && trianglePalette->states[index] == 0u)
        {
            const bool safe = trianglePalette->apart(off, 4u);
            trianglePalette->states[index] = safe ? 2u : 1u;
            if (safe) trianglePalette->colors[index] = color;
        }
        return color;
    }

    if (cpsm == GS_PSM_CT16 || cpsm == GS_PSM_CT16S)
    {
        uint32_t off = addrPSMCT16Family(cbp, clutWidth, cpsm, clutX, clutY);
        if (off + 2 > gs->m_vramSize)
            return 0xFFFF00FFu;
        uint16_t c16;
        std::memcpy(&c16, gs->m_vram + off, 2);
        const uint32_t color = applyTexa(gs->m_texa, cpsm, decodePSMCT16(c16));
        if (trianglePalette && trianglePalette->states[index] == 0u)
        {
            const bool safe = trianglePalette->apart(off, 2u);
            trianglePalette->states[index] = safe ? 2u : 1u;
            if (safe) trianglePalette->colors[index] = color;
        }
        return color;
    }

    return 0xFFFF00FFu;
}

uint32_t GSRasterizer::sampleTexture(GS *gs, float s, float t, float q, uint16_t u, uint16_t v)
{
    const auto &ctx = gs->activeContext();
    const auto &tex = ctx.tex0;
    // This primitive/band owns the palette view until sampling returns. Only
    // entries already proven disjoint from all outputs may bypass lookupCLUT.
    TrianglePaletteCache *const trianglePalette = t_trianglePalette;

    int texW = 1 << tex.tw;
    int texH = 1 << tex.th;

    float texUf, texVf;
    if (gs->m_prim.fst)
    {
        texUf = static_cast<float>(u) / 16.0f;
        texVf = static_cast<float>(v) / 16.0f;
    }
    else
    {
        const float invQ = 1.0f / fabsQ(q);
        texUf = s * invQ * static_cast<float>(texW);
        texVf = t * invQ * static_cast<float>(texH);
    }

    auto samplePoint = [&, trianglePalette](int sampleU, int sampleV) -> uint32_t
    {
        sampleU = resolveTextureCoordinate(sampleU, texW, ctx.clamp, false);
        sampleV = resolveTextureCoordinate(sampleV, texH, ctx.clamp, true);

        if (t_decodedTexels)
        {
            const auto &cache = *t_decodedTexels;
            const int x = sampleU - cache.x, y = sampleV - cache.y;
            if (x >= 0 && y >= 0 && x < cache.width && y < cache.height)
                return cache.pixels[static_cast<size_t>(y) * cache.width + x];
        }

        if (tex.psm == GS_PSM_CT32 || tex.psm == GS_PSM_CT24)
            return applyTexa(gs->m_texa, tex.psm, readTexelPSMCT32(gs, tex.tbp0, tex.tbw, sampleU, sampleV));

        if (tex.psm == GS_PSM_CT16 || tex.psm == GS_PSM_CT16S)
            return applyTexa(gs->m_texa, tex.psm, readTexelPSMCT16(gs, tex.tbp0, tex.tbw, sampleU, sampleV));

        if (tex.psm == GS_PSM_T4)
        {
            uint32_t idx = readTexelPSMT4(gs, tex.tbp0, tex.tbw, sampleU, sampleV);
            if (t_clutCache.valid)
                return t_clutCache.table[idx & 0xFFu];
            if (trianglePalette && trianglePalette->states[idx & 0xFFu] == 2u)
                return trianglePalette->colors[idx & 0xFFu];
            return lookupCLUT(gs, static_cast<uint8_t>(idx), tex.cbp, tex.cpsm, tex.csm, tex.csa, tex.psm);
        }

        if (tex.psm == GS_PSM_T8)
        {
            if (tex.tbw == 0)
                return 0xFFFF00FFu;
            uint32_t off = GSPSMT8::addrPSMT8(tex.tbp0, tex.tbw, static_cast<uint32_t>(sampleU), static_cast<uint32_t>(sampleV));
            if (off >= gs->m_vramSize)
                return 0xFFFF00FFu;
            uint8_t idx = gs->m_vram[off];
            if (t_clutCache.valid)
                return t_clutCache.table[idx];
            if (trianglePalette && trianglePalette->states[idx] == 2u)
                return trianglePalette->colors[idx];
            return lookupCLUT(gs, idx, tex.cbp, tex.cpsm, tex.csm, tex.csa, tex.psm);
        }

        return 0xFFFF00FFu;
    };

    if (!tex1UsesLinearFilter(ctx.tex1))
    {
        return samplePoint(static_cast<int>(std::floor(texUf)), static_cast<int>(std::floor(texVf)));
    }

    const float sampleU = texUf - 0.5f;
    const float sampleV = texVf - 0.5f;
    const int u0 = static_cast<int>(std::floor(sampleU));
    const int v0 = static_cast<int>(std::floor(sampleV));
    const int u1 = u0 + 1;
    const int v1 = v0 + 1;
    const float fx = sampleU - static_cast<float>(u0);
    const float fy = sampleV - static_cast<float>(v0);

    const uint32_t c00 = samplePoint(u0, v0);
    const uint32_t c10 = samplePoint(u1, v0);
    const uint32_t c01 = samplePoint(u0, v1);
    const uint32_t c11 = samplePoint(u1, v1);

    const uint8_t r = lerpChannel(static_cast<uint8_t>(c00 & 0xFFu),
                                  static_cast<uint8_t>(c10 & 0xFFu),
                                  static_cast<uint8_t>(c01 & 0xFFu),
                                  static_cast<uint8_t>(c11 & 0xFFu),
                                  fx, fy);
    const uint8_t g = lerpChannel(static_cast<uint8_t>((c00 >> 8) & 0xFFu),
                                  static_cast<uint8_t>((c10 >> 8) & 0xFFu),
                                  static_cast<uint8_t>((c01 >> 8) & 0xFFu),
                                  static_cast<uint8_t>((c11 >> 8) & 0xFFu),
                                  fx, fy);
    const uint8_t b = lerpChannel(static_cast<uint8_t>((c00 >> 16) & 0xFFu),
                                  static_cast<uint8_t>((c10 >> 16) & 0xFFu),
                                  static_cast<uint8_t>((c01 >> 16) & 0xFFu),
                                  static_cast<uint8_t>((c11 >> 16) & 0xFFu),
                                  fx, fy);
    const uint8_t a = lerpChannel(static_cast<uint8_t>((c00 >> 24) & 0xFFu),
                                  static_cast<uint8_t>((c10 >> 24) & 0xFFu),
                                  static_cast<uint8_t>((c01 >> 24) & 0xFFu),
                                  static_cast<uint8_t>((c11 >> 24) & 0xFFu),
                                  fx, fy);

    return static_cast<uint32_t>(r) |
           (static_cast<uint32_t>(g) << 8) |
           (static_cast<uint32_t>(b) << 16) |
           (static_cast<uint32_t>(a) << 24);
}

namespace
{
    // writePixel() for a pixel already inside the scissor, PRIM.ABE = 0 and a PSMCT32/24
    // frame buffer (drawSprite fast paths). Same alpha test, FBA, FBMSK and AFAIL=RGB_ONLY
    // handling; returns false when the alpha test discards the pixel.
    inline bool writeNoBlend32(uint8_t *vram, uint32_t vramSize, const GSContext &ctx, uint32_t fbBlock, uint32_t widthBlocks,
                               int x, int y, uint8_t r, uint8_t g, uint8_t b, uint8_t a,
                               bool abe = false, bool pabe = false)
    {
        const AlphaTestResult alphaTest = classifyAlphaTest(ctx.test, a);
        if (!alphaTest.writeFramebuffer)
            return false;
        const uint32_t off = GSPSMCT32::addrPSMCT32(fbBlock, widthBlocks, static_cast<uint32_t>(x), static_cast<uint32_t>(y));
        if (off + 4u > vramSize)
            return true;
        if (abe && !(pabe && (a & 0x80u) == 0u))
        {
            // Same arithmetic as writePixel()'s PRIM.ABE block for a 32-bit frame.
            uint32_t existing;
            std::memcpy(&existing, vram + off, 4);
            const int dr = existing & 0xFF, dg = (existing >> 8) & 0xFF, db = (existing >> 16) & 0xFF,
                      da = (existing >> 24) & 0xFF;
            const uint64_t alphaReg = ctx.alpha;
            const uint8_t asel = alphaReg & 3, bsel = (alphaReg >> 2) & 3, csel = (alphaReg >> 4) & 3,
                          dsel = (alphaReg >> 6) & 3;
            const int fix = static_cast<int>((alphaReg >> 32) & 0xFF);
            auto pick = [](uint8_t sel, int cs, int cd) -> int { return sel == 0 ? cs : (sel == 1 ? cd : 0); };
            const int cAlpha = (csel == 0) ? a : (csel == 1) ? da : fix;
            r = clampU8(((pick(asel, r, dr) - pick(bsel, r, dr)) * cAlpha >> 7) + pick(dsel, r, dr));
            g = clampU8(((pick(asel, g, dg) - pick(bsel, g, dg)) * cAlpha >> 7) + pick(dsel, g, dg));
            b = clampU8(((pick(asel, b, db) - pick(bsel, b, db)) * cAlpha >> 7) + pick(dsel, b, db));
        }
        if (!alphaTest.preserveDestinationAlpha && (ctx.fba & 0x1ull) != 0ull && ctx.frame.psm != GS_PSM_CT24)
            a = static_cast<uint8_t>(a | 0x80u);
        uint32_t pixel = static_cast<uint32_t>(r) | (static_cast<uint32_t>(g) << 8) |
                         (static_cast<uint32_t>(b) << 16) | (static_cast<uint32_t>(a) << 24);
        const uint32_t mask = ctx.frame.fbmsk;
        if (mask != 0u || alphaTest.preserveDestinationAlpha)
        {
            uint32_t existing;
            std::memcpy(&existing, vram + off, 4);
            if (mask != 0u)
                pixel = (pixel & ~mask) | (existing & mask);
            if (alphaTest.preserveDestinationAlpha)
                pixel = (pixel & 0x00FFFFFFu) | (existing & 0xFF000000u);
        }
        std::memcpy(vram + off, &pixel, 4);
        return true;
    }

    // Opt-in bounded samples for classifying large hot sprites. Uses no pixel-
    // loop instrumentation and reports only a limited number after the chosen
    // GS-clock offset, so menu/font traffic cannot produce an unbounded log.
    struct SpriteProfile
    {
        using Clock = std::chrono::steady_clock;
        Clock::time_point started{};
        std::array<int, 14> state{};
        unsigned index = 0;
        bool active = false;

        explicit SpriteProfile(const std::array<int, 14> &key)
        {
            static const char *atEnv = std::getenv("REO_SPR_PROFILE_AT");
            static const bool enabled = atEnv != nullptr;
            if (!enabled)
                return;
            static const auto epoch = Clock::now();
            static const double at = std::max(0.0, std::strtod(atEnv, nullptr));
            static const unsigned limit = [] {
                const char *e = std::getenv("REO_SPR_PROFILE_COUNT");
                return static_cast<unsigned>(std::clamp(e ? std::atoi(e) : 256, 1, 1024));
            }();
            static unsigned samples = 0;
            if (samples >= limit || key[8] * key[9] < 4096)
                return;
            const auto now = Clock::now();
            if (std::chrono::duration<double>(now - epoch).count() < at)
                return;
            active = true;
            index = ++samples;
            state = key;
            started = now;
        }
        ~SpriteProfile()
        {
            if (!active)
                return;
            const auto us = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - started).count();
            std::fprintf(stderr, "[GS-SPR-PROFILE] n=%u us=%lld frame=%x tex=%x tme=%d fst=%d linear=%d abe=%d tfx=%d tcc=%d rect=%dx%d span=%dx%d uv_delta=%d,%d\n",
                         index, static_cast<long long>(us), state[0], state[1], state[2], state[3], state[4], state[5],
                         state[6], state[7], state[8], state[9], state[10], state[11], state[12], state[13]);
        }
    };
}

// [perf] heartbeat: sprite pixels: [0] untextured, [1] point, [2] bilinear, [3] point 1:1,
// [4] bilinear 1:1, [5] alpha-blended (any).
std::atomic<uint64_t> g_dbgSpritePx[6];

void GSRasterizer::drawSprite(GS *gs)
{
    const GSVertex &v0 = gs->m_vtxQueue[0];
    const GSVertex &v1 = gs->m_vtxQueue[1];
    const PixelDepthScope spriteDepth(v1.z);
    const auto &ctx = gs->activeContext();

    int ofx = ctx.xyoffset.ofx >> 4;
    int ofy = ctx.xyoffset.ofy >> 4;

    int x0 = static_cast<int>(v0.x) - ofx;
    int y0 = static_cast<int>(v0.y) - ofy;
    int x1 = static_cast<int>(v1.x) - ofx;
    int y1 = static_cast<int>(v1.y) - ofy;

    if (x0 > x1)
        std::swap(x0, x1);
    if (y0 > y1)
        std::swap(y0, y1);

    const int unclippedX0 = x0;
    const int unclippedY0 = y0;
    const int spanX = std::max(1, x1 - x0);
    const int spanY = std::max(1, y1 - y0);
    const int unclippedX1 = unclippedX0 + spanX - 1;
    const int unclippedY1 = unclippedY0 + spanY - 1;

    // If the sprite rectangle is fully outside scissor, nothing should render.
    if (unclippedX1 < ctx.scissor.x0 || unclippedX0 > ctx.scissor.x1 ||
        unclippedY1 < ctx.scissor.y0 || unclippedY0 > ctx.scissor.y1)
    {
        // maybe a log here idk ?
        return;
    }

    const int drawX0 = clampInt(unclippedX0, ctx.scissor.x0, ctx.scissor.x1);
    const int drawY0 = clampInt(unclippedY0, ctx.scissor.y0, ctx.scissor.y1);
    const int drawX1 = clampInt(unclippedX1, ctx.scissor.x0, ctx.scissor.x1);
    const int drawY1 = clampInt(unclippedY1, ctx.scissor.y0, ctx.scissor.y1);

    const uint64_t alphaReg = ctx.alpha;
    const uint8_t alphaMode = static_cast<uint8_t>(alphaReg & 0xFFu);
    const uint8_t alphaFix = static_cast<uint8_t>((alphaReg >> 32) & 0xFFu);
    const bool looksLikeDisplayCopy =
        gs->m_prim.tme &&
        gs->m_prim.abe &&
        gs->m_prim.fst &&
        gs->m_prim.ctxt &&
        ctx.frame.fbp != ctx.tex0.tbp0 &&
        alphaMode == 0x64u &&
        (alphaFix == 0x60u || alphaFix == 0x80u) &&
        unclippedX0 <= 0 &&
        unclippedY0 <= 0 &&
        unclippedX1 >= 639 &&
        unclippedY1 >= 447;
    if (looksLikeDisplayCopy)
    {
        gs->m_preferredDisplaySourceFrame = {ctx.tex0.tbp0, ctx.tex0.tbw, ctx.tex0.psm, 0u};
        gs->m_preferredDisplayDestFbp = ctx.frame.fbp;
        gs->m_hasPreferredDisplaySource = true;
    }

    {
        // [perf] heartbeat: sprite pixels by kind.
        const uint64_t px = static_cast<uint64_t>(drawX1 - drawX0 + 1) * static_cast<uint64_t>(drawY1 - drawY0 + 1);
        if (!gs->m_prim.tme)
            g_dbgSpritePx[0].fetch_add(px, std::memory_order_relaxed);
        else
        {
            const bool linear = tex1UsesLinearFilter(ctx.tex1);
            const bool oneToOne = gs->m_prim.fst &&
                                  std::abs(static_cast<int>(v1.u >> 4) - static_cast<int>(v0.u >> 4)) == spanX &&
                                  std::abs(static_cast<int>(v1.v >> 4) - static_cast<int>(v0.v >> 4)) == spanY;
            g_dbgSpritePx[1 + (linear ? 1 : 0) + (oneToOne ? 2 : 0)].fetch_add(px, std::memory_order_relaxed);
        }
        if (gs->m_prim.abe)
            g_dbgSpritePx[5].fetch_add(px, std::memory_order_relaxed);
    }

    uint8_t r = v1.r, g = v1.g, b = v1.b, a = v1.a;

    // Fast paths (same results as the generic loops below): 32/24-bit frame, with or without
    // alpha blending (writeNoBlend32 applies writePixel's ABE arithmetic when asked).
    static const bool s_noFast = std::getenv("REO_GS_NO_FASTPATH") != nullptr;
    const bool pixelDepthOrDate = needsPixelDepthOrDate(ctx);
    const bool fastFrame = !s_noFast && !pixelDepthOrDate &&
                          (ctx.frame.psm == GS_PSM_CT32 || ctx.frame.psm == GS_PSM_CT24);
    const bool fastAbe = gs->m_prim.abe != 0;
    const bool fastPabe = gs->m_pabe;
    const uint32_t fbBlock = GSInternal::framePageBaseToBlock(ctx.frame.fbp);
    const uint32_t fbWidthBlocks = (ctx.frame.fbw != 0u) ? ctx.frame.fbw : 1u;
    const uint32_t spritePixels = static_cast<uint32_t>((drawX1 - drawX0 + 1) * (drawY1 - drawY0 + 1));
    const SpriteProfile profile({ctx.frame.psm, ctx.tex0.psm, gs->m_prim.tme, gs->m_prim.fst,
                                tex1UsesLinearFilter(ctx.tex1), gs->m_prim.abe, ctx.tex0.tfx, ctx.tex0.tcc,
                                drawX1 - drawX0 + 1, drawY1 - drawY0 + 1, spanX, spanY,
                                static_cast<int>(v1.u >> 4) - static_cast<int>(v0.u >> 4),
                                static_cast<int>(v1.v >> 4) - static_cast<int>(v0.v >> 4)});

    if (fastFrame && !gs->m_prim.tme)
    {
        std::atomic<uint32_t> discarded{0u};
        uint8_t *vram = gs->m_vram;
        const uint32_t vramSize = gs->m_vramSize;
        auto band = [&](int yb, int ye) {
            uint32_t local = 0;
            for (int y = yb; y <= ye; ++y)
            {
                if (ps2GsWorkerStopRequested()) return;
                for (int x = drawX0; x <= drawX1; ++x)
                    local += writeNoBlend32(vram, vramSize, ctx, fbBlock, fbWidthBlocks, x, y, r, g, b, a, fastAbe, fastPabe) ? 0u : 1u;
            }
            discarded.fetch_add(local, std::memory_order_relaxed);
        };
        if (spritePixels >= 32768u)
            RowPool::get().run(drawY0, drawY1, band);
        else
            band(drawY0, drawY1);
        g_pxCalls.fetch_add(spritePixels, std::memory_order_relaxed);
        g_pxAlpha.fetch_add(discarded.load(), std::memory_order_relaxed);
        return;
    }

    if (fastFrame && gs->m_prim.tme && gs->m_prim.fst &&
        (ctx.tex0.psm == GS_PSM_CT32 || ctx.tex0.psm == GS_PSM_CT24))
    {
        // FST 1:1 texel mapping: the generic loop samples u0 + k (or u0 - k - 1 when the
        // sprite maps U/V in reverse), with CLAMP applied to each tap.
        // Bilinear filtering is included: at 1:1 every sample lands on a texel centre, so the
        // generic path's weights are exactly 0 and lerpChannel() returns that texel.
        const int u0 = static_cast<int>(v0.u >> 4), u1 = static_cast<int>(v1.u >> 4);
        const int vv0 = static_cast<int>(v0.v >> 4), vv1 = static_cast<int>(v1.v >> 4);
        if (std::abs(u1 - u0) == spanX && std::abs(vv1 - vv0) == spanY)
        {
            const auto &tex = ctx.tex0;
            const int texW = 1 << tex.tw, texH = 1 << tex.th;
            const uint32_t tbw = tex.tbw ? tex.tbw : 1u;
            std::atomic<uint32_t> discardedAll{0u};
            uint8_t *vram = gs->m_vram;
            const uint32_t vramSize = gs->m_vramSize;
            auto band = [&](int yb, int ye) {
            uint32_t discarded = 0;
            for (int y = yb; y <= ye; ++y)
            {
                if (ps2GsWorkerStopRequested()) return;
                const int ky = y - unclippedY0;
                const int tv = resolveTextureCoordinate(vv1 >= vv0 ? vv0 + ky : vv0 - ky - 1, texH, ctx.clamp, true);
                for (int x = drawX0; x <= drawX1; ++x)
                {
                    const int kx = x - unclippedX0;
                    const int tu = resolveTextureCoordinate(u1 >= u0 ? u0 + kx : u0 - kx - 1, texW, ctx.clamp, false);
                    const uint32_t off = GSPSMCT32::addrPSMCT32(tex.tbp0, tbw, static_cast<uint32_t>(tu), static_cast<uint32_t>(tv));
                    uint32_t texel = 0xFFFF00FFu; // readTexelPSMCT32's out-of-range value
                    if (off + 4u <= vramSize)
                        std::memcpy(&texel, vram + off, 4);
                    texel = applyTexa(gs->m_texa, tex.psm, texel);
                    const TextureCombineResult color = combineTexture(tex, r, g, b, a,
                                                                      static_cast<uint8_t>(texel & 0xFF),
                                                                      static_cast<uint8_t>((texel >> 8) & 0xFF),
                                                                      static_cast<uint8_t>((texel >> 16) & 0xFF),
                                                                      static_cast<uint8_t>((texel >> 24) & 0xFF));
                    discarded += writeNoBlend32(vram, vramSize, ctx, fbBlock, fbWidthBlocks, x, y, color.r, color.g, color.b, color.a, fastAbe, fastPabe) ? 0u : 1u;
                }
            }
            discardedAll.fetch_add(discarded, std::memory_order_relaxed);
            };
            // Parallel only when the texture cannot alias the frame (conservative page ranges):
            // a self-overlapping copy must keep the sequential read/write order.
            const uint64_t fbStart = static_cast<uint64_t>(ctx.frame.fbp) * 8192u;
            const uint64_t fbEnd = fbStart + static_cast<uint64_t>(fbWidthBlocks) * 8192u * (static_cast<uint64_t>(drawY1) / 32u + 1u);
            const uint64_t txStart = static_cast<uint64_t>(tex.tbp0) * 256u;
            const uint64_t txEnd = txStart + static_cast<uint64_t>(tbw) * 8192u * (static_cast<uint64_t>(texH) / 32u + 1u);
            if (spritePixels >= 32768u && textureCoordinatesStayInDeclaredSize(ctx.clamp) &&
                (txEnd <= fbStart || txStart >= fbEnd))
                RowPool::get().run(drawY0, drawY1, band);
            else
                band(drawY0, drawY1);
            g_pxCalls.fetch_add(spritePixels, std::memory_order_relaxed);
            g_pxAlpha.fetch_add(discardedAll.load(), std::memory_order_relaxed);
            return;
        }
    }

    ClutCacheScope clutScope;
    bool spriteClutApart = false;
    if (gs->m_prim.tme && (ctx.tex0.psm == GS_PSM_T8 || ctx.tex0.psm == GS_PSM_T4) && !s_noFast && !pixelDepthOrDate)
    {
        // Frame bytes this sprite can touch (whole page rows of the frame, conservative)
        // vs. the palette's bytes (generous 16 KB from CBP).
        const uint64_t fbStart = static_cast<uint64_t>(ctx.frame.fbp) * 8192u;
        const uint64_t fbEnd = fbStart + static_cast<uint64_t>(fbWidthBlocks) * 8192u *
                                             (static_cast<uint64_t>(drawY1) / 32u + 1u);
        const uint64_t clutStart = static_cast<uint64_t>(ctx.tex0.cbp) * 256u;
        const uint64_t clutEnd = clutStart + 16384u;
        if ((clutEnd <= fbStart || clutStart >= fbEnd) &&
            static_cast<uint64_t>(drawX1) < static_cast<uint64_t>(fbWidthBlocks) * 64u)
        {
            const uint32_t entries = (ctx.tex0.psm == GS_PSM_T8) ? 256u : 16u;
            const auto &tex = ctx.tex0;
            const uint32_t clutWidth = gs->m_texclut.cbw ? gs->m_texclut.cbw : 1u;
            spriteClutApart = true;
            // CBP alone is insufficient: TEXCLUT stride/origin can move palette
            // entries into the destination. Prove actual reads before caching
            // the palette or allowing row workers to reorder live palette reads.
            for (uint32_t i = 0; i < entries && spriteClutApart; ++i)
            {
                const uint32_t ci = resolveClutIndex(static_cast<uint8_t>(i), tex.csm, tex.csa, tex.psm);
                const uint32_t cx = gs->m_texclut.cou + (ci & 0x0Fu), cy = gs->m_texclut.cov + (ci >> 4);
                const bool clut16 = tex.cpsm == GS_PSM_CT16 || tex.cpsm == GS_PSM_CT16S;
                if (!clut16 && tex.cpsm != GS_PSM_CT32 && tex.cpsm != GS_PSM_CT24)
                {
                    spriteClutApart = false;
                    break;
                }
                const uint64_t off = clut16 ? addrPSMCT16Family(tex.cbp, clutWidth, tex.cpsm, cx, cy)
                                            : GSPSMCT32::addrPSMCT32(tex.cbp, clutWidth, cx, cy);
                spriteClutApart = off + (clut16 ? 2u : 4u) <= fbStart || off >= fbEnd;
            }
            if (spriteClutApart)
            {
                for (uint32_t i = 0; i < entries; ++i)
                    t_clutCache.table[i] = lookupCLUT(gs, static_cast<uint8_t>(i), tex.cbp, tex.cpsm,
                                                      tex.csm, tex.csa, tex.psm);
                t_clutCache.valid = true;
            }
        }
    }

    if (gs->m_prim.tme)
    {
        const auto &tex = ctx.tex0;
        int texW = 1 << tex.tw;
        int texH = 1 << tex.th;
        if (texW == 0)
            texW = 1;
        if (texH == 0)
            texH = 1;

        float u0f, v0f, u1f, v1f;
        if (gs->m_prim.fst)
        {
            u0f = static_cast<float>(v0.u >> 4);
            v0f = static_cast<float>(v0.v >> 4);
            u1f = static_cast<float>(v1.u >> 4);
            v1f = static_cast<float>(v1.v >> 4);
        }
        else
        {
            const float q0 = fabsQ(v0.q);
            const float q1 = fabsQ(v1.q);
            u0f = (v0.s / q0) * static_cast<float>(texW);
            v0f = (v0.t / q0) * static_cast<float>(texH);
            u1f = (v1.s / q1) * static_cast<float>(texW);
            v1f = (v1.t / q1) * static_cast<float>(texH);
        }

        float spriteW = static_cast<float>(spanX);
        float spriteH = static_cast<float>(spanY);
        if (spriteW < 1.0f)
            spriteW = 1.0f;
        if (spriteH < 1.0f)
            spriteH = 1.0f;

        // Row bands in parallel for large sprites (D43), same rules as the fast paths: every
        // pixel is computed independently; only when the texture cannot alias the frame.
        // Band threads get a copy of this sprite's palette cache (thread_local).
        const ClutCache clutCopy = t_clutCache;
        const uint32_t genericPixels = static_cast<uint32_t>((drawX1 - drawX0 + 1) * (drawY1 - drawY0 + 1));
        const uint32_t texTbw = tex.tbw ? tex.tbw : 1u;
        const uint64_t gFbStart = static_cast<uint64_t>(ctx.frame.fbp) * 8192u;
        const uint64_t gFbEnd = gFbStart + static_cast<uint64_t>(fbWidthBlocks) * 8192u * (static_cast<uint64_t>(drawY1) / 32u + 1u);
        const uint64_t gTxStart = static_cast<uint64_t>(tex.tbp0) * 256u;
        const uint64_t gTxEnd = gTxStart + static_cast<uint64_t>(texTbw) * 8192u * (static_cast<uint64_t>(texH) / 32u + 1u);
        const bool gClutApart = (tex.psm != GS_PSM_T8 && tex.psm != GS_PSM_T4) ||
                                spriteClutApart;
        DecodedTexelCache decodedTexels;
        static const bool noTexelCache = std::getenv("REO_GS_NO_TEXEL_CACHE") != nullptr;
        if (fastFrame && !noTexelCache && textureCoordinatesStayInDeclaredSize(ctx.clamp) &&
            gs->m_prim.fst && genericPixels >= 1024u &&
            (tex.psm == GS_PSM_T8 || tex.psm == GS_PSM_T4) && t_clutCache.valid &&
            static_cast<uint64_t>(drawX1) < static_cast<uint64_t>(fbWidthBlocks) * 64u &&
            gClutApart && (gTxEnd <= gFbStart || gTxStart >= gFbEnd) &&
            (tex.psm != GS_PSM_T8 || tex.tbw != 0u))
        {
            // FST samples remain between endpoint UVs. Include the neighboring
            // texels used by bilinear filtering, then clamp exactly as samplePoint.
            const int u0 = static_cast<int>(v0.u >> 4), u1 = static_cast<int>(v1.u >> 4);
            const int vv0 = static_cast<int>(v0.v >> 4), vv1 = static_cast<int>(v1.v >> 4);
            decodedTexels.x = clampInt(std::min(u0, u1) - 1, 0, texW - 1);
            decodedTexels.y = clampInt(std::min(vv0, vv1) - 1, 0, texH - 1);
            decodedTexels.width = clampInt(std::max(u0, u1) + 1, 0, texW - 1) - decodedTexels.x + 1;
            decodedTexels.height = clampInt(std::max(vv0, vv1) + 1, 0, texH - 1) - decodedTexels.y + 1;
            const uint64_t area = static_cast<uint64_t>(decodedTexels.width) * decodedTexels.height;
            if (area <= 65536u && area <= static_cast<uint64_t>(genericPixels) * 2u)
            {
                decodedTexels.pixels.resize(static_cast<size_t>(area));
                bool actualTextureApart = true;
                for (int y = 0; y < decodedTexels.height && actualTextureApart; ++y)
                    for (int x = 0; x < decodedTexels.width && actualTextureApart; ++x)
                    {
                        const int u = decodedTexels.x + x, v = decodedTexels.y + y;
                        uint32_t color;
                        if (tex.psm == GS_PSM_T8)
                        {
                            const uint32_t off = GSPSMT8::addrPSMT8(tex.tbp0, tex.tbw,
                                                                  static_cast<uint32_t>(u), static_cast<uint32_t>(v));
                            actualTextureApart = static_cast<uint64_t>(off) + 1u <= gFbStart || off >= gFbEnd;
                            color = off < gs->m_vramSize ? t_clutCache.table[gs->m_vram[off]] : 0xFFFF00FFu;
                        }
                        else
                        {
                            const uint32_t nibble = GSPSMT4::addrPSMT4(tex.tbp0, texTbw,
                                                                      static_cast<uint32_t>(u), static_cast<uint32_t>(v));
                            const uint32_t off = nibble >> 1;
                            actualTextureApart = static_cast<uint64_t>(off) + 1u <= gFbStart || off >= gFbEnd;
                            const uint32_t index = off < gs->m_vramSize ? (gs->m_vram[off] >> ((nibble & 1u) << 2)) & 0xFu : 0u;
                            color = t_clutCache.table[index & 0xFFu];
                        }
                        decodedTexels.pixels[static_cast<size_t>(y) * decodedTexels.width + x] = color;
                    }
                if (!actualTextureApart)
                    decodedTexels.pixels.clear();
            }
        }
        std::atomic<uint32_t> genericDiscarded{0u};
        uint8_t *const genericVram = gs->m_vram;
        const uint32_t genericVramSize = gs->m_vramSize;
        static const bool textureDepthParallelEnabled = [] {
            const char *e = std::getenv("REO_GS_SPRITE_DEPTH_PARALLEL");
            return e && std::atoi(e) != 0;
        }();
        const bool textureDepthParallel = textureDepthParallelEnabled && !s_noFast &&
            pixelDepthOrDate && genericPixels >= 32768u &&
            spriteTextureDepthParallelSafe(ctx, gs->m_texclut, gs->m_vramSize,
                drawX0, drawY0, drawX1, drawY1, u0f, v0f, u1f, v1f);
        auto genericBand = [&](int yb, int ye) {
        // Depth-aware workers sample live VRAM. Save/restore all retained TLS,
        // and do not overwrite the saved sprite palette table while disabled.
        const TriangleBandTlsScope bandTls(textureDepthParallel, nullptr);
        const PixelDepthScope bandDepth(v1.z);
        if (!textureDepthParallel) t_clutCache = clutCopy;
        const DecodedTexelScope texelScope(decodedTexels.pixels.empty() ? nullptr : &decodedTexels);
        uint32_t discarded = 0;
        for (int y = yb; y <= ye; ++y)
        {
            if (ps2GsWorkerStopRequested()) return;
            float ty = (static_cast<float>(y - unclippedY0) + 0.5f) / spriteH;
            float texVf = v0f + (v1f - v0f) * ty;

            for (int x = drawX0; x <= drawX1; ++x)
            {
                float tx = (static_cast<float>(x - unclippedX0) + 0.5f) / spriteW;
                float texUf = u0f + (u1f - u0f) * tx;
                uint32_t texel = 0xFFFF00FFu;
                if (gs->m_prim.fst)
                {
                    const uint16_t sampleU = static_cast<uint16_t>(clampInt(static_cast<int>(std::lround(texUf * 16.0f)), 0, 0xFFFF));
                    const uint16_t sampleV = static_cast<uint16_t>(clampInt(static_cast<int>(std::lround(texVf * 16.0f)), 0, 0xFFFF));
                    texel = sampleTexture(gs, 0.0f, 0.0f, 1.0f, sampleU, sampleV);
                }
                else
                {
                    texel = sampleTexture(gs,
                                          texUf / static_cast<float>(texW),
                                          texVf / static_cast<float>(texH),
                                          1.0f, 0u, 0u);
                }

                uint8_t tr = static_cast<uint8_t>(texel & 0xFF);
                uint8_t tg = static_cast<uint8_t>((texel >> 8) & 0xFF);
                uint8_t tb = static_cast<uint8_t>((texel >> 16) & 0xFF);
                uint8_t ta = static_cast<uint8_t>((texel >> 24) & 0xFF);

                const TextureCombineResult color = combineTexture(tex, r, g, b, a, tr, tg, tb, ta);
                // Sampling and combination stay generic. For a CT32/24 target,
                // use the existing identical pixel writer for this already-
                // clipped sprite and aggregate diagnostics once per row band.
                if (fastFrame)
                    discarded += writeNoBlend32(genericVram, genericVramSize, ctx, fbBlock, fbWidthBlocks,
                                                x, y, color.r, color.g, color.b, color.a, fastAbe, fastPabe) ? 0u : 1u;
                else
                    writePixel(gs, x, y, color.r, color.g, color.b, color.a);
            }
        }
        if (fastFrame)
            genericDiscarded.fetch_add(discarded, std::memory_order_relaxed);
        };
        if (textureDepthParallel)
            RowPool::get().run(drawY0, drawY1, genericBand);
        else if (!s_noFast && !pixelDepthOrDate && textureCoordinatesStayInDeclaredSize(ctx.clamp) &&
            genericPixels >= 32768u && gClutApart && (gTxEnd <= gFbStart || gTxStart >= gFbEnd))
            RowPool::get().run(drawY0, drawY1, genericBand);
        else
            genericBand(drawY0, drawY1);
        if (fastFrame)
        {
            g_pxCalls.fetch_add(genericPixels, std::memory_order_relaxed);
            g_pxAlpha.fetch_add(genericDiscarded.load(std::memory_order_relaxed), std::memory_order_relaxed);
        }
    }
    else
    {
        static const bool depthParallelEnabled = [] {
            const char *e = std::getenv("REO_GS_SPRITE_DEPTH_PARALLEL");
            return e && std::atoi(e) != 0;
        }();
        auto depthBand = [&](int yBegin, int yEnd) {
        // Worker TLS may contain the previous primitive's depth. Sprite Z is
        // the complete raw second-vertex value, including overflow bits.
        const PixelDepthScope bandDepth(v1.z);
        for (int y = yBegin; y <= yEnd; ++y)
        {
            if (ps2GsWorkerStopRequested()) return;
            for (int x = drawX0; x <= drawX1; ++x)
                writePixel(gs, x, y, r, g, b, a);
        }
        };
        if (depthParallelEnabled && !s_noFast && pixelDepthOrDate && spritePixels >= 32768u &&
            spriteDepthParallelSafe(ctx, gs->m_vramSize, drawX0, drawY0, drawX1, drawY1))
            RowPool::get().run(drawY0, drawY1, depthBand);
        else
            depthBand(drawY0, drawY1);
    }
}

void GSRasterizer::drawTriangle(GS *gs)
{
    const GSVertex* triangleVertices=t_batchVertices?t_batchVertices:gs->m_vtxQueue;
    const GSVertex &v0 = triangleVertices[0];
    const GSVertex &v1 = triangleVertices[1];
    const GSVertex &v2 = triangleVertices[2];
    const auto &ctx = gs->activeContext();
    TriangleProbe probe(ctx, gs->m_prim, triangleVertices);
    static const bool earlyTestsEnabled = [] {
        const char *e = std::getenv("REO_GS_EARLY_TESTS");
        return e && std::atoi(e) != 0;
    }();
    const bool earlyTests = earlyTestsEnabled && gs->m_prim.tme &&
        ((ctx.test & (1ull << 14)) != 0 ||
         ((ctx.test & (1ull << 16)) != 0 && ((ctx.test >> 17) & 3u) != 1u));

    int ofx = ctx.xyoffset.ofx >> 4;
    int ofy = ctx.xyoffset.ofy >> 4;

    float fx0 = v0.x - static_cast<float>(ofx);
    float fy0 = v0.y - static_cast<float>(ofy);
    float fx1 = v1.x - static_cast<float>(ofx);
    float fy1 = v1.y - static_cast<float>(ofy);
    float fx2 = v2.x - static_cast<float>(ofx);
    float fy2 = v2.y - static_cast<float>(ofy);

    int minX = static_cast<int>(std::floor(std::min({fx0, fx1, fx2})));
    int maxX = static_cast<int>(std::ceil(std::max({fx0, fx1, fx2})));
    int minY = static_cast<int>(std::floor(std::min({fy0, fy1, fy2})));
    int maxY = static_cast<int>(std::ceil(std::max({fy0, fy1, fy2})));

    minX = clampInt(minX, ctx.scissor.x0, ctx.scissor.x1);
    maxX = clampInt(maxX, ctx.scissor.x0, ctx.scissor.x1);
    minY = clampInt(minY, ctx.scissor.y0, ctx.scissor.y1);
    maxY = clampInt(maxY, ctx.scissor.y0, ctx.scissor.y1);

    float denom = (fy1 - fy2) * (fx0 - fx2) + (fx2 - fx1) * (fy0 - fy2);
    if (std::fabs(denom) < 0.001f)
        return;

    const float winding = (denom < 0.0f) ? -1.0f : 1.0f;
    const float invAbsDenom = 1.0f / std::fabs(denom);
    constexpr float kEdgeEpsilon = 1.0e-4f;

    static const bool paletteCacheEnabled = [] {
        const char *e = std::getenv("REO_GS_TRI_PALETTE_CACHE");
        return e && std::atoi(e) != 0;
    }();
    TrianglePaletteScope paletteScope(ctx, gs->m_vramSize, paletteCacheEnabled && gs->m_prim.tme &&
        (ctx.tex0.psm == GS_PSM_T4 || ctx.tex0.psm == GS_PSM_T8), minX, minY, maxX, maxY);

    static const bool parallelEnabled = [] {
        const char *e = std::getenv("REO_GS_TRI_PARALLEL");
        return e && std::atoi(e) != 0;
    }();
    const bool parallel = !t_batchVertices && parallelEnabled && std::isfinite(denom) &&
        triangleParallelSafe(ctx, gs->m_prim, triangleVertices, gs->m_texclut, gs->m_vramSize,
                             minX, minY, maxX, maxY);
    probe.parallel = parallel;
    std::vector<TriangleProbeCounts> parallelCounts;
    if (parallel && probe.active) parallelCounts.resize(size_t(maxY - minY + 1));
    auto band = [&](int yBegin, int yEnd) {
        TriangleProbeCounts *counts = probe.active
            ? (parallel ? &parallelCounts[size_t(yBegin - minY)] : &probe.counts) : nullptr;
        const TriangleBandTlsScope bandTls(parallel, counts);
        std::optional<TrianglePaletteScope> bandPalette;
        // Serial draws keep the outer per-triangle cache. Only a worker band
        // constructs its own palette scope; disabled workers sample live VRAM.
        if (parallel && paletteCacheEnabled && gs->m_prim.tme &&
            (ctx.tex0.psm == GS_PSM_T4 || ctx.tex0.psm == GS_PSM_T8))
            bandPalette.emplace(ctx, gs->m_vramSize, true, minX, minY, maxX, maxY);
        for (int y = yBegin; y <= yEnd; ++y)
        {
            if (ps2GsWorkerStopRequested() || triangleBatchTestCancelRow()) return;
            float py = static_cast<float>(y) + 0.5f;
            for (int x = minX; x <= maxX; ++x)
            {
                float px = static_cast<float>(x) + 0.5f;

                float w0 = (((fy1 - fy2) * (px - fx2) + (fx2 - fx1) * (py - fy2)) * winding) * invAbsDenom;
                float w1 = (((fy2 - fy0) * (px - fx2) + (fx0 - fx2) * (py - fy2)) * winding) * invAbsDenom;
                float w2 = 1.0f - w0 - w1;

                if (w0 < -kEdgeEpsilon || w1 < -kEdgeEpsilon || w2 < -kEdgeEpsilon)
                    continue;

                if (counts) ++counts->covered;
                if (earlyTests)
                {
                    t_pixelDepth = depthFromDouble(double(v0.z) + (double(v1.z) - v0.z) * w1 +
                                                   (double(v2.z) - v0.z) * w2);
                    const auto outcome = testTriangleBeforeShading(ctx, gs->m_vram, gs->m_vramSize, x, y, t_pixelDepth);
                    if (outcome != EarlyTriangleResult::Survives)
                    {
                        if (counts)
                        {
                            ++counts->earlyRejected;
                            if (outcome == EarlyTriangleResult::Date) ++counts->dateRejected;
                            else if (outcome == EarlyTriangleResult::Depth) ++counts->zRejected;
                            else if (outcome == EarlyTriangleResult::Bounds) ++counts->boundsRejected;
                            else ++counts->invalidDepth;
                        }
                        continue;
                    }
                }

                uint8_t r, g, b, a;
                if (gs->m_prim.iip)
                {
                    r = clampU8(static_cast<int>(v0.r * w0 + v1.r * w1 + v2.r * w2));
                    g = clampU8(static_cast<int>(v0.g * w0 + v1.g * w1 + v2.g * w2));
                    b = clampU8(static_cast<int>(v0.b * w0 + v1.b * w1 + v2.b * w2));
                    a = clampU8(static_cast<int>(v0.a * w0 + v1.a * w1 + v2.a * w2));
                }
                else
                {
                    r = v2.r;
                    g = v2.g;
                    b = v2.b;
                    a = v2.a;
                }

                if (gs->m_prim.tme)
                {
                    float is, it, iq;
                    uint16_t iu, iv;
                    if (gs->m_prim.fst)
                    {
                        iu = static_cast<uint16_t>(v0.u * w0 + v1.u * w1 + v2.u * w2);
                        iv = static_cast<uint16_t>(v0.v * w0 + v1.v * w1 + v2.v * w2);
                        is = 0.0f;
                        it = 0.0f;
                        iq = 1.0f;
                    }
                    else
                    {
                        // GS receives S, T and Q separately. Interpolate them in
                        // screen space, then let sampleTexture divide S/T by Q.
                        is = v0.s * w0 + v1.s * w1 + v2.s * w2;
                        it = v0.t * w0 + v1.t * w1 + v2.t * w2;
                        iq = v0.q * w0 + v1.q * w1 + v2.q * w2;
                        iu = 0;
                        iv = 0;
                    }

                    uint32_t texel = sampleTexture(gs, is, it, iq, iu, iv);
                    if (counts) ++counts->shaded;

                    uint8_t tr = static_cast<uint8_t>(texel & 0xFF);
                    uint8_t tg = static_cast<uint8_t>((texel >> 8) & 0xFF);
                    uint8_t tb = static_cast<uint8_t>((texel >> 16) & 0xFF);
                    uint8_t ta = static_cast<uint8_t>((texel >> 24) & 0xFF);

                    const auto &tex = ctx.tex0;
                    const uint8_t shadeR = r;
                    const uint8_t shadeG = g;
                    const uint8_t shadeB = b;
                    const uint8_t shadeA = a;
                    const TextureCombineResult color = combineTexture(tex, shadeR, shadeG, shadeB, shadeA, tr, tg, tb, ta);

                    r = color.r;
                    g = color.g;
                    b = color.b;
                    a = color.a;
                }

                if (!earlyTests)
                    t_pixelDepth = depthFromDouble(double(v0.z) + (double(v1.z) - v0.z) * w1 +
                                                   (double(v2.z) - v0.z) * w2);
                writePixel(gs, x, y, r, g, b, a);
            }
        }
    };
    if (parallel)
    {
        RowPool::get().run(minY, maxY, band);
        // Each band writes a unique slot; merge after all workers have joined
        // this task, so neither diagnostics nor palette state race.
        for (const auto &counts : parallelCounts)
        {
#define ADD_BAND_COUNT(field) probe.counts.field += counts.field
            ADD_BAND_COUNT(covered); ADD_BAND_COUNT(shaded); ADD_BAND_COUNT(dateRejected); ADD_BAND_COUNT(zRejected);
            ADD_BAND_COUNT(alphaNoFramebuffer); ADD_BAND_COUNT(boundsRejected); ADD_BAND_COUNT(invalidDepth);
            ADD_BAND_COUNT(depthWrites); ADD_BAND_COUNT(framebufferWrites); ADD_BAND_COUNT(framebufferMasked);
            ADD_BAND_COUNT(earlyRejected);
#undef ADD_BAND_COUNT
        }
    }
    else
        band(t_batchRowClip?std::max(minY,t_batchY0):minY, t_batchRowClip?std::min(maxY,t_batchY1):maxY);
}

void GSRasterizer::drawLine(GS *gs)
{
    const GSVertex &v0 = gs->m_vtxQueue[0];
    const GSVertex &v1 = gs->m_vtxQueue[1];
    const auto &ctx = gs->activeContext();

    int ofx = ctx.xyoffset.ofx >> 4;
    int ofy = ctx.xyoffset.ofy >> 4;

    int x0 = static_cast<int>(v0.x) - ofx;
    int y0 = static_cast<int>(v0.y) - ofy;
    int x1 = static_cast<int>(v1.x) - ofx;
    int y1 = static_cast<int>(v1.y) - ofy;

    int dx = std::abs(x1 - x0);
    int dy = -std::abs(y1 - y0);
    int sx = (x0 < x1) ? 1 : -1;
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx + dy;

    int totalSteps = std::max(std::abs(x1 - x0), std::abs(y1 - y0));
    if (totalSteps == 0)
        totalSteps = 1;
    int step = 0;

    for (;;)
    {
        if ((step & 63) == 0 && ps2GsWorkerStopRequested()) return;
        float t = static_cast<float>(step) / static_cast<float>(totalSteps);
        uint8_t r, g, b, a;
        if (gs->m_prim.iip)
        {
            r = clampU8(static_cast<int>(v0.r + (v1.r - v0.r) * t));
            g = clampU8(static_cast<int>(v0.g + (v1.g - v0.g) * t));
            b = clampU8(static_cast<int>(v0.b + (v1.b - v0.b) * t));
            a = clampU8(static_cast<int>(v0.a + (v1.a - v0.a) * t));
        }
        else
        {
            r = v1.r;
            g = v1.g;
            b = v1.b;
            a = v1.a;
        }

        t_pixelDepth = depthFromDouble(double(v0.z) + (double(v1.z) - v0.z) * t);
        writePixel(gs, x0, y0, r, g, b, a);

        if (x0 == x1 && y0 == y1)
            break;

        int e2 = 2 * err;
        if (e2 >= dy)
        {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx)
        {
            err += dx;
            y0 += sy;
        }
        ++step;
    }
}
