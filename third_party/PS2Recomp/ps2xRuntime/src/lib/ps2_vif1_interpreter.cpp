#include "parent_natural_runtime.h"
#include "palette_dma_origin.h"
#include "resident_vif_live_hooks.h"
#include "pose_origin_capture.h"
#include "vu_program_collection.h"
#include "vif_launch_overhead.h"
#include <cstdlib>
#include <cstdio>
// Based on Blackline Interactive implementation
#include "runtime/ps2_memory.h"
#include <atomic>
#include <chrono>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include "ps2_log.h"

enum VIFCmd : uint8_t
{
    VIF_NOP = 0x00,
    VIF_STCYCL = 0x01,
    VIF_OFFSET = 0x02,
    VIF_BASE = 0x03,
    VIF_ITOP = 0x04,
    VIF_STMOD = 0x05,
    VIF_MSKPATH3 = 0x06,
    VIF_MARK = 0x07,
    VIF_FLUSHE = 0x10,
    VIF_FLUSH = 0x11,
    VIF_FLUSHA = 0x13,
    VIF_MSCAL = 0x14,
    VIF_MSCALF = 0x15,
    VIF_MSCNT = 0x17,
    VIF_STMASK = 0x20,
    VIF_STROW = 0x30,
    VIF_STCOL = 0x31,
    VIF_MPG = 0x4A,
    VIF_DIRECT = 0x50,
    VIF_DIRECTHL = 0x51,
};

namespace
{
    std::atomic<uint32_t> s_debugVu1KickCount{0};
    std::atomic<uint32_t> s_debugVif1OpcodeCount{0};
    constexpr uint8_t kGifFmtImage = 2u;

    struct Vif1StreamState
    {
        const uint8_t* rdram = nullptr;
        uint32_t pendingCode = 0;
        std::vector<uint8_t> pending;
        reo_palette_origin::Spans pendingOrigins;
        reo_parent_natural::Origins pendingParentOrigins;
    };
    std::recursive_mutex s_vif1StreamMutex;
    std::unordered_map<PS2Memory*, Vif1StreamState> s_vif1Streams;

    uint32_t vif1PayloadBytes(uint8_t opcode, uint8_t num, uint16_t imm, uint32_t cycle)
    {
        if (opcode == VIF_STMASK) return 4u;
        if (opcode == VIF_STROW || opcode == VIF_STCOL) return 16u;
        if (opcode == VIF_MPG) return (num ? num : 256u) * 8u;
        if (opcode == VIF_DIRECT || opcode == VIF_DIRECTHL) return (imm ? imm : 65536u) * 16u;
        if ((opcode & 0x60u) != 0x60u) return 0u;
        const uint32_t vn = (opcode >> 2) & 3u, vl = opcode & 3u;
        const uint32_t bits = vl == 0 ? 32u : vl == 2 ? 8u : 16u;
        const uint32_t vectorBytes = vn == 3 && vl == 3 ? 2u : ((vn + 1u) * bits + 7u) / 8u;
        // Keep the existing zero-cycle behavior while correcting stream carry.
        const uint32_t cl = (cycle & 255u) ? (cycle & 255u) : 1u;
        const uint32_t wl = ((cycle >> 8) & 255u) ? ((cycle >> 8) & 255u) : 1u;
        const uint32_t writes = num ? num : 256u;
        const uint32_t sources = cl >= wl ? writes : (writes / wl) * cl + std::min(writes % wl, cl);
        return (sources * vectorBytes + 3u) & ~3u;
    }

    uint64_t vifDiagnosticHash(const uint8_t* data, uint32_t bytes)
    {
        uint64_t hash = 14695981039346656037ull;
        if (data)
            for (uint32_t i = 0; i < bytes; ++i)
                hash = (hash ^ data[i]) * 1099511628211ull;
        return hash;
    }

    struct VifDiagnosticConfig
    {
        uint32_t count = 0, gate = 0, mask = 0xFFFFFFFFu, value = 0;
        uint64_t byteBudget = 16u * 1024u * 1024u;
        double afterSeconds = 0;
        bool hasGate = false;

        VifDiagnosticConfig()
        {
            auto number = [](const char* name, uint64_t fallback)
            {
                const char* text = std::getenv(name);
                return text ? std::strtoull(text, nullptr, 0) : fallback;
            };
            count = static_cast<uint32_t>(std::min<uint64_t>(512u,
                number("REO_VIF1_DUMP_COUNT", number("REO_VIF1_DUMP", 0))));
            byteBudget = std::min<uint64_t>(64u * 1024u * 1024u,
                number("REO_VIF1_DUMP_BYTES", byteBudget));
            gate = static_cast<uint32_t>(number("REO_VIF1_DUMP_GATE", 0));
            mask = static_cast<uint32_t>(number("REO_VIF1_DUMP_MASK", mask));
            value = static_cast<uint32_t>(number("REO_VIF1_DUMP_VALUE", 0));
            hasGate = std::getenv("REO_VIF1_DUMP_GATE") != nullptr;
            if (const char* text = std::getenv("REO_VIF1_DUMP_AT"))
                afterSeconds = std::max(0.0, std::atof(text));
        }
    };

    struct VifDiagnosticState
    {
        const VifDiagnosticConfig config;
        std::chrono::steady_clock::time_point first = std::chrono::steady_clock::now();
        bool armed = false;
        uint32_t nextIndex = 0, loggedCommands = 0;
        uint64_t writtenBytes = 0;
    };

    void vifDiagnosticRegisters(FILE* file, const VIFRegisters& regs)
    {
        std::fprintf(file, "{\"stat\":%u,\"cycle\":%u,\"mode\":%u,\"num\":%u,"
            "\"mask\":%u,\"code\":%u,\"itops\":%u,\"base\":%u,\"ofst\":%u,"
            "\"tops\":%u,\"itop\":%u,\"top\":%u,"
            "\"row\":[%u,%u,%u,%u],\"col\":[%u,%u,%u,%u]}",
            regs.stat, regs.cycle, regs.mode, regs.num, regs.mask, regs.code,
            regs.itops, regs.base, regs.ofst, regs.tops, regs.itop, regs.top,
            regs.row[0], regs.row[1], regs.row[2], regs.row[3],
            regs.col[0], regs.col[1], regs.col[2], regs.col[3]);
    }

    // Capture the actual incoming stream boundaries. Arming observes RAM only;
    // it never scans GIF/UNPACK payload bytes as if they were VIF commands.
    struct VifDiagnosticCapture
    {
        PS2Memory& memory;
        VifDiagnosticState& state;
        VIFRegisters before{};
        uint32_t index = 0, bytes = 0;
        uint64_t dataHash = 0, codeHash = 0, vuDataHash = 0;
        double elapsed = 0;
        uint32_t retainedBytes = 0, carryBytes = 0;
        bool active = false, completeFile = false;

        VifDiagnosticCapture(PS2Memory& owner, const uint8_t* data, uint32_t size,bool parentOpaque=false)
            : memory(owner), state([]() -> VifDiagnosticState&
              { static VifDiagnosticState diagnostic; return diagnostic; }())
        {
            const auto& config = state.config;
            if(parentOpaque)return; // Padded owner bytes are never diagnostic raw authority.
            if (!config.count || state.nextIndex >= config.count)
                return;
            // Full raw-bank diagnostic snapshots need an explicit guest/GPU coherence boundary.
            if(reo_resident_live::enabled(memory))return;
            elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - state.first).count();
            if (!state.armed)
            {
                if (elapsed < config.afterSeconds)
                    return;
                uint32_t gateWord = 0;
                if (config.hasGate)
                {
                    if (!memory.getRDRAM() || config.gate > ps2RamBackingBytes - 4u)
                        return;
                    std::memcpy(&gateWord, memory.getRDRAM() + config.gate, sizeof(gateWord));
                    if ((gateWord & config.mask) != (config.value & config.mask))
                        return;
                }
                state.armed = true;
                auto snapshot = [&](const char* path, const uint8_t* source, uint32_t length)
                {
                    if (!source || length > config.byteBudget - state.writtenBytes)
                        return;
                    if (FILE* file = std::fopen(path, "wb"))
                    {
                        state.writtenBytes += std::fwrite(source, 1, length, file);
                        std::fclose(file);
                    }
                };
                snapshot("vif1_initial_code.bin", memory.getVU1Code(), PS2_VU1_CODE_SIZE);
                snapshot("vif1_initial_data.bin", memory.getVU1Data(), PS2_VU1_DATA_SIZE);
                snapshot("vif1_initial_regs.bin", reinterpret_cast<const uint8_t*>(&memory.vif1_regs), sizeof(VIFRegisters));
                std::fprintf(stderr, "[VIF1-DUMP] armed elapsed=%.6f gate=0x%x word=0x%x count=%u budget=%llu\n",
                    elapsed, config.gate, gateWord, config.count, static_cast<unsigned long long>(config.byteBudget));
            }
            active = true;
            index = state.nextIndex++;
            bytes = size;
            before = memory.vif1_regs;
            dataHash = vifDiagnosticHash(data, size);
            codeHash = vifDiagnosticHash(memory.getVU1Code(), PS2_VU1_CODE_SIZE);
            vuDataHash = vifDiagnosticHash(memory.getVU1Data(), PS2_VU1_DATA_SIZE);
            if (size <= config.byteBudget - state.writtenBytes)
            {
                char path[64];
                std::snprintf(path, sizeof(path), "vif1_%04u.bin", index);
                if (FILE* file = std::fopen(path, "wb"))
                {
                    const size_t written = std::fwrite(data, 1, size, file);
                    state.writtenBytes += written;
                    completeFile = written == size;
                    std::fclose(file);
                }
            }
        }

        bool logCommand() { return active && state.loggedCommands++ < 2048u; }

        ~VifDiagnosticCapture()
        {
            if (!active)
                return;
            if (FILE* file = std::fopen("vif1_buffers.jsonl", index ? "a" : "w"))
            {
                std::fprintf(file, "{\"index\":%u,\"bytes\":%u,\"elapsed\":%.9f,\"complete_file\":%s,"
                    "\"input_fnv\":\"%016llx\",\"code_before_fnv\":\"%016llx\","
                    "\"data_before_fnv\":\"%016llx\",\"before\":",
                    index, bytes, elapsed, completeFile ? "true" : "false",
                    static_cast<unsigned long long>(dataHash), static_cast<unsigned long long>(codeHash),
                    static_cast<unsigned long long>(vuDataHash));
                vifDiagnosticRegisters(file, before);
                std::fprintf(file, ",\"after\":");
                vifDiagnosticRegisters(file, memory.vif1_regs);
                std::fprintf(file, ",\"carry_bytes\":%u,\"retained_bytes\":%u,\"code_after_fnv\":\"%016llx\",\"data_after_fnv\":\"%016llx\"}\n",
                    carryBytes, retainedBytes,
                    static_cast<unsigned long long>(vifDiagnosticHash(memory.getVU1Code(), PS2_VU1_CODE_SIZE)),
                    static_cast<unsigned long long>(vifDiagnosticHash(memory.getVU1Data(), PS2_VU1_DATA_SIZE)));
                std::fclose(file);
            }
        }
    };

    uint32_t gifImageQwcFromTag(const uint8_t *data, uint32_t sizeBytes)
    {
        if (!data || sizeBytes < 16u)
            return 0u;

        uint64_t tagLo = 0u;
        std::memcpy(&tagLo, data, sizeof(tagLo));
        const uint8_t flg = static_cast<uint8_t>((tagLo >> 58) & 0x3u);
        if (flg != kGifFmtImage)
            return 0u;

        return static_cast<uint32_t>(tagLo & 0x7FFFu);
    }
}

void PS2Memory::processVIF1Data(uint32_t srcPhys, uint32_t sizeBytes)
{
    if (!m_rdram || !m_gsVRAM || sizeBytes == 0u)
        return;
    if (srcPhys >= ps2RamBackingBytes)
        return;

    const uint64_t requestedEnd = static_cast<uint64_t>(srcPhys) + static_cast<uint64_t>(sizeBytes);
    if (requestedEnd > static_cast<uint64_t>(ps2RamBackingBytes))
        sizeBytes = ps2RamBackingBytes - srcPhys;

    processVIF1Data(m_rdram + srcPhys, sizeBytes);
}

void PS2Memory::processVIF1Data(const uint8_t *data, uint32_t sizeBytes)
{
    if (!data || !m_gsVRAM || sizeBytes == 0u)
        return;
    const bool overhead = vif_launch_overhead::active();
    vif_launch_overhead::ParseScope parseScope(overhead);
    std::lock_guard<std::recursive_mutex> streamLock(s_vif1StreamMutex);
    parseScope.lockAcquired();
    auto origins=reo_palette_origin::begin(this,data,sizeBytes,m_rdram,m_scratchpad);
    auto parentOrigins=reo_parent_natural::parserBegin(m_rdram,data,sizeBytes);
    VifDiagnosticCapture capture(*this,data,sizeBytes,parentOrigins&&reo_parent_natural::parserHasOpaque(m_rdram,parentOrigins,0,sizeBytes));
    auto& stream = s_vif1Streams[this];
    if (stream.rdram != m_rdram || (!stream.pending.empty() && vif1_regs.code != stream.pendingCode))
    {
        if(stream.pendingParentOrigins&&reo_parent_natural::parserHasOpaque(m_rdram,stream.pendingParentOrigins,0,uint32_t(stream.pending.size())))
            throw std::runtime_error("VIF reset cannot discard a retained owned parent payload");
        stream.pending.clear();stream.pendingParentOrigins.reset();
    } // Initialization/FBRST: only genuinely raw pending source may be discarded.
    stream.rdram = m_rdram;
    std::vector<uint8_t> combined;
    if (!stream.pending.empty())
    {
        capture.carryBytes = static_cast<uint32_t>(stream.pending.size());
        origins=reo_palette_origin::concatenate(stream.pendingOrigins,capture.carryBytes,origins);
        parentOrigins=reo_parent_natural::parserConcat(m_rdram,stream.pendingParentOrigins,parentOrigins);
        combined.reserve(stream.pending.size() + sizeBytes);
        combined.insert(combined.end(), stream.pending.begin(), stream.pending.end());
        combined.insert(combined.end(), data, data + sizeBytes);
        data = combined.data();
        sizeBytes = static_cast<uint32_t>(combined.size());
        stream.pending.clear();
    }

    auto recomputeVif1Tops = [&]()
    {
        const bool dbf = (vif1_regs.stat & (1u << 7)) != 0u;
        const uint32_t base = vif1_regs.base & 0x3FFu;
        const uint32_t ofst = vif1_regs.ofst & 0x3FFu;
        vif1_regs.tops = dbf ? ((base + ofst) & 0x3FFu) : base;
    };

    uint32_t pos = 0;
    const bool parentOpaqueStream=parentOrigins&&reo_parent_natural::parserHasOpaque(m_rdram,parentOrigins,0,sizeBytes);
    PoseOriginStreamScope poseStream(parentOpaqueStream?nullptr:data,parentOpaqueStream?0:sizeBytes,capture.carryBytes,stream.pendingCode,&pos);

    while (pos + 4 <= sizeBytes)
    {
        if (m_vif1PendingPath2ImageQwc != 0u)
        {
            const uint32_t availableQw = (sizeBytes - pos) / 16u;
            if (availableQw == 0u)
            {
                break;
            }

            const uint32_t chunkQw = std::min<uint32_t>(m_vif1PendingPath2ImageQwc, availableQw);
            std::vector<uint8_t> imagePacket(16u + static_cast<size_t>(chunkQw) * 16u, 0u);
            const uint64_t imageTag =
                static_cast<uint64_t>(chunkQw & 0x7FFFu) |
                ((m_vif1PendingPath2ImageQwc == chunkQw) ? (1ull << 15) : 0ull) |
                (static_cast<uint64_t>(kGifFmtImage) << 58);
            std::memcpy(imagePacket.data(), &imageTag, sizeof(imageTag));
            reo_parent_natural::parserRequireRaw(m_rdram,parentOrigins,pos,chunkQw*16u);
            std::memcpy(imagePacket.data() + 16u, data + pos, static_cast<size_t>(chunkQw) * 16u);
            submitGifPacket(GifPathId::Path2,
                            imagePacket.data(),
                            static_cast<uint32_t>(imagePacket.size()),
                            true,
                            m_vif1PendingPath2DirectHl);

            pos += chunkQw * 16u;
            m_vif1PendingPath2ImageQwc -= chunkQw;
            if (m_vif1PendingPath2ImageQwc == 0u)
            {
                m_vif1PendingPath2DirectHl = false;
            }
            continue;
        }

        const uint32_t commandStart = pos;
        uint32_t cmd;
        reo_parent_natural::parserRequireRaw(m_rdram,parentOrigins,pos,4u);
        memcpy(&cmd, data + pos, 4);
        pos += 4;

        uint8_t opcode = (cmd >> 24) & 0x7F;
        uint16_t imm = cmd & 0xFFFF;
        uint8_t num = (cmd >> 16) & 0xFF;
        const bool irq = (cmd & 0x80000000u) != 0u;

        // DMAC transfers can end between a command and its data or within its
        // data. Preserve the command with its partial payload; the next call
        // resumes it rather than treating its remaining words as VIFcodes.
        // Payload writes are deferred until complete in this synchronous model.
        if (vif1PayloadBytes(opcode, num, imm, vif1_regs.cycle) > sizeBytes - pos)
        {
            vif1_regs.code = cmd;
            vif1_regs.num = num;
            if (irq) vif1_regs.stat |= (1u << 11);
            pos = commandStart;
            break;
        }

        vif_launch_overhead::CommandScope commandScope(overhead, opcode);
        const uint32_t opcodeIndex = s_debugVif1OpcodeCount.fetch_add(1, std::memory_order_relaxed);
        if (opcodeIndex < 160u || capture.logCommand())
        {
            RUNTIME_LOG("[vif1:cmd] idx=" << opcodeIndex
                                          << " buffer=" << capture.index << " pos=" << (pos - 4u)
                                          << " carry=" << capture.carryBytes
                                          << " opcode=0x" << std::hex << static_cast<uint32_t>(opcode)
                                          << " imm=0x" << imm
                                          << std::dec
                                          << " num=" << static_cast<uint32_t>(num)
                                          << " irq=" << static_cast<uint32_t>(irq ? 1u : 0u)
                                          << " base=" << vif1_regs.base << " ofst=" << vif1_regs.ofst
                                          << " top=" << vif1_regs.top << " tops=" << vif1_regs.tops
                                          << " itop=" << vif1_regs.itop << " itops=" << vif1_regs.itops
                                          << " dbf=" << ((vif1_regs.stat >> 7) & 1u)
                                          << std::endl);
        }

        // Track most-recent command for VIFn_CODE emulation.
        vif1_regs.code = cmd;
        vif1_regs.num = num;
        if (irq)
            vif1_regs.stat |= (1u << 11); // INT

        if (opcode == VIF_NOP)
        {
            continue;
        }
        else if (opcode == VIF_STCYCL)
        {
            vif1_regs.cycle = imm;
            reo_resident_live::control(*this,32,&vif1_regs.cycle,4);
            continue;
        }
        else if (opcode == VIF_OFFSET)
        {
            vif1_regs.ofst = imm & 0x3FFu;
            vif1_regs.stat &= ~(1u << 7); // clear DBF
            recomputeVif1Tops();
            continue;
        }
        else if (opcode == VIF_BASE)
        {
            vif1_regs.base = imm & 0x3FFu;
            continue;
        }
        else if (opcode == VIF_ITOP)
        {
            vif1_regs.itops = imm & 0x3FFu;
            continue;
        }
        else if (opcode == VIF_STMOD)
        {
            vif1_regs.mode = imm & 3u;
            reo_resident_live::control(*this,36,&vif1_regs.mode,4);
            continue;
        }
        else if (opcode == VIF_MSKPATH3)
        {
            // VIF command docs: MSKPATH3 uses IMMEDIATE bit 15.
            const bool wasMasked = m_path3Masked;
            m_path3Masked = (imm & 0x8000u) != 0u;
            if (wasMasked && !m_path3Masked)
                flushMaskedPath3Packets();
            continue;
        }
        else if (opcode == VIF_MARK)
        {
            vif1_regs.mark = imm;
            vif1_regs.stat |= (1u << 6); // MRK
            continue;
        }
        else if (opcode == VIF_FLUSHE || opcode == VIF_FLUSH || opcode == VIF_FLUSHA)
        {
            reo_resident_live::barrier(*this,reo_resident_live::Barrier::VifFlush);
            continue;
        }
        else if (opcode == VIF_MSCAL || opcode == VIF_MSCALF)
        {
            vif1_regs.itop = vif1_regs.itops & 0x3FFu;
            vif1_regs.top = vif1_regs.tops & 0x3FFu;
            vif1_regs.stat ^= (1u << 7); // toggle DBF
            recomputeVif1Tops();
            // VU1 TPC is 11 bits (PCSX2 vu1ExecMicro: addr & 0x7FF, << 3).
            uint32_t startPC = ((uint32_t)imm & 0x7FFu) * 8u;
            const uint32_t kickIndex = s_debugVu1KickCount.fetch_add(1, std::memory_order_relaxed);
            if (kickIndex < 48u)
            {
                RUNTIME_LOG("[vif1:mscal] idx=" << kickIndex
                                                << " opcode=0x" << std::hex << static_cast<uint32_t>(opcode)
                                                << " imm=0x" << imm
                                                << " startPc=0x" << startPC
                                                << " itop=0x" << vif1_regs.itop
                                                << std::dec << std::endl);
            }
            if (m_vu1MscalCallback)
                m_vu1MscalCallback(startPC, vif1_regs.itop);
            continue;
        }
        else if (opcode == VIF_MSCNT)
        {
            vif1_regs.itop = vif1_regs.itops & 0x3FFu;
            vif1_regs.top = vif1_regs.tops & 0x3FFu;
            vif1_regs.stat ^= (1u << 7); // toggle DBF
            recomputeVif1Tops();
            const uint32_t kickIndex = s_debugVu1KickCount.fetch_add(1, std::memory_order_relaxed);
            if (kickIndex < 48u)
            {
                RUNTIME_LOG("[vif1:mscnt] idx=" << kickIndex
                                                << " itop=0x" << std::hex << vif1_regs.itop
                                                << " pc=resume"
                                                << std::dec << std::endl);
            }
            if (m_vu1MscntCallback)
                m_vu1MscntCallback(vif1_regs.itop);
            continue;
        }
        else if (opcode == VIF_STMASK)
        {
            if (pos + 4 > sizeBytes)
                break;
            uint32_t maskValue = 0;
            reo_parent_natural::parserRequireRaw(m_rdram,parentOrigins,pos,4u);
            std::memcpy(&maskValue, data + pos, sizeof(maskValue));
            vif1_regs.mask = maskValue;
            reo_resident_live::control(*this,40,&vif1_regs.mask,4);
            pos += 4;
            continue;
        }
        else if (opcode == VIF_STROW)
        {
            if (pos + 16 > sizeBytes)
                break;
            reo_parent_natural::parserRequireRaw(m_rdram,parentOrigins,pos,16u);
            std::memcpy(vif1_regs.row, data + pos, 16);
            reo_resident_live::control(*this,0,data+pos,16);
            pos += 16;
            continue;
        }
        else if (opcode == VIF_STCOL)
        {
            if (pos + 16 > sizeBytes)
                break;
            reo_parent_natural::parserRequireRaw(m_rdram,parentOrigins,pos,16u);
            std::memcpy(vif1_regs.col, data + pos, 16);
            reo_resident_live::control(*this,16,data+pos,16);
            pos += 16;
            continue;
        }
        else if (opcode == VIF_MPG)
        {
            uint32_t destAddr = ((uint32_t)imm * 8u) & (PS2_VU1_CODE_SIZE - 1u);
            // VIF MPG semantics: NUM==0 means 256 instructions (2048 bytes).
            // MPG payload is instruction-packed and should not be QW-aligned.
            const uint32_t instructionCount = (num == 0u) ? 256u : static_cast<uint32_t>(num);
            const uint32_t mpgBytes = instructionCount * 8u;
            if (m_vu1Code && mpgBytes > 0)
            {
                uint32_t copied = 0;
                while (copied < mpgBytes)
                {
                    const uint32_t copyBytes = std::min(mpgBytes - copied, PS2_VU1_CODE_SIZE - destAddr);
                    reo_parent_natural::parserRequireRaw(m_rdram,parentOrigins,pos+copied,copyBytes);
                    std::memcpy(m_vu1Code + destAddr, data + pos + copied, copyBytes);
                    copied += copyBytes;
                    destAddr = (destAddr + copyBytes) & (PS2_VU1_CODE_SIZE - 1u);
                }
                vu_program_collection::recordMpg(this,m_vu1Code,PS2_VU1_CODE_SIZE,
                    (uint32_t(imm)*8u)&(PS2_VU1_CODE_SIZE-1u),instructionCount,
                    data+pos,mpgBytes);
                reo_resident_live::codeUploaded(*this);
            }
            pos += mpgBytes;
            if (pos > sizeBytes)
                break;
            continue;
        }
        else if (opcode == VIF_DIRECT || opcode == VIF_DIRECTHL)
        {
            uint32_t qwCount = imm;
            if (qwCount == 0)
                qwCount = 65536;
            const uint32_t availableQw = (sizeBytes - pos) / 16u;
            const bool truncated = qwCount > availableQw;
            if (qwCount > availableQw)
                qwCount = availableQw;

            if (qwCount > 0)
            {
                const bool directHl = (opcode == VIF_DIRECTHL);
                reo_parent_natural::parserRequireRaw(m_rdram,parentOrigins,pos,qwCount*16u);
                submitGifPacket(GifPathId::Path2, data + pos, qwCount * 16, true, directHl);

                // An IMAGE tag longer than this DIRECT continues in later DIRECTs; the GS keeps
                // the GIF transfer state (ps2_gs_gpu.cpp). The VIF stream after DIRECT data is
                // VIFcodes again, not image data.
            }

            pos += qwCount * 16;
            if (truncated)
            {
                pos = sizeBytes;
                break;
            }
            continue;
        }
        else if ((opcode & 0x60) == 0x60)
        {
            uint8_t vn = (opcode >> 2) & 0x3;
            uint8_t vl = opcode & 0x3;
            const bool maskEnable = (opcode & 0x10u) != 0u;
            int components = vn + 1;
            int bitsPerComponent = 32;
            switch (vl)
            {
            case 0:
                bitsPerComponent = 32;
                break;
            case 1:
                bitsPerComponent = 16;
                break;
            case 2:
                bitsPerComponent = 8;
                break;
            case 3:
                bitsPerComponent = (vn == 3) ? 4 : 16;
                break;
            default:
                break;
            }
            int bitsPerVector = (vl == 3 && vn == 3) ? 16 : (components * bitsPerComponent);
            uint32_t bytesPerVector = (bitsPerVector + 7) / 8;
            // UNPACK semantics: NUM is 8-bit and NUM==0 means 256 vectors (writes).
            const uint32_t writeVectorCount = (num == 0u) ? 256u : static_cast<uint32_t>(num);

            // STCYCL controls write cycles for UNPACK.
            uint32_t cl = vif1_regs.cycle & 0xFFu;
            uint32_t wl = (vif1_regs.cycle >> 8) & 0xFFu;
            if (cl == 0u)
                cl = 1u;
            if (wl == 0u)
                wl = 1u;

            uint32_t sourceVectorCount = writeVectorCount;
            if (cl < wl)
            {
                const uint32_t fullBlocks = writeVectorCount / wl;
                uint32_t remainder = writeVectorCount % wl;
                if (remainder > cl)
                    remainder = cl;
                sourceVectorCount = fullBlocks * cl + remainder;
            }

            uint32_t totalBytes = sourceVectorCount * bytesPerVector;
            totalBytes = (totalBytes + 3) & ~3u;

            uint32_t vuAddr = (uint32_t)imm & 0x3FFu;
            if ((imm & 0x8000u) != 0u)
                vuAddr = (vuAddr + (vif1_regs.tops & 0x3FFu)) & 0x3FFu;

            const bool zeroExtend = (imm & 0x4000u) != 0u;
            if(reo_parent_natural::parserOpaqueUnpack(*this,parentOrigins,pos,totalBytes,cmd,vif1_regs.tops&1023u,vif1_regs.cycle,vif1_regs.mode)){
                pos+=totalBytes;continue;
            }
            reo_parent_natural::parserRequireRaw(m_rdram,parentOrigins,pos,totalBytes);
            reo_palette_origin::complete(this,cmd,vif1_regs.tops&1023u,data+pos,totalBytes,origins,pos);
            // Intercept the raw complete payload before fast memcpy OR any CPU lane math.
            // Dual-write: the resident session records the raw upload for future GPU
            // launches, while the CPU banks below stay authoritative so a CPU fallback
            // launch observes identical state with or without a session. Validation
            // throws before any CPU write, preserving the original refusal behavior.
            reo_resident_live::unpack(*this,cmd,vif1_regs.tops&1023u,data+pos,totalBytes);
            if (m_vu1Data && totalBytes > 0 && pos + totalBytes <= sizeBytes)
            {
                const uint8_t *srcBase = data + pos;
                // V4-32 writes all four raw lanes in mode 0. Equal normalized
                // write/read cycles are contiguous, provided VU memory does not
                // wrap and source writes cannot change later source vectors.
                const uint32_t copyBytes = writeVectorCount * 16u;
                const uintptr_t sourceBegin = reinterpret_cast<uintptr_t>(srcBase);
                const uintptr_t destinationBegin = reinterpret_cast<uintptr_t>(m_vu1Data + vuAddr * 16u);
                const bool separateRanges = sourceBegin <= destinationBegin
                    ? destinationBegin - sourceBegin >= copyBytes
                    : sourceBegin - destinationBegin >= copyBytes;
                if (vn == 3u && vl == 0u && !maskEnable && vif1_regs.mode == 0u &&
                    cl == wl && vuAddr + writeVectorCount <= 1024u && separateRanges)
                {
                    std::memcpy(m_vu1Data + vuAddr * 16u, srcBase, copyBytes);
                    pos += totalBytes;
                    continue;
                }
                uint32_t srcIndex = 0u;
                for (uint32_t writeIndex = 0; writeIndex < writeVectorCount; ++writeIndex)
                {
                    const uint32_t cyclePos = writeIndex % wl;
                    const bool sourceAvailable = (cl >= wl) || (cyclePos < cl);

                    uint32_t destVec = 0;
                    if (cl >= wl)
                    {
                        destVec = (vuAddr + (writeIndex / wl) * cl + cyclePos) & 0x3FFu;
                    }
                    else
                    {
                        destVec = (vuAddr + writeIndex) & 0x3FFu;
                    }

                    uint32_t destOff = destVec * 16u;
                    if (destOff + 16u > PS2_VU1_DATA_SIZE)
                    {
                        if (sourceAvailable && srcIndex < sourceVectorCount)
                            ++srcIndex;
                        continue;
                    }

                    uint32_t lanes[4] = {0u, 0u, 0u, 0u};
                    std::memcpy(lanes, m_vu1Data + destOff, sizeof(lanes));
                    uint32_t decompressed[4] = {lanes[0], lanes[1], lanes[2], lanes[3]};
                    bool decoded = false;

                    const uint8_t *srcVec = nullptr;
                    if (sourceAvailable && srcIndex < sourceVectorCount)
                    {
                        srcVec = srcBase + srcIndex * bytesPerVector;
                        ++srcIndex;
                        decoded = true;
                    }

                    auto extend16 = [&](uint16_t raw) -> uint32_t
                    {
                        if (zeroExtend)
                            return static_cast<uint32_t>(raw);
                        return static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(raw)));
                    };

                    auto extend8 = [&](uint8_t raw) -> uint32_t
                    {
                        if (zeroExtend)
                            return static_cast<uint32_t>(raw);
                        return static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(raw)));
                    };

                    bool handledFormat = true;
                    if (!decoded)
                    {
                        handledFormat = false;
                    }
                    else if (vl == 0u)
                    {
                        if (components == 1)
                        {
                            uint32_t scalar = 0;
                            std::memcpy(&scalar, srcVec, sizeof(scalar));
                            decompressed[0] = scalar;
                            decompressed[1] = scalar;
                            decompressed[2] = scalar;
                            decompressed[3] = scalar;
                        }
                        else
                        {
                            const uint32_t limit = (components > 4) ? 4u : static_cast<uint32_t>(components);
                            for (uint32_t c = 0; c < limit; ++c)
                            {
                                uint32_t scalar = 0;
                                std::memcpy(&scalar, srcVec + c * 4u, sizeof(scalar));
                                decompressed[c] = scalar;
                            }
                        }
                    }
                    else if (vl == 1u)
                    {
                        if (components == 1)
                        {
                            uint16_t raw = 0;
                            std::memcpy(&raw, srcVec, sizeof(raw));
                            const uint32_t scalar = extend16(raw);
                            decompressed[0] = scalar;
                            decompressed[1] = scalar;
                            decompressed[2] = scalar;
                            decompressed[3] = scalar;
                        }
                        else
                        {
                            const uint32_t limit = (components > 4) ? 4u : static_cast<uint32_t>(components);
                            for (uint32_t c = 0; c < limit; ++c)
                            {
                                uint16_t raw = 0;
                                std::memcpy(&raw, srcVec + c * 2u, sizeof(raw));
                                decompressed[c] = extend16(raw);
                            }
                        }
                    }
                    else if (vl == 2u)
                    {
                        if (components == 1)
                        {
                            const uint32_t scalar = extend8(srcVec[0]);
                            decompressed[0] = scalar;
                            decompressed[1] = scalar;
                            decompressed[2] = scalar;
                            decompressed[3] = scalar;
                        }
                        else
                        {
                            const uint32_t limit = (components > 4) ? 4u : static_cast<uint32_t>(components);
                            for (uint32_t c = 0; c < limit; ++c)
                            {
                                decompressed[c] = extend8(srcVec[c]);
                            }
                        }
                    }
                    else if (vl == 3u && vn == 3u)
                    {
                        // V4-5: packed color-like format in a single 16-bit value.
                        uint16_t packed = 0;
                        std::memcpy(&packed, srcVec, sizeof(packed));
                        decompressed[0] = packed & 0x1Fu;
                        decompressed[1] = (packed >> 5) & 0x1Fu;
                        decompressed[2] = (packed >> 10) & 0x1Fu;
                        decompressed[3] = (packed >> 15) & 0x01u;
                    }
                    else
                    {
                        handledFormat = false;
                    }

                    // Unknown compressed format fallback: preserve legacy raw-copy behavior.
                    if (!handledFormat && decoded && !maskEnable && (vif1_regs.mode == 0u || vif1_regs.mode == 3u))
                    {
                        uint32_t copyBytes = (bytesPerVector < 16u) ? bytesPerVector : 16u;
                        std::memcpy(m_vu1Data + destOff, srcVec, copyBytes);
                        continue;
                    }

                    const bool canAdd = (vl != 3u || vn != 3u);
                    const uint32_t mode = vif1_regs.mode & 3u;
                    const uint32_t colIdx = (cyclePos > 3u) ? 3u : cyclePos;
                    const uint32_t maskCycle = (cyclePos > 3u) ? 3u : cyclePos;

                    for (uint32_t field = 0u; field < 4u; ++field)
                    {
                        uint32_t maskSpec = 0u;
                        if (maskEnable)
                        {
                            const uint32_t shift = ((maskCycle * 4u) + field) * 2u;
                            maskSpec = (vif1_regs.mask >> shift) & 0x3u;
                        }

                        // In fill-write cycles with suspended source reads, treat raw-data selections as row-fill.
                        if (!decoded && maskSpec == 0u)
                            maskSpec = 1u;

                        uint32_t writeVal = lanes[field];
                        if (maskSpec == 0u)
                        {
                            if (handledFormat)
                            {
                                writeVal = decompressed[field];
                                if (canAdd && (mode == 1u || mode == 2u))
                                {
                                    writeVal = writeVal + vif1_regs.row[field];
                                    if (mode == 2u)
                                        vif1_regs.row[field] = writeVal;
                                }
                            }
                        }
                        else if (maskSpec == 1u)
                        {
                            writeVal = vif1_regs.row[field];
                        }
                        else if (maskSpec == 2u)
                        {
                            writeVal = vif1_regs.col[colIdx];
                        }
                        else
                        {
                            continue; // write-protect
                        }

                        lanes[field] = writeVal;
                    }

                    std::memcpy(m_vu1Data + destOff, lanes, sizeof(lanes));
                }
            }
            pos += totalBytes;

            if (pos > sizeBytes)
                break;
            continue;
        }
        else
        {
            continue;
        }
    }
    if (pos < sizeBytes)
    {
        stream.pending.assign(data + pos, data + sizeBytes);
        stream.pendingOrigins=reo_palette_origin::slice(origins,pos,sizeBytes-pos);
        stream.pendingParentOrigins=reo_parent_natural::parserSlice(m_rdram,parentOrigins,pos,sizeBytes-pos);
        stream.pendingCode = vif1_regs.code;
        capture.retainedBytes = static_cast<uint32_t>(stream.pending.size());
    }
}
