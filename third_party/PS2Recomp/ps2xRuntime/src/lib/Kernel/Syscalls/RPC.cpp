#include <chrono>
#include "../../cri_pcm_retire.h"
#include "../../vblank_music_diag.h"
#include "Common.h"
#include "RPC.h"
#include "Helpers/CriAudio.h"
#include "Helpers/ReoSoundBanks.h"
#include <deque>
#include <unordered_set>

namespace ps2_syscalls
{
    namespace
    {
        constexpr uint32_t kSoundDriverStatusSize = 0x42u;
        constexpr uint32_t kSoundDriverSeInfoOffset = 0x00u;
        constexpr uint32_t kSoundDriverMidiInfoOffset = 0x0Cu;
        constexpr uint32_t kSoundDriverMidiSumOffset = 0x1Eu;
        constexpr uint32_t kSoundDriverSeSumOffset = 0x26u;
        constexpr uint32_t kSoundDriverAddrTableEntries = 16u;
        constexpr uint32_t kSoundDriverHdRegionSize = 0x4000u;
        constexpr uint32_t kSoundDriverSqRegionSize = 0x18000u;
        constexpr uint32_t kSoundDriverDataRegionSize = 0x40000u;
        constexpr uint32_t kSoundDriverStatusAlignment = 0x100u;
        constexpr uint32_t kSoundDriverAddrTableAlignment = 0x100u;
        constexpr uint32_t kSoundDriverStorageAlignment = 0x1000u;
        // Sound RPC addresses belong to the IOP, not the EE executable/heap.
        uint8_t *g_soundDriverIopRam = nullptr;
        constexpr uint32_t kSoundDriverGuestPoolBase = 0x00120000u;
        constexpr uint32_t kSoundDriverGuestPoolLimit = 0x00200000u;

        struct SjxReply { uint32_t flags, record, pointer, length; };
        struct PcmPending { uint32_t ring; uint64_t endByte; SjxReply reply; uint32_t consumedPrefix=0; bool replied=false; };
        // IOP-side PCM buffering per ring. The IOP returns an EE SJX chunk WHOLE once that chunk fits in its own
        // buffer (it has copied it), not only after the chunk finished playing. With return-after-playback a stream
        // whose EE ring locks into whole 16 KiB transfers is single-buffered: every 166 ms cycle waits ~40 ms for
        // return -> server tick -> decode -> push, and the late-skip drops that time (measured 2026-10-19: ~11.5k of
        // 48k frames/s on the restarted room music and the room-cutscene voice). 0x6000 = one 16 KiB transfer plus
        // ~85 ms of lead, enough for that refill latency. Chunks stay whole and in order (no 13EE68 fragmentation).
        constexpr uint64_t kIopPcmBufferBytes=0x6000u;
        std::deque<PcmPending> g_pcmPending;
        std::deque<SjxReply> g_sjxReplies;
        std::unordered_set<uint32_t> g_pcmRings;

        uint32_t resolveRnaRing(uint32_t handle) {
            if (g_dtx_sjrmt_by_handle.count(handle)) return handle;
            const auto sjx=g_dtx_sjx_by_handle.find(handle);
            return sjx==g_dtx_sjx_by_handle.end()?0u:sjx->second.dstSjHandle;
        }
        // Stop handling: drain only if the game has already been given back every chunk on this voice's rings
        // (it stopped because it saw the line finish). Otherwise discard: it is cutting audio deliberately.
        // REO_RNA_STOP_LOG=1 records the facts distinguishing natural ends from cuts.
        void logRnaStart(const DtxPs2RnaState& rna,uint32_t cmd) {
            static const bool log=[]{const char* v=std::getenv("REO_RNA_STOP_LOG");return v&&*v=='1';}();
            if(!log)return;
            const uint32_t r0=resolveRnaRing(rna.sjHandle0),r1=resolveRnaRing(rna.sjHandle1);
            const auto ns=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
            std::fprintf(stderr,"[RNA-START] ms=%lld voice=%x cmd=%u wasPlaying=%u queuedL=%zu queuedR=%zu nch=%u\n",(long long)ns,rna.handle,cmd,
                rna.playEnabled?1u:0u,ps2_cri_audio::queuedSamples(r0),ps2_cri_audio::queuedSamples(r1),rna.channelCount);
        }
        void discardUnlessNaturalEnd(const DtxPs2RnaState& rna,uint32_t cmd,uint32_t arg) {
            const uint32_t r0=resolveRnaRing(rna.sjHandle0),r1=resolveRnaRing(rna.sjHandle1);
            uint32_t unreturned=0,pending=0;uint64_t unreturnedBytes=0;
            for(const auto& p:g_pcmPending)if(p.ring==r0||p.ring==r1){++pending;if(!p.replied){++unreturned;unreturnedBytes+=p.reply.length;}}
            static const bool log=[]{const char* v=std::getenv("REO_RNA_STOP_LOG");return v&&*v=='1';}();
            if(log){const auto ns=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
                std::fprintf(stderr,"[RNA-STOP] ms=%lld voice=%x cmd=%u arg=%u wasPlaying=%u rings=%x/%x pending=%u unreturned=%u unreturnedBytes=%llu queuedL=%zu queuedR=%zu nch=%u\n",
                    (long long)ns,rna.handle,cmd,arg,rna.playEnabled?1u:0u,r0,r1,pending,unreturned,(unsigned long long)unreturnedBytes,
                    ps2_cri_audio::queuedSamples(r0),ps2_cri_audio::queuedSamples(r1),rna.channelCount);}
            // Host playback runs behind the guest by the queued PCM (ring preload plus device
            // buffering), so a line's natural end can arrive with a few chunks still unreturned.
            // Treat only a long remainder as an intentional cut; let short speech tails finish.
            const size_t queued=std::max(ps2_cri_audio::queuedSamples(r0),r1?ps2_cri_audio::queuedSamples(r1):size_t(0));
            const uint32_t freq=rna.sampleFreq?rna.sampleFreq:48000u;
            const bool shortTail=queued<=size_t(freq)*3u/2u;
            if (unreturned && !shortTail) {
                // The guest stopped well before the producer finished: this is a cut,
                // not an accepted natural tail. Cancel any previous drain too.
                ps2_cri_audio::release(rna.handle);
                if (r0) ps2_cri_audio::discard(r0);
                if (r1 && r1 != r0) ps2_cri_audio::discard(r1);
            } else {
                // The guest may see completion ahead of device playback. Keep
                // these accepted samples so the end of spoken dialogue survives.
                ps2_cri_audio::drain(rna.handle);
            }
        }
        void configurePcmVoice(const DtxPs2RnaState& rna) {
            ps2_cri_audio::configure(rna.handle,resolveRnaRing(rna.sjHandle0),resolveRnaRing(rna.sjHandle1),
                rna.channelCount,rna.sampleFreq,rna.volume,rna.playEnabled);
        }
        void resetDtxRpcStateUnlocked()
        {
            ps2_cri_audio::reset();
            g_pcmPending.clear();g_sjxReplies.clear();g_pcmRings.clear();
            g_dtx_remote_by_id.clear();
            g_dtx_transfer_by_id.clear();
            g_dtx_sjx_by_handle.clear();
            g_dtx_ps2rna_by_handle.clear();
            g_dtx_sjrmt_by_handle.clear();
            g_dtx_next_urpc_obj = g_dtxCompatLayout.urpcObjBase;
        }

        bool readGuestU16(const uint8_t *rdram, uint32_t addr, uint16_t &out)
        {
            const uint8_t *ptr = getConstMemPtr(rdram, addr);
            if (!ptr)
            {
                out = 0u;
                return false;
            }
            std::memcpy(&out, ptr, sizeof(out));
            return true;
        }

        bool readGuestS16(const uint8_t *rdram, uint32_t addr, int16_t &out)
        {
            const uint8_t *ptr = getConstMemPtr(rdram, addr);
            if (!ptr)
            {
                out = 0;
                return false;
            }
            std::memcpy(&out, ptr, sizeof(out));
            return true;
        }

        bool writeGuestU16(uint8_t *rdram, uint32_t addr, uint16_t value)
        {
            uint8_t *ptr = getMemPtr(rdram, addr);
            if (!ptr)
            {
                return false;
            }
            std::memcpy(ptr, &value, sizeof(value));
            return true;
        }

        bool writeGuestS16(uint8_t *rdram, uint32_t addr, int16_t value)
        {
            uint8_t *ptr = getMemPtr(rdram, addr);
            if (!ptr)
            {
                return false;
            }
            std::memcpy(ptr, &value, sizeof(value));
            return true;
        }

        bool readGuestU32(const uint8_t *rdram, uint32_t addr, uint32_t &out)
        {
            const uint8_t *ptr = getConstMemPtr(rdram, addr);
            if (!ptr)
            {
                out = 0u;
                return false;
            }
            std::memcpy(&out, ptr, sizeof(out));
            return true;
        }

        bool writeGuestU32(uint8_t *rdram, uint32_t addr, uint32_t value)
        {
            uint8_t *ptr = getMemPtr(rdram, addr);
            if (!ptr)
            {
                return false;
            }
            std::memcpy(ptr, &value, sizeof(value));
            return true;
        }

        bool normalizeGuestLinearAddr(uint32_t addr, uint32_t &out)
        {
            uint32_t offset = 0u;
            bool scratch = false;
            if (!ps2ResolveGuestPointer(addr, offset, scratch) || scratch)
            {
                out = 0u;
                return false;
            }
            out = offset;
            return true;
        }

        bool hasAnyNonZero(const uint8_t *ptr, size_t bytes)
        {
            if (!ptr)
            {
                return false;
            }
            for (size_t i = 0; i < bytes; ++i)
            {
                if (ptr[i] != 0u)
                {
                    return true;
                }
            }
            return false;
        }

        uint32_t alignUp(uint32_t value, uint32_t alignment)
        {
            if (alignment == 0u)
            {
                return value;
            }
            return (value + (alignment - 1u)) & ~(alignment - 1u);
        }

        void resetSoundDriverRpcStateUnlocked()
        {
            const PS2SoundDriverCompatLayout compat = g_soundDriverCompatLayout;
            ps2_reo_sound::reset();
            g_soundDriverRpcState = {};
            g_soundDriverIopRam = nullptr;
            g_soundDriverCompatLayout = compat;
        }

        void adoptSoundDriverRuntimeUnlocked(PS2Runtime *runtime)
        {
            const uintptr_t runtimeCookie = reinterpret_cast<uintptr_t>(runtime);
            if (g_soundDriverRpcState.ownerRuntime != runtimeCookie)
            {
                resetSoundDriverRpcStateUnlocked();
                g_soundDriverRpcState.ownerRuntime = runtimeCookie;
            }
        }

        bool checkSoundDriverMemoryUnlocked(uint8_t *rdram, PS2Runtime *runtime)
        {
            if (!rdram || !runtime)
            {
                return false;
            }

            adoptSoundDriverRuntimeUnlocked(runtime);
            g_soundDriverIopRam = runtime->memory().getIOPRAM();
            if (!g_soundDriverIopRam)
            {
                return false;
            }

            if (g_soundDriverRpcState.statusAddr == 0u)
            {
                const uint32_t statusAddr = alignUp(kSoundDriverGuestPoolBase, kSoundDriverStatusAlignment);
                const uint32_t addrTableAddr =
                    alignUp(statusAddr + kSoundDriverStatusSize, kSoundDriverAddrTableAlignment);
                const uint32_t hdBaseAddr =
                    alignUp(addrTableAddr + (kSoundDriverAddrTableEntries * sizeof(uint32_t)), kSoundDriverStorageAlignment);
                const uint32_t sqBaseAddr = alignUp(hdBaseAddr + kSoundDriverHdRegionSize, kSoundDriverStorageAlignment);
                const uint32_t dataBaseAddr = alignUp(sqBaseAddr + kSoundDriverSqRegionSize, kSoundDriverStorageAlignment);
                const uint32_t storageEnd = dataBaseAddr + kSoundDriverDataRegionSize;
                if (storageEnd > kSoundDriverGuestPoolLimit)
                {
                    return false;
                }

                g_soundDriverRpcState.statusAddr = statusAddr;
                g_soundDriverRpcState.addrTableAddr = addrTableAddr;
                g_soundDriverRpcState.hdBaseAddr = hdBaseAddr;
                g_soundDriverRpcState.sqBaseAddr = sqBaseAddr;
                g_soundDriverRpcState.dataBaseAddr = dataBaseAddr;
                g_soundDriverRpcState.storageBaseAddr = hdBaseAddr;
                g_soundDriverRpcState.storageSize =
                    (dataBaseAddr + kSoundDriverDataRegionSize) - hdBaseAddr;
            }

            if (g_soundDriverRpcState.statusAddr == 0u ||
                g_soundDriverRpcState.addrTableAddr == 0u ||
                g_soundDriverRpcState.storageBaseAddr == 0u)
            {
                return false;
            }

            if (!g_soundDriverRpcState.initialized)
            {
                rpcZeroRdram(g_soundDriverIopRam, g_soundDriverRpcState.statusAddr, kSoundDriverStatusSize);
                rpcZeroRdram(g_soundDriverIopRam,
                             g_soundDriverRpcState.addrTableAddr,
                             kSoundDriverAddrTableEntries * sizeof(uint32_t));
                rpcZeroRdram(g_soundDriverIopRam, g_soundDriverRpcState.storageBaseAddr, g_soundDriverRpcState.storageSize);
                (void)writeGuestU32(g_soundDriverIopRam, g_soundDriverRpcState.addrTableAddr + (0u * sizeof(uint32_t)), g_soundDriverRpcState.hdBaseAddr);
                (void)writeGuestU32(g_soundDriverIopRam, g_soundDriverRpcState.addrTableAddr + (1u * sizeof(uint32_t)), g_soundDriverRpcState.sqBaseAddr);
                (void)writeGuestU32(g_soundDriverIopRam, g_soundDriverRpcState.addrTableAddr + (2u * sizeof(uint32_t)), g_soundDriverRpcState.dataBaseAddr);
                g_soundDriverRpcState.initialized = true;
            }

            return true;
        }

        int16_t soundDriverCheckValue(const uint8_t *rdram, uint32_t primaryBase, uint32_t fallbackBase, uint32_t index, uint32_t count)
        {
            if (index >= count)
            {
                return 0;
            }

            int16_t value = 0;
            if (readGuestS16(rdram, primaryBase + (index * sizeof(int16_t)), value) && value != 0)
            {
                return value;
            }

            (void)readGuestS16(rdram, fallbackBase + (index * sizeof(int16_t)), value);
            return value;
        }

        bool selectSoundDriverCompatChecks(const uint8_t *rdram, uint32_t &seBase, uint32_t &midiBase)
        {
            const PS2SoundDriverCompatLayout &compat = g_soundDriverCompatLayout;
            if (!compat.hasChecksumTables())
            {
                return false;
            }

            seBase = compat.primarySeCheckAddr;
            midiBase = compat.primaryMidiCheckAddr;

            const uint8_t *selectedSe = getConstMemPtr(rdram, seBase);
            const uint8_t *selectedMidi = getConstMemPtr(rdram, midiBase);
            const bool primaryLooksLive =
                hasAnyNonZero(selectedSe, 5u * sizeof(int16_t)) ||
                hasAnyNonZero(selectedMidi, 4u * sizeof(int16_t));

            if ((!selectedSe || !selectedMidi) || !primaryLooksLive)
            {
                const uint8_t *fallbackSe = getConstMemPtr(rdram, compat.fallbackSeCheckAddr);
                const uint8_t *fallbackMidi = getConstMemPtr(rdram, compat.fallbackMidiCheckAddr);
                const bool fallbackLooksLive =
                    hasAnyNonZero(fallbackSe, 5u * sizeof(int16_t)) ||
                    hasAnyNonZero(fallbackMidi, 4u * sizeof(int16_t));
                if (fallbackLooksLive)
                {
                    seBase = compat.fallbackSeCheckAddr;
                    midiBase = compat.fallbackMidiCheckAddr;
                    return true;
                }
            }

            return selectedSe != nullptr && selectedMidi != nullptr;
        }

        void backfillSoundDriverStatusFromCompatUnlocked(uint8_t *rdram)
        {
            if (!rdram || g_soundDriverRpcState.statusAddr == 0u || !g_soundDriverCompatLayout.hasChecksumTables())
            {
                return;
            }

            uint32_t seBase = 0u;
            uint32_t midiBase = 0u;
            if (!selectSoundDriverCompatChecks(rdram, seBase, midiBase))
            {
                return;
            }

            const uint8_t *selectedSe = getConstMemPtr(rdram, seBase);
            const uint8_t *selectedMidi = getConstMemPtr(rdram, midiBase);
            uint8_t *status = getMemPtr(g_soundDriverIopRam, g_soundDriverRpcState.statusAddr);
            if (!selectedSe || !selectedMidi || !status)
            {
                return;
            }

            auto backfillZeroS16Slots = [&](uint32_t statusOffset, const uint8_t *compatBase, uint32_t slotCount)
            {
                for (uint32_t slot = 0u; slot < slotCount; ++slot)
                {
                    int16_t liveValue = 0;
                    if (!readGuestS16(g_soundDriverIopRam,
                                      g_soundDriverRpcState.statusAddr + statusOffset + (slot * sizeof(int16_t)),
                                      liveValue))
                    {
                        continue;
                    }

                    if (liveValue != 0)
                    {
                        continue;
                    }

                    int16_t compatValue = 0;
                    std::memcpy(&compatValue, compatBase + (slot * sizeof(int16_t)), sizeof(compatValue));
                    if (compatValue == 0)
                    {
                        continue;
                    }

                    (void)writeGuestS16(g_soundDriverIopRam,
                                        g_soundDriverRpcState.statusAddr + statusOffset + (slot * sizeof(int16_t)),
                                        compatValue);
                }
            };

            backfillZeroS16Slots(kSoundDriverSeSumOffset, selectedSe, 5u);
            backfillZeroS16Slots(kSoundDriverMidiSumOffset, selectedMidi, 4u);
        }

        // Bounded local captures are opt-in; this observer does not alter driver state.
        void logOriginalSoundCommands(const uint8_t *rdram, const uint8_t *packet, uint32_t size)
        {
            static const bool enabled = std::getenv("REO_SOUND_LOG") != nullptr;
            static uint32_t packets = 0, banks = 0;
            if (!enabled || !size || packet[0] == 0xFFu || packets >= 512u) return;
            const uint32_t index = packets++;
            std::fprintf(stderr, "[REO-SOUND] packet=%u size=%u bytes=", index, size);
            for (uint32_t i = 0; i < std::min(size, 96u); ++i) std::fprintf(stderr, "%02x", packet[i]);
            std::fprintf(stderr, "%s\n", size > 96u ? "..." : "");
            char name[80];
            std::snprintf(name, sizeof(name), "sound-packet-%03u.bin", index);
            if (FILE *f = std::fopen(name, "wb")) {
                std::fwrite(packet, 1, std::min(size, 8192u), f);
                std::fclose(f);
            }
            for (uint32_t offset = 0; offset < size && packet[offset] != 0xFFu;) {
                const uint8_t op = packet[offset];
                uint32_t length = 0;
                if ((op & 0xF0u) == 0) length = op == 8u ? 4u :
                    5u + ((op & 1u) ? 1u : 0u) + ((op & 2u) ? 1u : 0u) + ((op & 4u) ? 2u : 0u);
                else if (op == 0x28u || op == 0x40u || op == 0x43u) length = 1;
                else if (op == 0x29u || op == 0x4Bu) length = 3;
                else if (op == 0x41u || op == 0x42u || (op >= 0x47u && op <= 0x4Au)) length = 2;
                else if (op == 0x44u) length = 6;
                else if (op == 0x45u || op == 0x4Cu) length = 4;
                else if (op == 0x4Du || op == 0x4Eu) length = 21;
                if (!length || length > size - offset) {
                    std::fprintf(stderr, "[REO-SOUND] stop offset=%u op=%02x remaining=%u\n", offset, op, size - offset);
                    break;
                }
                const uint8_t *cmd = packet + offset;
                if ((op == 0x4Du || op == 0x4Eu) && banks < 64u) {
                    const uint32_t bank = banks++;
                    std::fprintf(stderr, "[REO-SOUND] bank=%u op=%02x loadId=%u", bank, op, (cmd[1] << 8) | cmd[2]);
                    for (uint32_t part = 0; part < 3u; ++part) {
                        const uint8_t *p = cmd + 3u + part * 6u;
                        const uint32_t addr = (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) |
                                              (uint32_t(p[2]) << 8) | (p[3] & 0xF0u);
                        const uint32_t bytes = (uint32_t(p[3] & 15u) << 20) | (uint32_t(p[4]) << 12) |
                                               (uint32_t(p[5]) << 4);
                        const uint32_t physical = addr & 0x01FFFFFFu;
                        std::fprintf(stderr, " %s=%08x/%u", part == 0 ? "HD" : part == 1 ? "BD" : "TQ", addr, bytes);
                        if (bytes && bytes <= 2u * 1024u * 1024u && physical < 32u * 1024u * 1024u &&
                            bytes <= 32u * 1024u * 1024u - physical) {
                            std::snprintf(name, sizeof(name), "sound-bank-%02u-%s.bin", bank,
                                          part == 0 ? "hd" : part == 1 ? "bd" : "tq");
                            if (FILE *f = std::fopen(name, "wb")) {
                                std::fwrite(rdram + physical, 1, bytes, f);
                                std::fclose(f);
                            }
                        }
                    }
                    std::fprintf(stderr, "\n");
                }
                offset += length;
            }
        }

        void handleSoundDriverCommandBuffer(uint8_t *rdram, PS2Runtime *runtime, uint32_t sendBuf, uint32_t sendSize)
        {
            if (!rdram || !runtime || !sendBuf || sendSize == 0u)
            {
                return;
            }

            std::lock_guard<std::mutex> lock(g_rpc_mutex);
            if (!checkSoundDriverMemoryUnlocked(rdram, runtime))
            {
                return;
            }

            const uint8_t *packet = getConstMemPtr(rdram, sendBuf);
            if (!packet)
            {
                return;
            }

            const uint32_t physicalSend = sendBuf & 0x01FFFFFFu;
            if (sendSize > 32u * 1024u * 1024u - physicalSend) return;
            logOriginalSoundCommands(rdram, packet, sendSize);

            ps2_cri_audio::ensureHostOutput();
            (void)ps2_reo_sound::submitPacket(rdram, 32u * 1024u * 1024u, packet, sendSize);
        }

        bool handleSoundDriverRpcServiceImpl(uint8_t *rdram, PS2Runtime *runtime,
                                             uint32_t sid, uint32_t rpcNum,
                                             uint32_t sendBuf, uint32_t sendSize,
                                             uint32_t recvBuf, uint32_t recvSize,
                                             uint32_t &resultPtr,
                                             bool &signalNowaitCompletion)
        {
            resultPtr = 0u;
            signalNowaitCompletion = false;

            if (!runtime || !rdram)
            {
                return false;
            }

            if (sid == IOP_SID_SNDDRV_COMMAND && rpcNum == IOP_RPC_SNDDRV_SUBMIT)
            {
                handleSoundDriverCommandBuffer(rdram, runtime, sendBuf, sendSize);
                return true;
            }

            // Original TsndPutFunc 0x279C masks RPC function to its low byte;
            // bit 31 requests the blocking form. Bank copies complete here.
            const uint32_t soundQuery = rpcNum & 0xFFu;
            if (sid == IOP_SID_SNDDRV_STATE &&
                (soundQuery == 4u || soundQuery == 6u || soundQuery == 0x0Cu))
            {
                uint32_t input = 0u, words[2] = {};
                if (sendBuf && sendSize >= 4u) (void)readGuestU32(rdram, sendBuf, input);
                if (soundQuery == 0x0Cu) words[0] = ps2_reo_sound::pendingLoads();
                else if (soundQuery == 6u) words[0] = ps2_reo_sound::portState(input, words[1]);
                else words[0] = ps2_reo_sound::seState((input >> 16) & 127u, (input >> 8) & 127u, input & 127u);
                if (recvBuf && recvSize >= 4u)
                {
                    (void)writeGuestU32(rdram, recvBuf, words[0]);
                    if (recvSize >= 8u) (void)writeGuestU32(rdram, recvBuf + 4u, words[1]);
                    resultPtr = recvBuf;
                }
                signalNowaitCompletion = true;
                return true;
            }

            if (sid == IOP_SID_SNDDRV_STATE &&
                (rpcNum == IOP_RPC_SNDDRV_GET_STATUS_ADDR || rpcNum == IOP_RPC_SNDDRV_GET_ADDR_TABLE))
            {
                uint32_t responseWord = 0u;
                {
                    std::lock_guard<std::mutex> lock(g_rpc_mutex);
                    if (!checkSoundDriverMemoryUnlocked(rdram, runtime))
                    {
                        return false;
                    }
                    responseWord =
                        (rpcNum == IOP_RPC_SNDDRV_GET_STATUS_ADDR) ? g_soundDriverRpcState.statusAddr
                                                                   : g_soundDriverRpcState.addrTableAddr;
                }

                if (recvBuf && recvSize >= sizeof(uint32_t))
                {
                    (void)writeGuestU32(rdram, recvBuf, responseWord);
                    if (recvSize > sizeof(uint32_t))
                    {
                        rpcZeroRdram(rdram, recvBuf + sizeof(uint32_t), recvSize - sizeof(uint32_t));
                    }
                    resultPtr = recvBuf;
                }

                signalNowaitCompletion = true;
                return true;
            }

            return false;
        }

    } // namespace

    bool handleSoundDriverRpcService(uint8_t *rdram, PS2Runtime *runtime,
                                     uint32_t sid, uint32_t rpcNum,
                                     uint32_t sendBuf, uint32_t sendSize,
                                     uint32_t recvBuf, uint32_t recvSize,
                                     uint32_t &resultPtr,
                                     bool &signalNowaitCompletion)
    {
        return handleSoundDriverRpcServiceImpl(rdram, runtime,
                                               sid, rpcNum,
                                               sendBuf, sendSize,
                                               recvBuf, recvSize,
                                               resultPtr,
                                               signalNowaitCompletion);
    }

    namespace
    {

        bool signalRpcCompletionSema(uint32_t semaId)
        {
            if (semaId == 0u || semaId > 0xFFFFu)
            {
                return false;
            }

            auto sema = lookupSemaInfo(static_cast<int>(semaId));
            if (!sema)
            {
                return false;
            }

            bool signaled = false;
            {
                std::lock_guard<std::mutex> lock(sema->m);
                if (!sema->deleted && sema->count < sema->maxCount)
                {
                    sema->count++;
                    signaled = true;
                }
            }

            if (signaled)
            {
                sema->cv.notify_one();
            }
            return signaled;
        }

        const char *dtxUrpcCommandName(uint32_t command)
        {
            switch (command)
            {
            case 0u:
                return "SJX_CREATE";
            case 1u:
                return "SJX_DESTROY";
            case 2u:
                return "SJX_RESET";
            case 3u:
                return "SJX_REINIT";
            case 8u:
                return "PS2RNA_CREATE";
            case 9u:
                return "PS2RNA_DESTROY";
            case 10u:
                return "PS2RNA_REINIT";
            case 32u:
                return "SJRMT_RBF_CREATE";
            case 33u:
                return "SJRMT_MEM_CREATE";
            case 34u:
                return "SJRMT_UNI_CREATE";
            case 35u:
                return "SJRMT_DESTROY";
            case 36u:
                return "SJRMT_GET_UUID";
            case 37u:
                return "SJRMT_RESET";
            case 38u:
                return "SJRMT_GET_CHUNK";
            case 39u:
                return "SJRMT_UNGET_CHUNK";
            case 40u:
                return "SJRMT_PUT_CHUNK";
            case 41u:
                return "SJRMT_GET_NUM_DATA";
            case 42u:
                return "SJRMT_IS_GET_CHUNK";
            case 43u:
                return "SJRMT_INIT";
            case 44u:
                return "SJRMT_FINISH";
            default:
                return "UNKNOWN";
            }
        }

        const char *dtxStreamName(uint32_t streamId)
        {
            switch (streamId)
            {
            case 0u:
                return "room";
            case 1u:
                return "data";
            default:
                return "other";
            }
        }

        bool dtxMatchesTransfer(const DtxTransferState &state, uint32_t srcAddr, uint32_t dstAddr, uint32_t sizeBytes)
        {
            (void)dstAddr;
            return state.eeWorkAddr != 0u &&
                   state.wkSize >= 64u &&
                   state.eeWorkAddr == srcAddr &&
                   state.wkSize == sizeBytes;
        }

        bool dtxCopyBytes(uint8_t *rdram, uint32_t dstAddr, uint32_t srcAddr, uint32_t len)
        {
            for (uint32_t i = 0; i < len; ++i)
            {
                const uint8_t *src = getConstMemPtr(rdram, srcAddr + i);
                uint8_t *dst = getMemPtr(rdram, dstAddr + i);
                if (!src || !dst)
                {
                    return false;
                }
                *dst = *src;
            }
            return true;
        }

        void collectSjxReplies(uint8_t* rdram,const DtxTransferState& transfer) {
            std::lock_guard<std::mutex> lock(g_dtx_rpc_mutex);
            ps2_vblank_music_diag::note(ps2_vblank_music_diag::Kind::SjxPoll,transfer.eeWorkAddr,g_pcmPending.size(),g_sjxReplies.size());
            for(auto i=g_pcmPending.begin();i!=g_pcmPending.end();) {
                const auto diagnosticConsumed=ps2_cri_audio::consumed(i->ring);
                if(!i->replied && diagnosticConsumed+kIopPcmBufferBytes>=i->endByte) {
                    g_sjxReplies.push_back(i->reply);i->replied=true; // whole original chunk, FIFO per ring
                }
                const auto slice=ps2_cri_pcm_retire::plan(i->endByte,i->reply.length,i->consumedPrefix,diagnosticConsumed);
                if(!slice.valid || !slice.length) { ++i;continue; }
                // Playback credit may advance by a prefix, but SJX transfers
                // retain the original chunk identity. Returning prefixes as new
                // EE chunks fragments the guest free list: PS2RNA's drain then
                // receives e.g.448 bytes instead of its complete16KiB buffer and
                // enters the assertion at13EE68. Never manufacture early space.
                if(uint64_t(i->reply.pointer)+slice.offset+slice.length>UINT32_MAX) { ++i;continue; }
                SjxReply partial=i->reply;
                partial.pointer+=slice.offset;partial.length=slice.length;
                ps2_vblank_music_diag::note(ps2_vblank_music_diag::Kind::PcmRetire,i->ring,partial.length,slice.endByte,diagnosticConsumed);
                auto ring=g_dtx_sjrmt_by_handle.find(i->ring);
                if(ring!=g_dtx_sjrmt_by_handle.end()) {
                    auto& state=ring->second;
                    state.dataBytes-=std::min(state.dataBytes,partial.length);
                    state.roomBytes=0x4000u-std::min(0x4000u,state.dataBytes);
                }
                i->consumedPrefix=slice.totalReturned;
                if(slice.complete){if(!i->replied)g_sjxReplies.push_back(i->reply);i=g_pcmPending.erase(i);}else ++i;
            }
            const uint32_t count=std::min<uint32_t>(static_cast<uint32_t>(g_sjxReplies.size()),
                std::min(128u,transfer.wkSize>80u?(transfer.wkSize-80u)/16u:0u));
            for(uint32_t n=0;n<count;++n) {
                const auto reply=g_sjxReplies.front();g_sjxReplies.pop_front();
                std::memcpy(getMemPtr(rdram,transfer.eeWorkAddr+16u+n*16u),&reply,sizeof(reply));
            }
            writeGuestU32(rdram,transfer.eeWorkAddr,count);
            ps2_vblank_music_diag::note(ps2_vblank_music_diag::Kind::SjxPublished,transfer.eeWorkAddr,count,g_pcmPending.size(),g_sjxReplies.size());
        }

        std::atomic<uint64_t> g_dbgRnaConsumedBytes{0}; // [perf] PCM bytes "played" by PS2RNA
        void dtxAppendToSjrmtData(uint8_t *rdram, DtxSjrmtState &state, uint32_t srcDataAddr, uint32_t requestedLen)
        {
            if (!rdram)
            {
                return;
            }

            const uint32_t cap = (state.wkSize == 0u) ? 0x4000u : state.wkSize;
            if (cap == 0u || state.wkAddr == 0u || state.roomBytes == 0u || requestedLen == 0u)
            {
                return;
            }

            if (std::getenv("REO_DTX_DUMP")) {
                static unsigned dumps = 0;
                if (dumps++ < 8) {
                    const uint8_t* bytes = getConstMemPtr(rdram, srcDataAddr);
                    if (bytes) {
                        std::fprintf(stderr, "[SJX-format] src=%08x len=%u bytes:", srcDataAddr, requestedLen);
                        for (unsigned i=0;i<std::min(32u,requestedLen);++i) std::fprintf(stderr," %02x",bytes[i]);
                        std::fprintf(stderr,"\n");
                    }
                }
            }
            const uint32_t requestedCopyLen = std::min(requestedLen, state.roomBytes);
            uint32_t copiedLen = 0u;
            for (uint32_t i = 0; i < requestedCopyLen; ++i)
            {
                const uint32_t writeOffset = (state.writePos + i) % cap;
                if (!dtxCopyBytes(rdram, state.wkAddr + writeOffset, srcDataAddr + i, 1u))
                {
                    break;
                }
                ++copiedLen;
            }

            state.writePos = (state.writePos + copiedLen) % cap;
            state.roomBytes -= copiedLen;
            state.dataBytes = std::min(cap, state.dataBytes + copiedLen);
        }

        void dtxConsumeSjrmtDataLocked(DtxSjrmtState &state, uint32_t maxBytes)
        {
            const uint32_t cap = (state.wkSize == 0u) ? 0x4000u : state.wkSize;
            if (cap == 0u || state.dataBytes == 0u)
            {
                return;
            }

            const uint32_t consumed = std::min(std::min(cap, state.dataBytes), maxBytes);
            if (consumed == 0u)
            {
                return;
            }
            g_dbgRnaConsumedBytes.fetch_add(consumed, std::memory_order_relaxed);
            {
                static auto s_last = std::chrono::steady_clock::now();
                static uint64_t s_lastBytes = 0;
                const auto now = std::chrono::steady_clock::now();
                if (now - s_last >= std::chrono::seconds(1))
                {
                    const uint64_t b = g_dbgRnaConsumedBytes.load();
                    std::fprintf(stderr, "[PS2RNA-rate] %llu bytes/s consumed\n",
                                 static_cast<unsigned long long>((b - s_lastBytes) * 1000ull /
                                     static_cast<uint64_t>(std::max<int64_t>(1, std::chrono::duration_cast<std::chrono::milliseconds>(now - s_last).count()))));
                    s_last = now;
                    s_lastBytes = b;
                }
            }
            state.readPos = (state.readPos + consumed) % cap;
            state.dataBytes -= consumed;
            state.roomBytes = std::min(cap, state.roomBytes + consumed);
        }

        // PS2RNA receives decoded planar PCM16; ADX decoding occurs on the EE.
        // Legacy/non-audio SJRMT fixtures use a wall-clock fallback at the PCM rate.
        uint32_t dtxPacedConsumeBudgetBytes(DtxPs2RnaState &rna, uint64_t nowNs)
        {
            const uint32_t sfreq = rna.sampleFreq ? rna.sampleFreq : 48000u;
            const uint32_t ch = rna.channelCount ? rna.channelCount : 2u;
            const uint64_t pcmBytesPerSec = static_cast<uint64_t>(sfreq) * ch * 2u;
            const uint64_t streamBytesPerSec = pcmBytesPerSec;

            uint32_t activeRings = 0u;
            if (rna.sjHandle0 != 0u)
            {
                ++activeRings;
            }
            if (rna.sjHandle1 != 0u)
            {
                ++activeRings;
            }
            if (activeRings == 0u)
            {
                activeRings = 1u;
            }

            uint64_t dt = (rna.lastConsumeNs != 0u) ? (nowNs - rna.lastConsumeNs) : 0u;
            rna.lastConsumeNs = nowNs;
            if (dt > 250000000ull)
            {
                dt = 250000000ull; // cap catch-up bursts after long pauses
            }
            return static_cast<uint32_t>(streamBytesPerSec * dt / (1000000000ull * activeRings));
        }

        void dtxConsumeActivePs2RnaStreamsLocked()
        {
            const uint64_t nowNs = static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(
                    std::chrono::steady_clock::now().time_since_epoch())
                    .count());

            for (auto &entry : g_dtx_ps2rna_by_handle)
            {
                DtxPs2RnaState &rna = entry.second;
                configurePcmVoice(rna);
                if (!rna.playEnabled)
                {
                    rna.lastConsumeNs = nowNs;
                    continue;
                }

                const uint32_t budget = dtxPacedConsumeBudgetBytes(rna, nowNs);

                auto consumeHandle = [&](uint32_t sjHandle)
                {
                    if (sjHandle == 0u)
                    {
                        return;
                    }

                    // PS2RNA names its SJ streams by their SJX handles; the
                    // chunk data lives in the SJRMT ring those SJX transfers
                    // target. Resolve either handle form to the ring.
                    auto it = g_dtx_sjrmt_by_handle.find(sjHandle);
                    if (it == g_dtx_sjrmt_by_handle.end())
                    {
                        auto sjxIt = g_dtx_sjx_by_handle.find(sjHandle);
                        if (sjxIt != g_dtx_sjx_by_handle.end())
                        {
                            it = g_dtx_sjrmt_by_handle.find(sjxIt->second.dstSjHandle);
                        }
                    }
                    if (it == g_dtx_sjrmt_by_handle.end())
                    {
                        static std::atomic<int> s_rnaLinkLogs{0};
                        if (s_rnaLinkLogs.fetch_add(1) < 12)
                        {
                            std::fprintf(stderr, "[PS2RNA-link] no ring for sj=0x%x (rna=0x%x)\n",
                                         sjHandle, rna.handle);
                        }
                        return;
                    }

                    if (!g_pcmRings.count(it->first))
                        dtxConsumeSjrmtDataLocked(it->second, budget);
                };

                static std::atomic<int> s_rnaLogs{0};
                if (s_rnaLogs.fetch_add(1) < 6)
                {
                    auto ringData = [&](uint32_t sjHandle) -> uint32_t {
                        auto it = g_dtx_sjrmt_by_handle.find(sjHandle);
                        if (it == g_dtx_sjrmt_by_handle.end())
                        {
                            auto sjxIt2 = g_dtx_sjx_by_handle.find(sjHandle);
                            if (sjxIt2 != g_dtx_sjx_by_handle.end())
                                it = g_dtx_sjrmt_by_handle.find(sjxIt2->second.dstSjHandle);
                        }
                        return (it == g_dtx_sjrmt_by_handle.end()) ? 0xFFFFFFFFu : it->second.dataBytes;
                    };
                    std::fprintf(stderr, "[PS2RNA] handle=0x%x ch=%u sfreq=%u vol=0x%x sj0=0x%x sj1=0x%x data0=0x%x data1=0x%x\n", rna.handle,
                                 rna.channelCount, rna.sampleFreq, rna.volume, rna.sjHandle0, rna.sjHandle1,
                                 ringData(rna.sjHandle0), ringData(rna.sjHandle1));
                }
                consumeHandle(rna.sjHandle0);
                consumeHandle(rna.sjHandle1);
            }
        }

        void dtxApplySjxPayload(uint8_t *rdram, const DtxTransferState &transfer)
        {
            if (!rdram || transfer.eeWorkAddr == 0u || transfer.wkSize < 64u)
            {
                return;
            }

            uint32_t commandCount = 0u;
            if (!readGuestU32(rdram, transfer.eeWorkAddr, commandCount))
            {
                return;
            }

            commandCount = std::min(commandCount, 128u);
            if (commandCount == 0u)
            {
                return;
            }

            constexpr uint32_t kSjxHeaderSize = 16u;
            constexpr uint32_t kSjxCommandSize = 16u;

            std::lock_guard<std::mutex> lock(g_dtx_rpc_mutex);
            for (uint32_t i = 0; i < commandCount; ++i)
            {
                const uint32_t cmdAddr = transfer.eeWorkAddr + kSjxHeaderSize + (i * kSjxCommandSize);
                uint8_t *cmdPtr = getMemPtr(rdram, cmdAddr);
                if (!cmdPtr)
                {
                    break;
                }

                const uint8_t cmdNo = cmdPtr[0];
                const uint8_t cmdLine = cmdPtr[1];
                uint16_t cmdXid = 0u;
                uint32_t sjxHandle = 0u;
                uint32_t chunkDataAddr = 0u;
                uint32_t chunkLen = 0u;
                std::memcpy(&cmdXid, cmdPtr + 2u, sizeof(cmdXid));
                std::memcpy(&sjxHandle, cmdPtr + 4u, sizeof(sjxHandle));
                std::memcpy(&chunkDataAddr, cmdPtr + 8u, sizeof(chunkDataAddr));
                std::memcpy(&chunkLen, cmdPtr + 12u, sizeof(chunkLen));

                {
                    static std::atomic<int> s_sjxLogs{0};
                    if (s_sjxLogs.fetch_add(1) < 40)
                        std::fprintf(stderr, "[SJX-cmd] cmd=%u line=%u xid=%u sjx=0x%x data=0x%x len=0x%x known=%d\n", cmdNo, cmdLine, cmdXid,
                                     sjxHandle, chunkDataAddr, chunkLen, g_dtx_sjx_by_handle.count(sjxHandle) ? 1 : 0);
                }
                if (cmdNo != 0u || chunkLen == 0u)
                {
                    continue;
                }

                auto sjxIt = g_dtx_sjx_by_handle.find(sjxHandle);
                if (sjxIt == g_dtx_sjx_by_handle.end())
                {
                    continue;
                }

                DtxSjxState &sjx = sjxIt->second;
                if (sjx.xid != 0u && sjx.xid != cmdXid)
                {
                    continue;
                }

                // Resolve the destination ring. The guest names SJ streams by
                // their SJX handles in some calls and by their SJRMT ring
                // handles in others; accept either so the chunk actually lands
                // in a ring (a silent miss here stalls the EE demuxer after its
                // ~8 buffered chunks because the ack rewrite below never runs).
                auto sjrmtIt = g_dtx_sjrmt_by_handle.find(sjx.dstSjHandle);
                if (sjrmtIt == g_dtx_sjrmt_by_handle.end())
                {
                    auto dstSjxIt = g_dtx_sjx_by_handle.find(sjx.dstSjHandle);
                    if (dstSjxIt != g_dtx_sjx_by_handle.end())
                    {
                        sjrmtIt = g_dtx_sjrmt_by_handle.find(dstSjxIt->second.dstSjHandle);
                    }
                }
                if (sjrmtIt == g_dtx_sjrmt_by_handle.end())
                {
                    static std::atomic<int> s_sjxLinkLogs{0};
                    if (s_sjxLinkLogs.fetch_add(1) < 12)
                    {
                        std::fprintf(stderr, "[SJX-link] no SJRMT ring for sjx=0x%x dst=0x%x line=%u\n",
                                     sjxHandle, sjx.dstSjHandle, sjx.line);
                    }
                    continue;
                }

                if (cmdLine != sjx.line)
                {
                    static std::atomic<int> s_sjxLineLogs{0};
                    if (s_sjxLineLogs.fetch_add(1) < 12)
                    {
                        std::fprintf(stderr, "[SJX-line] cmd line=%u != sjx line=%u (sjx=0x%x)\n",
                                     cmdLine, sjx.line, sjxHandle);
                    }
                    continue;
                }

                const SjxReply reply{static_cast<uint32_t>(cmdXid)<<16,
                    sjx.eeObjAddr?sjx.eeObjAddr:sjxHandle,chunkDataAddr,chunkLen};
                bool audioRing=false;
                for(const auto& entry:g_dtx_ps2rna_by_handle) {
                    const auto& rna=entry.second;
                    audioRing|=resolveRnaRing(rna.sjHandle0)==sjrmtIt->first ||
                               resolveRnaRing(rna.sjHandle1)==sjrmtIt->first;
                }
                uint32_t recordAddr=0,sourceAddr=0;
                const bool validRecord=normalizeGuestLinearAddr(sjx.eeObjAddr,recordAddr) &&
                                       recordAddr>=0x10000u && recordAddr<PS2_RAM_SIZE-20u;
                if(audioRing && validRecord) {
                    uint64_t endByte=0;
                    const bool valid=normalizeGuestLinearAddr(chunkDataAddr,sourceAddr) &&
                                     sourceAddr<PS2_RAM_SIZE && chunkLen<=PS2_RAM_SIZE-sourceAddr;
                    if(valid && ps2_cri_audio::queue(sjrmtIt->first,rdram+sourceAddr,chunkLen,endByte)) {
                        g_pcmRings.insert(sjrmtIt->first);
                        g_pcmPending.push_back({sjrmtIt->first,endByte,reply});
                        sjrmtIt->second.dataBytes+=chunkLen;
                        sjrmtIt->second.roomBytes=0x4000u-std::min(0x4000u,sjrmtIt->second.dataBytes);
                    } else {
                        std::fprintf(stderr,"[CRI-AUDIO] rejected chunk src=%08x len=%u\n",chunkDataAddr,chunkLen);
                    }
                } else {
                    dtxAppendToSjrmtData(rdram, sjrmtIt->second, chunkDataAddr, chunkLen);
                    g_sjxReplies.push_back(reply);
                }

                {
                    // REO diagnostic: which ring the chunk landed in and its state.
                    static std::atomic<int> s_sjxRingLogs{0};
                    if (s_sjxRingLogs.fetch_add(1) < 40)
                    {
                        const DtxSjrmtState &ring = sjrmtIt->second;
                        std::fprintf(stderr, "[SJX-ring] sjx=0x%x dst=0x%x wk=0x%x cap=0x%x data=0x%x room=0x%x chunk=0x%x+%x\n",
                                     sjxHandle, sjx.dstSjHandle, ring.wkAddr,
                                     (ring.wkSize ? ring.wkSize : 0x4000u), ring.dataBytes, ring.roomBytes,
                                     chunkDataAddr, chunkLen);
                    }
                }

                // Audio chunks return through collectSjxReplies only when the
                // host playback clock consumed them; never recycle an IOP handle.

            }

            dtxConsumeActivePs2RnaStreamsLocked();
        }

        void dtxApplyPs2RnaPayload(uint8_t *rdram, const DtxTransferState &transfer)
        {
            if (!rdram || transfer.eeWorkAddr == 0u || transfer.wkSize < 64u)
            {
                return;
            }

            uint32_t commandCount = 0u;
            if (!readGuestU32(rdram, transfer.eeWorkAddr, commandCount))
            {
                return;
            }

            commandCount = std::min(commandCount, 128u);
            if (commandCount == 0u)
            {
                return;
            }

            constexpr uint32_t kPs2RnaHeaderSize = 16u;
            constexpr uint32_t kPs2RnaCommandSize = 16u;

            std::lock_guard<std::mutex> lock(g_dtx_rpc_mutex);
            for (uint32_t i = 0; i < commandCount; ++i)
            {
                const uint32_t cmdAddr = transfer.eeWorkAddr + kPs2RnaHeaderSize + (i * kPs2RnaCommandSize);
                const uint8_t *cmdPtr = getConstMemPtr(rdram, cmdAddr);
                if (!cmdPtr)
                {
                    break;
                }

                uint16_t cmdNo = 0u;
                uint32_t rnaHandle = 0u;
                uint32_t arg1 = 0u;
                uint32_t arg2 = 0u;
                std::memcpy(&cmdNo, cmdPtr + 0u, sizeof(cmdNo));
                std::memcpy(&rnaHandle, cmdPtr + 4u, sizeof(rnaHandle));
                std::memcpy(&arg1, cmdPtr + 8u, sizeof(arg1));
                std::memcpy(&arg2, cmdPtr + 12u, sizeof(arg2));
                {
                    static std::atomic<int> s_rnaCmdLogs{0};
                    if (s_rnaCmdLogs.fetch_add(1) < 40)
                        std::fprintf(stderr, "[PS2RNA-cmd] cmd=%u handle=0x%x arg1=0x%x arg2=0x%x known=%d\n", cmdNo, rnaHandle, arg1, arg2,
                                     g_dtx_ps2rna_by_handle.count(rnaHandle) ? 1 : 0);
                }

                auto it = g_dtx_ps2rna_by_handle.find(rnaHandle);
                if (it == g_dtx_ps2rna_by_handle.end())
                {
                    continue;
                }

                DtxPs2RnaState &state = it->second;
                switch (cmdNo)
                {
                case 0u: // IOPRNA_CMD_START
                    logRnaStart(state,0u);
                    state.playEnabled = true;
                    break;
                // STOP / SETPSW(0): PCM the IOP already accepted plays out (CriAudio drains, then stops) instead of being
                // discarded. Chunks are returned once inside the IOP buffer (kIopPcmBufferBytes), so the game's own
                // "line finished" decision can precede actual playback by up to that buffer; discarding here clipped
                // the end of speech ("can anyone he..."). Real hardware's lead is only the SPU DMA buffer.
                // Natural end (every queued chunk already returned to the game) drains; a cut while the game still
                // owns unreturned chunks (pause/skip/track change) discards immediately as before, so no old tail
                // leaks into the next sound on these rings.
                case 1u: // IOPRNA_CMD_STOP
                    discardUnlessNaturalEnd(state,1u,arg1);
                    state.playEnabled = false;
                    break;
                case 2u: // IOPRNA_CMD_SETPSW
                    if(arg1==0u)discardUnlessNaturalEnd(state,2u,arg1);else logRnaStart(state,2u);
                    state.playEnabled = (arg1 != 0u);
                    break;
                case 3u: // IOPRNA_CMD_SETNCH
                    state.channelCount = arg1;
                    break;
                case 4u: // IOPRNA_CMD_SETSFREQ
                    state.sampleFreq = arg1;
                    break;
                case 5u: // IOPRNA_CMD_SETVOL
                    state.volume = arg2;
                    break;
                default:
                    break;
                }
            }

            dtxConsumeActivePs2RnaStreamsLocked();
        }

    } // namespace

    void noteDtxSifDmaTransfer(uint8_t *rdram, uint32_t srcAddr, uint32_t dstAddr, uint32_t sizeBytes)
    {
        if (!rdram || sizeBytes < 64u)
        {
            return;
        }

        uint32_t normalizedSrc = 0u;
        uint32_t normalizedDst = 0u;
        if (!normalizeGuestLinearAddr(srcAddr, normalizedSrc) ||
            !normalizeGuestLinearAddr(dstAddr, normalizedDst))
        {
            return;
        }

        DtxTransferState matched{};
        bool found = false;
        {
            std::lock_guard<std::mutex> lock(g_dtx_rpc_mutex);
            if (!g_dtxCompatLayout.isConfigured())
            {
                return;
            }
            for (const auto &entry : g_dtx_transfer_by_id)
            {
                if (dtxMatchesTransfer(entry.second, normalizedSrc, normalizedDst, sizeBytes))
                {
                    matched = entry.second;
                    found = true;
                    break;
                }
            }
        }

        if (!found)
        {
            static uint32_t dtxMissLogCount = 0u;
            if (dtxMissLogCount < 64u)
            {
                uint32_t knownTransfers = 0u;
                uint32_t sampleDtxId = 0u;
                uint32_t sampleSrc = 0u;
                uint32_t sampleSize = 0u;
                {
                    std::lock_guard<std::mutex> lock(g_dtx_rpc_mutex);
                    knownTransfers = static_cast<uint32_t>(g_dtx_transfer_by_id.size());
                    if (!g_dtx_transfer_by_id.empty())
                    {
                        const auto &sample = *g_dtx_transfer_by_id.begin();
                        sampleDtxId = sample.second.dtxId;
                        sampleSrc = sample.second.eeWorkAddr;
                        sampleSize = sample.second.wkSize;
                    }
                }

                // Log a miss when transfers are registered, or when the table is
                // empty but the transfer is DTX-mailbox-shaped (64-byte multiple,
                // >= 0x80 bytes; the SLUS-20765 mailboxes are 0x880). Without the
                // second case a wiped table made every mailbox DMA a silent no-op.
                const bool dtxShapedWithNoTable = (knownTransfers == 0u) &&
                                                  g_dtxCompatLayout.isConfigured() &&
                                                  (sizeBytes >= 0x80u) &&
                                                  ((sizeBytes & 0x3Fu) == 0u);
                if (knownTransfers != 0u || dtxShapedWithNoTable)
                {
                    RUNTIME_LOG("[sceSifSetDma:DTX_MISS] src=0x" << std::hex << normalizedSrc
                                                                 << " dst=0x" << normalizedDst
                                                                 << " size=0x" << sizeBytes
                                                                 << " known=" << std::dec << knownTransfers
                                                                 << " sampleDtxId=0x" << std::hex << sampleDtxId
                                                                 << " sampleSrc=0x" << sampleSrc
                                                                 << " sampleSize=0x" << sampleSize
                                                                 << std::dec << std::endl);
                    ++dtxMissLogCount;
                }
            }
            return;
        }

        const uint32_t footerTicketAddr = matched.eeWorkAddr + matched.wkSize - sizeof(uint32_t);
        uint32_t ticketNo = 0u;
        if (!readGuestU32(rdram, footerTicketAddr, ticketNo))
        {
            return;
        }

        (void)writeGuestU32(rdram, footerTicketAddr, ticketNo + 1u);

        {
            // REO_DTX_DUMP=1: hex-dump the first non-empty DTX packets of each channel.
            static const bool s_dump = std::getenv("REO_DTX_DUMP") != nullptr;
            static std::atomic<int> s_dumps[2]{};
            const uint8_t *pk = getConstMemPtr(rdram, matched.eeWorkAddr);
            if (s_dump && pk && matched.dtxId < 2u)
            {
                bool any = false;
                for (uint32_t i = 0; i < 64u; ++i)
                    any |= pk[i] != 0u;
                if (any && s_dumps[matched.dtxId].fetch_add(1) < 6)
                {
                    std::fprintf(stderr, "[DTX-dump] id=%u ee=0x%x:", matched.dtxId, matched.eeWorkAddr);
                    for (uint32_t i = 0; i < 96u; i += 4u)
                    {
                        uint32_t w;
                        std::memcpy(&w, pk + i, 4);
                        std::fprintf(stderr, " %08x", w);
                    }
                    std::fprintf(stderr, "\n");
                }
            }
        }
        if (matched.dtxId == 0u)
        {
            dtxApplySjxPayload(rdram, matched);
        }
        else if (matched.dtxId == 1u)
        {
            dtxApplyPs2RnaPayload(rdram, matched);
        }

        // Consume at the playback rate on EVERY mailbox cycle. The apply
        // helpers above return early on empty packets, and the mailboxes are
        // almost always empty -- gating consumption on command-bearing packets
        // meant the rings never drained, room never freed, and the EE demuxer
        // stalled after its first ~8 chunks. The real IOP server ticks its
        // streams every cycle regardless of mailbox contents.
        {
            std::lock_guard<std::mutex> lock(g_dtx_rpc_mutex);
            dtxConsumeActivePs2RnaStreamsLocked();
        }

        if (matched.dtxId == 0u) collectSjxReplies(rdram,matched);

        static uint32_t dtxAckLogCount = 0u;
        if (dtxAckLogCount < 32u)
        {
            RUNTIME_LOG("[sceSifSetDma:DTX_ACK] dtxId=0x" << std::hex << matched.dtxId
                                                          << " ee=0x" << matched.eeWorkAddr
                                                          << " iop=0x" << matched.iopWorkAddr
                                                          << " size=0x" << matched.wkSize
                                                          << " ticket=0x" << ticketNo
                                                          << "->0x" << (ticketNo + 1u));
            if (matched.dtxId == 0u)
            {
                uint32_t totalData = 0u;
                std::lock_guard<std::mutex> lock(g_dtx_rpc_mutex);
                for (const auto &entry : g_dtx_sjrmt_by_handle)
                {
                    totalData += entry.second.dataBytes;
                }
                RUNTIME_LOG(" sjrmtData=0x" << totalData);
            }
            RUNTIME_LOG(std::dec << std::endl);
            ++dtxAckLogCount;
        }
    }

    void resetSoundDriverRpcState()
    {
        std::lock_guard<std::mutex> lock(g_rpc_mutex);
        resetSoundDriverRpcStateUnlocked();
    }

    void setSoundDriverCompatLayout(const PS2SoundDriverCompatLayout &layout)
    {
        std::lock_guard<std::mutex> lock(g_rpc_mutex);
        g_soundDriverCompatLayout = layout;
    }

    void clearSoundDriverCompatLayout()
    {
        std::lock_guard<std::mutex> lock(g_rpc_mutex);
        g_soundDriverCompatLayout = {};
    }

    void setDtxCompatLayout(const PS2DtxCompatLayout &layout)
    {
        std::scoped_lock lock(g_rpc_mutex, g_dtx_rpc_mutex);
        g_dtxCompatLayout = layout;
        resetDtxRpcStateUnlocked();
    }

    void clearDtxCompatLayout()
    {
        std::scoped_lock lock(g_rpc_mutex, g_dtx_rpc_mutex);
        g_dtxCompatLayout = {};
        resetDtxRpcStateUnlocked();
    }

    bool resolveSoundDriverIopTransfer(PS2Runtime *runtime, uint32_t addr, uint32_t size, uint8_t *&ptr)
    {
        ptr = nullptr;
        std::lock_guard<std::mutex> lock(g_rpc_mutex);
        if (!runtime || g_soundDriverRpcState.statusAddr == 0u ||
            g_soundDriverRpcState.ownerRuntime != reinterpret_cast<uintptr_t>(runtime))
        {
            return false;
        }
        const uint64_t begin = g_soundDriverRpcState.statusAddr;
        const uint64_t end = static_cast<uint64_t>(g_soundDriverRpcState.storageBaseAddr) +
                             g_soundDriverRpcState.storageSize;
        const uint64_t transferEnd = static_cast<uint64_t>(addr) + size;
        if (addr >= end || transferEnd <= begin)
        {
            return false;
        }
        // An overlapping but incomplete range must not fall back to EE memory.
        if (addr >= begin && transferEnd <= end && g_soundDriverIopRam)
        {
            ptr = g_soundDriverIopRam + addr;
        }
        return true;
    }

    void prepareSoundDriverStatusTransfer(uint8_t *rdram, uint32_t srcAddr, uint32_t size)
    {
        std::lock_guard<std::mutex> lock(g_rpc_mutex);
        if (srcAddr != g_soundDriverRpcState.statusAddr || size != kSoundDriverStatusSize)
        {
            return;
        }

        backfillSoundDriverStatusFromCompatUnlocked(rdram);
    }

    void finalizeSoundDriverStatusTransfer(uint8_t *rdram, uint32_t srcAddr, uint32_t dstAddr, uint32_t size)
    {
        (void)rdram;
        (void)srcAddr;
        (void)dstAddr;
        (void)size;
    }

    void SifStopModule(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const int32_t moduleId = static_cast<int32_t>(getRegU32(ctx, 4)); // $a0
        const uint32_t resultAddr = getRegU32(ctx, 7);                    // $a3 (int* result, optional)

        uint32_t refsLeft = 0;
        const bool knownModule = trackSifModuleStop(moduleId, &refsLeft);
        const int32_t ret = knownModule ? 0 : -1;

        if (resultAddr != 0)
        {
            int32_t *hostResult = reinterpret_cast<int32_t *>(getMemPtr(rdram, resultAddr));
            if (hostResult)
            {
                *hostResult = knownModule ? 0 : -1;
            }
        }

        if (knownModule)
        {
            std::string modulePath;
            {
                std::lock_guard<std::mutex> lock(g_sif_module_mutex);
                auto it = g_sif_modules_by_id.find(moduleId);
                if (it != g_sif_modules_by_id.end())
                {
                    modulePath = it->second.path;
                }
            }
            logSifModuleAction("stop", moduleId, modulePath, refsLeft);
        }

        setReturnS32(ctx, ret);
    }

    void SifLoadModule(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t pathAddr = getRegU32(ctx, 4); // $a0
        const std::string modulePath = readGuestCStringBounded(rdram, pathAddr, kMaxSifModulePathBytes);
        if (modulePath.empty())
        {
            setReturnS32(ctx, -1);
            return;
        }

        const int32_t moduleId = trackSifModuleLoad(modulePath);
        if (moduleId <= 0)
        {
            setReturnS32(ctx, -1);
            return;
        }

        uint32_t refs = 0;
        {
            std::lock_guard<std::mutex> lock(g_sif_module_mutex);
            auto it = g_sif_modules_by_id.find(moduleId);
            if (it != g_sif_modules_by_id.end())
            {
                refs = it->second.refCount;
            }
        }
        logSifModuleAction("load", moduleId, modulePath, refs);

        setReturnS32(ctx, moduleId);
    }

    // Signal an EE semaphore from host-side HLE code (e.g. an IOP server
    // completing an async request, as the IOP would via iSignalSema).
    bool hleSignalSema(uint32_t semaId)
    {
        return signalRpcCompletionSema(semaId);
    }

    void SifInitRpc(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        std::scoped_lock lock(g_rpc_mutex, g_dtx_rpc_mutex);
        if (runtime)
        {
            runtime->iop().init(rdram);
        }
        if (!g_rpc_initialized)
        {
            g_rpc_servers.clear();
            g_rpc_clients.clear();
            g_rpc_next_id = 1;
            g_rpc_packet_index = 0;
            g_rpc_server_index = 0;
            g_rpc_active_queue = 0;
            resetDtxRpcStateUnlocked();
            g_soundDriverRpcState.initialized = false;
            g_rpc_initialized = true;
            RUNTIME_LOG("[SifInitRpc] Initialized");
        }
        else
        {
            // An EE-side sceSifInitRpc re-call only refreshes the EE RPC layer.
            // The IOP-side DTX server objects (transfers registered by DTX_CREATE
            // fn 2 and the SJX/PS2RNA/SJRMT handles) outlive it on hardware: the
            // guest runs DTX_Init/DTX_Create once, so nothing re-registers them.
            // Wiping them here stalls every DTX mailbox mid-flight: the EE pump
            // (FUN_00139198) waits forever for the footer ticket the wiped table
            // would have advanced, and noteDtxSifDmaTransfer skips silently
            // because the miss log is suppressed when knownTransfers==0.
            // Observed on SLUS-20765: both mailboxes die ~2 s after CRI init when
            // the movie/file init re-calls SifInitRpc (12 call sites, e.g.
            // 0x1ab560 twice), while PCSX2 keeps cycling ~120 packets/s/channel.
            // The sound-driver state keeps its D36-tested lazy re-init here.
            g_soundDriverRpcState.initialized = false;
            RUNTIME_LOG("[SifInitRpc] re-init (DTX server state kept)" << std::endl);
        }
        setReturnS32(ctx, 0);
    }

    void SifBindRpc(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        uint32_t clientPtr = getRegU32(ctx, 4);
        uint32_t rpcId = getRegU32(ctx, 5);
        uint32_t mode = getRegU32(ctx, 6);

        t_SifRpcClientData *client = reinterpret_cast<t_SifRpcClientData *>(getMemPtr(rdram, clientPtr));

        if (!client)
        {
            setReturnS32(ctx, -1);
            return;
        }

        client->command = 0;
        client->buf = 0;
        client->cbuf = 0;
        client->end_function = 0;
        client->end_param = 0;
        client->server = 0;
        client->hdr.pkt_addr = 0;
        client->hdr.sema_id = -1;
        client->hdr.mode = mode;

        uint32_t serverPtr = 0;
        {
            std::lock_guard<std::mutex> lock(g_rpc_mutex);
            client->hdr.rpc_id = g_rpc_next_id++;
            auto it = g_rpc_servers.find(rpcId);
            if (it != g_rpc_servers.end())
            {
                serverPtr = it->second.sd_ptr;
            }
            g_rpc_clients[clientPtr] = {};
            g_rpc_clients[clientPtr].sid = rpcId;
        }

        if (!serverPtr)
        {
            // Allocate a dummy server so bind loops can proceed.
            serverPtr = rpcAllocServerAddr(rdram);
            if (serverPtr)
            {
                t_SifRpcServerData *dummy = reinterpret_cast<t_SifRpcServerData *>(getMemPtr(rdram, serverPtr));
                if (dummy)
                {
                    std::memset(dummy, 0, sizeof(*dummy));
                    dummy->sid = static_cast<int>(rpcId);
                }
                std::lock_guard<std::mutex> lock(g_rpc_mutex);
                g_rpc_servers[rpcId] = {rpcId, serverPtr};
            }
        }

        if (serverPtr)
        {
            t_SifRpcServerData *sd = reinterpret_cast<t_SifRpcServerData *>(getMemPtr(rdram, serverPtr));
            client->server = serverPtr;
            client->buf = sd ? sd->buf : 0;
            client->cbuf = sd ? sd->cbuf : 0;
        }
        else
        {
            client->server = 0;
            client->buf = 0;
            client->cbuf = 0;
        }

        setReturnS32(ctx, 0);
    }

    void SifCallRpc(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        std::lock_guard<std::recursive_mutex> rpcCallLock(g_sif_call_rpc_mutex);

        uint32_t clientPtr = getRegU32(ctx, 4);
        uint32_t rpcNum = getRegU32(ctx, 5);
        uint32_t mode = getRegU32(ctx, 6);
        uint32_t sendBuf = getRegU32(ctx, 7);
        uint32_t sendSize = 0;
        uint32_t recvBuf = 0;
        uint32_t recvSize = 0;
        uint32_t endFunc = 0;
        uint32_t endParam = 0;

        // Decode both extended-reg convention (EE default) and standard O32 stack convention,
        // picking REG whenever plausible, to avoid zero-collision on the stack.
        uint32_t sp = getRegU32(ctx, 29);

        uint32_t sendSizeReg = getRegU32(ctx, 8);
        uint32_t recvBufReg = getRegU32(ctx, 9);
        uint32_t recvSizeReg = getRegU32(ctx, 10);
        uint32_t endFuncReg = getRegU32(ctx, 11);
        uint32_t endParamReg = 0;
        (void)readStackU32(rdram, sp, 0x0, endParamReg);

        uint32_t sendSizeStk = 0;
        uint32_t recvBufStk = 0;
        uint32_t recvSizeStk = 0;
        uint32_t endFuncStk = 0;
        uint32_t endParamStk = 0;
        (void)readStackU32(rdram, sp, 0x10, sendSizeStk);
        (void)readStackU32(rdram, sp, 0x14, recvBufStk);
        (void)readStackU32(rdram, sp, 0x18, recvSizeStk);
        (void)readStackU32(rdram, sp, 0x1C, endFuncStk);
        (void)readStackU32(rdram, sp, 0x20, endParamStk);

        auto looksLikeGuestPtr = [&](uint32_t v) -> bool
        {
            if (v == 0)
                return true;
            const uint32_t norm = v & 0x1FFFFFFFu;
            return norm >= 0x10000u && norm < PS2_RAM_SIZE;
        };

        auto looksLikeSize = [&](uint32_t v) -> bool
        {
            return v <= 0x2000000u;
        };

        auto looksLikeFunc = [&](uint32_t v) -> bool
        {
            return v == 0 || looksLikeGuestPtr(v);
        };

        auto plausiblePack = [&](uint32_t sendSz, uint32_t rbuf, uint32_t rsz, uint32_t endFn) -> bool
        {
            return looksLikeSize(sendSz) && looksLikeGuestPtr(rbuf) && looksLikeSize(rsz) && looksLikeFunc(endFn);
        };

        const bool regPackPlausible = plausiblePack(sendSizeReg, recvBufReg, recvSizeReg, endFuncReg);
        const bool stackPackPlausible = plausiblePack(sendSizeStk, recvBufStk, recvSizeStk, endFuncStk);

        uint32_t boundSidHint = 0u;
        {
            std::lock_guard<std::mutex> lock(g_rpc_mutex);
            auto it = g_rpc_clients.find(clientPtr);
            if (it != g_rpc_clients.end())
            {
                boundSidHint = it->second.sid;
            }
        }
        PS2DtxCompatLayout dtxCompat{};
        {
            std::lock_guard<std::mutex> lock(g_dtx_rpc_mutex);
            dtxCompat = g_dtxCompatLayout;
        }

        auto looksLikeDtxCreatePack = [&](uint32_t sendSz, uint32_t rbuf, uint32_t rsz) -> bool
        {
            return rbuf != 0u && rsz >= 4u && rsz <= 0x40u &&
                   sendSz >= 12u && sendSz <= 0x1000u;
        };

        const bool isDtxCreate34Call = dtxCompat.isConfigured() &&
                                       (boundSidHint == dtxCompat.rpcSid) &&
                                       (rpcNum == 0x422u);
        const bool forceStackForDtxCreate34 =
            isDtxCreate34Call &&
            stackPackPlausible &&
            looksLikeDtxCreatePack(sendSizeStk, recvBufStk, recvSizeStk) &&
            !looksLikeDtxCreatePack(sendSizeReg, recvBufReg, recvSizeReg);

        bool useRegConvention = true;
        if (forceStackForDtxCreate34)
        {
            useRegConvention = false;
        }
        else if (!regPackPlausible && stackPackPlausible)
        {
            const bool regHasValidCallback = (endFuncReg != 0u) && looksLikeFunc(endFuncReg);
            const bool stackHasValidCallback = (endFuncStk != 0u) && looksLikeFunc(endFuncStk);
            if (!(regHasValidCallback && !stackHasValidCallback))
            {
                useRegConvention = false;
            }
        }

        sendSize = useRegConvention ? sendSizeReg : sendSizeStk;
        recvBuf = useRegConvention ? recvBufReg : recvBufStk;
        recvSize = useRegConvention ? recvSizeReg : recvSizeStk;
        endFunc = useRegConvention ? endFuncReg : endFuncStk;
        endParam = useRegConvention ? endParamReg : endParamStk;

        const bool isDtxLikeRpc = dtxCompat.isConfigured() &&
                                  ((boundSidHint == dtxCompat.rpcSid) || ((rpcNum & 0xFF00u) == 0x0400u));
        static uint32_t dtxAbiLogCount = 0u;
        if (isDtxLikeRpc && dtxAbiLogCount < 96u)
        {
            RUNTIME_LOG("[SifCallRpc:ABI] client=0x" << std::hex << clientPtr
                                                     << " rpc=0x" << rpcNum
                                                     << " sidHint=0x" << boundSidHint
                                                     << " useReg=" << (useRegConvention ? 1 : 0)
                                                     << " reg=(" << sendSizeReg << "," << recvBufReg << "," << recvSizeReg << "," << endFuncReg << "," << endParamReg << ")"
                                                     << " stk=(" << sendSizeStk << "," << recvBufStk << "," << recvSizeStk << "," << endFuncStk << "," << endParamStk << ")"
                                                     << " plausible=(" << (regPackPlausible ? 1 : 0) << "," << (stackPackPlausible ? 1 : 0) << ")"
                                                     << " force34=" << (forceStackForDtxCreate34 ? 1 : 0)
                                                     << std::dec << std::endl);
            ++dtxAbiLogCount;
        }

        t_SifRpcClientData *client = reinterpret_cast<t_SifRpcClientData *>(getMemPtr(rdram, clientPtr));

        if (!client)
        {
            setReturnS32(ctx, -1);
            return;
        }

        client->command = rpcNum;
        client->end_function = endFunc;
        client->end_param = endParam;
        client->hdr.mode = mode;

        {
            std::lock_guard<std::mutex> lock(g_rpc_mutex);
            g_rpc_clients[clientPtr].busy = true;
            g_rpc_clients[clientPtr].last_rpc = rpcNum;
            uint32_t sid = g_rpc_clients[clientPtr].sid;
            if (sid)
            {
                auto it = g_rpc_servers.find(sid);
                if (it != g_rpc_servers.end())
                {
                    uint32_t mappedServer = it->second.sd_ptr;
                    if (mappedServer && client->server != mappedServer)
                    {
                        client->server = mappedServer;
                    }
                }
            }
        }

        uint32_t sid = 0;
        {
            std::lock_guard<std::mutex> lock(g_rpc_mutex);
            auto it = g_rpc_clients.find(clientPtr);
            if (it != g_rpc_clients.end())
            {
                sid = it->second.sid;
            }
        }

        uint32_t serverPtr = client->server;
        t_SifRpcServerData *sd = serverPtr ? reinterpret_cast<t_SifRpcServerData *>(getMemPtr(rdram, serverPtr)) : nullptr;

        if (sd)
        {
            sd->client = clientPtr;
            sd->pkt_addr = client->hdr.pkt_addr;
            sd->rpc_number = rpcNum;
            sd->size = static_cast<int>(sendSize);
            sd->recvbuf = recvBuf;
            sd->rsize = static_cast<int>(recvSize);
            sd->rmode = ((mode & kSifRpcModeNowait) && endFunc == 0) ? 0 : 1;
            sd->rid = 0;
        }

        if (sd && sd->buf && sendBuf && sendSize > 0)
        {
            rpcCopyToRdram(rdram, sd->buf, sendBuf, sendSize);
        }

        uint32_t resultPtr = 0;
        bool handled = false;

        auto readRpcU32 = [&](uint32_t addr, uint32_t &out) -> bool
        {
            if (!addr)
            {
                return false;
            }
            const uint8_t *ptr = getConstMemPtr(rdram, addr);
            if (!ptr)
            {
                return false;
            }
            std::memcpy(&out, ptr, sizeof(out));
            return true;
        };

        auto writeRpcU32 = [&](uint32_t addr, uint32_t value) -> bool
        {
            if (!addr)
            {
                return false;
            }
            uint8_t *ptr = getMemPtr(rdram, addr);
            if (!ptr)
            {
                return false;
            }
            std::memcpy(ptr, &value, sizeof(value));
            return true;
        };

        if (!handled && runtime)
        {
            runtime->iop().init(rdram);
            uint32_t iopResultPtr = 0u;
            bool iopSignalNowaitCompletion = false;
            if (runtime->iop().handleRPC(runtime,
                                         sid, rpcNum,
                                         sendBuf, sendSize,
                                         recvBuf, recvSize,
                                         iopResultPtr,
                                         iopSignalNowaitCompletion))
            {
                handled = true;
                resultPtr = iopResultPtr;
                if (iopSignalNowaitCompletion && (mode & kSifRpcModeNowait) != 0u)
                {
                    uint32_t semaId = static_cast<uint32_t>(client->hdr.sema_id);
                    if (semaId == 0xFFFFFFFFu || semaId == 0u)
                    {
                        semaId = endParam;
                    }
                    (void)signalRpcCompletionSema(semaId);
                }
            }
        }

        // Game hardware bridge (HwBridgeVtable::onSifRpc) as a fallback for IOP
        // servers the runtime does not implement (e.g. FILEIO, CDVD, PAD, MC).
        // The vtable member existed but was never invoked.
        if (!handled && runtime && runtime->hwBridgeVt().onSifRpc)
        {
            const auto &vt = runtime->hwBridgeVt();
            if (vt.onSifRpc(sid, rpcNum, sendBuf, sendSize, recvBuf, recvSize, rdram, vt.user))
            {
                handled = true;
                resultPtr = recvBuf;
            }
        }

        const bool isDtxUrpc = dtxCompat.isUrpcRpc(sid, rpcNum);
        uint32_t dtxUrpcCommand = isDtxUrpc ? (rpcNum & 0xFFu) : 0u;
        uint32_t dtxUrpcFn = 0;
        uint32_t dtxUrpcObj = 0;
        uint32_t dtxUrpcSend0 = 0;
        bool dtxUrpcDispatchAttempted = false;
        bool dtxUrpcFallbackEmulated = false;
        bool dtxUrpcFallbackCreate34 = false;
        bool hasUrpcHandler = false;
        if (isDtxUrpc)
        {
            if (sendBuf && sendSize >= sizeof(uint32_t))
            {
                (void)readRpcU32(sendBuf, dtxUrpcSend0);
            }
            if (dtxCompat.hasUrpcTables() && dtxUrpcCommand < 64u)
            {
                (void)readRpcU32(dtxCompat.urpcFnTableBase + (dtxUrpcCommand * 4u), dtxUrpcFn);
                (void)readRpcU32(dtxCompat.urpcObjTableBase + (dtxUrpcCommand * 4u), dtxUrpcObj);
            }
            hasUrpcHandler = (dtxUrpcCommand < 64u) && (dtxUrpcFn != 0u);
        }
        const bool allowServerDispatch = !isDtxUrpc || hasUrpcHandler;
        const bool isDtxSid = dtxCompat.isConfigured() && sid == dtxCompat.rpcSid;

        if (sd && sd->func && (!isDtxSid || isDtxUrpc) && allowServerDispatch)
        {
            dtxUrpcDispatchAttempted = dtxUrpcDispatchAttempted || isDtxUrpc;
            handled = rpcInvokeFunction(rdram, ctx, runtime, sd->func, rpcNum, sd->buf, sendSize, 0, &resultPtr);
            if (handled && resultPtr == 0 && sd->buf)
            {
                resultPtr = sd->buf;
            }
            if (handled && resultPtr == 0 && recvBuf)
            {
                resultPtr = recvBuf;
            }
        }

        if (!handled && isDtxUrpc && sendBuf && sendSize > 0)
        {
            // Only dispatch through dtx_rpc_func when a URPC handler is registered in the table.
            // If the slot is empty, defer to the fallback emulation below.
            if (hasUrpcHandler && dtxCompat.dispatcherFuncAddr != 0u)
            {
                dtxUrpcDispatchAttempted = true;
                handled = rpcInvokeFunction(rdram, ctx, runtime, dtxCompat.dispatcherFuncAddr, rpcNum, sendBuf, sendSize, 0, &resultPtr);
                if (handled && resultPtr == 0)
                {
                    resultPtr = sendBuf;
                }
            }
        }

        if (!handled && isDtxSid)
        {
            if (rpcNum == 2 && recvBuf && recvSize >= sizeof(uint32_t))
            {
                uint32_t dtxId = 0;
                uint32_t eeWorkAddr = 0u;
                uint32_t iopWorkAddr = 0u;
                uint32_t wkSize = 0u;
                if (sendBuf && sendSize >= sizeof(uint32_t))
                {
                    (void)readRpcU32(sendBuf + 0u, dtxId);
                }
                if (sendBuf && sendSize >= (4u * sizeof(uint32_t)))
                {
                    (void)readRpcU32(sendBuf + 4u, eeWorkAddr);
                    (void)readRpcU32(sendBuf + 8u, iopWorkAddr);
                    (void)readRpcU32(sendBuf + 12u, wkSize);
                }

                uint32_t normalizedEeWorkAddr = 0u;
                uint32_t normalizedIopWorkAddr = 0u;
                (void)normalizeGuestLinearAddr(eeWorkAddr, normalizedEeWorkAddr);
                (void)normalizeGuestLinearAddr(iopWorkAddr, normalizedIopWorkAddr);

                uint32_t remoteHandle = 0;
                {
                    std::lock_guard<std::mutex> lock(g_dtx_rpc_mutex);
                    auto it = g_dtx_remote_by_id.find(dtxId);
                    if (it != g_dtx_remote_by_id.end())
                    {
                        remoteHandle = it->second;
                    }
                    if (!remoteHandle)
                    {
                        remoteHandle = rpcAllocServerAddr(rdram);
                        if (!remoteHandle)
                        {
                            remoteHandle = rpcAllocPacketAddr(rdram);
                        }
                        if (!remoteHandle)
                        {
                            remoteHandle = kRpcServerPoolBase + ((dtxId & 0xFFu) * kRpcServerStride);
                        }
                        g_dtx_remote_by_id[dtxId] = remoteHandle;
                    }

                    DtxTransferState state{};
                    state.dtxId = dtxId;
                    state.remoteHandle = remoteHandle;
                    state.eeWorkAddr = normalizedEeWorkAddr;
                    state.iopWorkAddr = normalizedIopWorkAddr;
                    state.wkSize = wkSize;
                    g_dtx_transfer_by_id[dtxId] = state;
                }

                (void)writeRpcU32(recvBuf, remoteHandle);
                if (recvSize > sizeof(uint32_t))
                {
                    rpcZeroRdram(rdram, recvBuf + sizeof(uint32_t), recvSize - sizeof(uint32_t));
                }
                static uint32_t dtxCreateLogCount = 0;
                if (dtxCreateLogCount < 64u)
                {
                    RUNTIME_LOG("[SifCallRpc:DTX_CREATE] dtxId=0x" << std::hex << dtxId
                                                                   << " remote=0x" << remoteHandle
                                                                   << " recvBuf=0x" << recvBuf
                                                                   << " recvSize=0x" << recvSize
                                                                   << std::dec << std::endl);
                    ++dtxCreateLogCount;
                }
                handled = true;
                resultPtr = recvBuf;
            }
            else if (rpcNum == 3)
            {
                uint32_t remoteHandle = 0;
                if (sendBuf && sendSize >= sizeof(uint32_t) && readRpcU32(sendBuf, remoteHandle) && remoteHandle)
                {
                    std::lock_guard<std::mutex> lock(g_dtx_rpc_mutex);
                    for (auto it = g_dtx_remote_by_id.begin(); it != g_dtx_remote_by_id.end(); ++it)
                    {
                        if (it->second == remoteHandle)
                        {
                            g_dtx_transfer_by_id.erase(it->first);
                            g_dtx_remote_by_id.erase(it);
                            break;
                        }
                    }
                }
                if (recvBuf && recvSize > 0)
                {
                    rpcZeroRdram(rdram, recvBuf, recvSize);
                }
                handled = true;
                resultPtr = recvBuf;
            }
            else if (rpcNum >= 0x400 && rpcNum < 0x500)
            {
                dtxUrpcFallbackEmulated = true;
                const uint32_t urpcCommand = rpcNum & 0xFFu;
                uint32_t outWords[4] = {1u, 0u, 0u, 0u};
                uint32_t outWordCount = 1u;

                auto readSendWord = [&](uint32_t index, uint32_t &out) -> bool
                {
                    const uint64_t byteOffset = static_cast<uint64_t>(index) * sizeof(uint32_t);
                    if (!sendBuf || sendSize < (byteOffset + sizeof(uint32_t)))
                    {
                        return false;
                    }
                    return readRpcU32(sendBuf + static_cast<uint32_t>(byteOffset), out);
                };

                switch (urpcCommand)
                {
                case 0u: // SJX_CREATE
                {
                    uint32_t srcSjHandle = 0u;
                    uint32_t dstSjHandle = 0u;
                    uint32_t line = 0u;
                    uint32_t eeObjAddr = 0u;
                    (void)readSendWord(0u, srcSjHandle);
                    (void)readSendWord(1u, dstSjHandle);
                    (void)readSendWord(2u, line);
                    (void)readSendWord(3u, eeObjAddr);

                    std::lock_guard<std::mutex> lock(g_dtx_rpc_mutex);
                    const uint32_t handle = dtxAllocUrpcHandleLocked();
                    DtxSjxState state{};
                    state.handle = handle;
                    state.srcSjHandle = srcSjHandle;
                    state.dstSjHandle = dstSjHandle;
                    state.line = line;
                    state.eeObjAddr = eeObjAddr;
                    g_dtx_sjx_by_handle[handle] = state;
                    outWords[0] = handle ? handle : 1u;
                    outWordCount = 1u;
                    break;
                }
                case 1u: // SJX_DESTROY
                {
                    uint32_t handle = 0u;
                    (void)readSendWord(0u, handle);
                    std::lock_guard<std::mutex> lock(g_dtx_rpc_mutex);
                    g_dtx_sjx_by_handle.erase(handle);
                    outWords[0] = 1u;
                    outWordCount = 1u;
                    break;
                }
                case 2u: // SJX_RESET
                {
                    uint32_t handle = 0u;
                    uint32_t xid = 0u;
                    (void)readSendWord(0u, handle);
                    (void)readSendWord(1u, xid);
                    std::lock_guard<std::mutex> lock(g_dtx_rpc_mutex);
                    auto it = g_dtx_sjx_by_handle.find(handle);
                    if (it != g_dtx_sjx_by_handle.end())
                    {
                        it->second.xid = static_cast<uint16_t>(xid & 0xFFFFu);
                    }
                    outWords[0] = 1u;
                    outWordCount = 1u;
                    break;
                }
                case 8u: // PS2RNA_CREATE
                {
                    uint32_t maxChannels = 0u;
                    uint32_t sjHandle0 = 0u;
                    uint32_t sjHandle1 = 0u;
                    (void)readSendWord(0u, maxChannels);
                    (void)readSendWord(2u, sjHandle0);
                    (void)readSendWord(3u, sjHandle1);

                    std::lock_guard<std::mutex> lock(g_dtx_rpc_mutex);
                    const uint32_t handle = dtxAllocUrpcHandleLocked();
                    DtxPs2RnaState state{};
                    state.handle = handle;
                    state.maxChannels = maxChannels;
                    state.sjHandle0 = sjHandle0;
                    state.sjHandle1 = sjHandle1;
                    state.channelCount = maxChannels;
                    state.sampleFreq = 48000u;
                    state.volume = 256u;
                    g_dtx_ps2rna_by_handle[handle] = state;
                    outWords[0] = handle ? handle : 1u;
                    outWordCount = 1u;
                    break;
                }
                case 9u: // PS2RNA_DESTROY
                {
                    uint32_t handle = 0u;
                    (void)readSendWord(0u, handle);
                    std::lock_guard<std::mutex> lock(g_dtx_rpc_mutex);
                    // Host voices outlive the RPC metadata unless explicitly released.
                    // Destroy must cancel playback (including a pending natural-end drain)
                    // before a later stream can refill or reuse the old ring.
                    ps2_cri_audio::release(handle);
                    g_dtx_ps2rna_by_handle.erase(handle);
                    outWords[0] = 1u;
                    outWordCount = 1u;
                    break;
                }
                case 32u: // SJRMT_RBF_CREATE
                case 33u: // SJRMT_MEM_CREATE
                case 34u: // SJRMT_UNI_CREATE
                {
                    uint32_t arg0 = 0;
                    uint32_t arg1 = 0;
                    uint32_t arg2 = 0;
                    (void)readSendWord(0u, arg0);
                    (void)readSendWord(1u, arg1);
                    (void)readSendWord(2u, arg2);

                    uint32_t mode = 0;
                    uint32_t wkAddr = 0;
                    uint32_t wkSize = 0;
                    if (urpcCommand == 34u)
                    {
                        mode = arg0;
                        wkAddr = arg1;
                        wkSize = arg2;
                        dtxUrpcFallbackCreate34 = true;
                    }
                    else if (urpcCommand == 33u)
                    {
                        wkAddr = arg0;
                        wkSize = arg1;
                    }
                    else
                    {
                        wkAddr = arg0;
                        wkSize = (arg1 != 0u) ? arg1 : arg2;
                    }

                    wkSize = dtxNormalizeSjrmtCapacity(wkSize);

                    std::lock_guard<std::mutex> lock(g_dtx_rpc_mutex);
                    const uint32_t handle = dtxAllocUrpcHandleLocked();
                    DtxSjrmtState state{};
                    state.handle = handle;
                    state.mode = mode;
                    state.wkAddr = wkAddr;
                    state.wkSize = wkSize;
                    state.readPos = 0u;
                    state.writePos = 0u;
                    state.roomBytes = wkSize;
                    state.dataBytes = 0u;
                    state.uuid0 = 0x53524D54u; // "SRMT"
                    state.uuid1 = handle;
                    state.uuid2 = wkAddr;
                    state.uuid3 = wkSize;
                    g_dtx_sjrmt_by_handle[handle] = state;

                    outWords[0] = handle ? handle : 1u;
                    outWordCount = 1u;
                    break;
                }
                case 35u: // SJRMT_DESTROY
                {
                    uint32_t handle = 0;
                    (void)readSendWord(0u, handle);
                    std::lock_guard<std::mutex> lock(g_dtx_rpc_mutex);
                    g_dtx_sjrmt_by_handle.erase(handle);
                    outWords[0] = 1u;
                    outWordCount = 1u;
                    break;
                }
                case 36u: // SJRMT_GET_UUID
                {
                    uint32_t handle = 0;
                    (void)readSendWord(0u, handle);
                    std::lock_guard<std::mutex> lock(g_dtx_rpc_mutex);
                    auto it = g_dtx_sjrmt_by_handle.find(handle);
                    if (it != g_dtx_sjrmt_by_handle.end())
                    {
                        outWords[0] = it->second.uuid0;
                        outWords[1] = it->second.uuid1;
                        outWords[2] = it->second.uuid2;
                        outWords[3] = it->second.uuid3;
                    }
                    else
                    {
                        outWords[0] = 0u;
                        outWords[1] = 0u;
                        outWords[2] = 0u;
                        outWords[3] = 0u;
                    }
                    outWordCount = 4u;
                    break;
                }
                case 37u: // SJRMT_RESET
                {
                    uint32_t handle = 0;
                    (void)readSendWord(0u, handle);
                    std::lock_guard<std::mutex> lock(g_dtx_rpc_mutex);
                    auto it = g_dtx_sjrmt_by_handle.find(handle);
                    if (it != g_dtx_sjrmt_by_handle.end())
                    {
                        const uint32_t cap = (it->second.wkSize == 0u) ? 0x4000u : it->second.wkSize;
                        it->second.readPos = 0u;
                        it->second.writePos = 0u;
                        it->second.roomBytes = cap;
                        it->second.dataBytes = 0u;
                    }
                    outWords[0] = 1u;
                    outWordCount = 1u;
                    break;
                }
                case 38u: // SJRMT_GET_CHUNK
                {
                    uint32_t handle = 0;
                    uint32_t streamId = 0;
                    uint32_t nbyte = 0;
                    (void)readSendWord(0u, handle);
                    (void)readSendWord(1u, streamId);
                    (void)readSendWord(2u, nbyte);

                    uint32_t ptr = 0u;
                    uint32_t len = 0u;

                    std::lock_guard<std::mutex> lock(g_dtx_rpc_mutex);
                    auto it = g_dtx_sjrmt_by_handle.find(handle);
                    if (it != g_dtx_sjrmt_by_handle.end())
                    {
                        DtxSjrmtState &state = it->second;
                        const uint32_t cap = (state.wkSize == 0u) ? 0x4000u : state.wkSize;

                        if (streamId == 0u)
                        {
                            len = std::min(nbyte, state.roomBytes);
                            ptr = state.wkAddr + (cap ? (state.writePos % cap) : 0u);
                            if (cap != 0u)
                            {
                                state.writePos = (state.writePos + len) % cap;
                            }
                            state.roomBytes -= len;
                        }
                        else if (streamId == 1u)
                        {
                            len = std::min(nbyte, state.dataBytes);
                            ptr = state.wkAddr + (cap ? (state.readPos % cap) : 0u);
                            if (cap != 0u)
                            {
                                state.readPos = (state.readPos + len) % cap;
                            }
                            state.dataBytes -= len;
                        }
                    }

                    outWords[0] = ptr;
                    outWords[1] = len;
                    outWordCount = 2u;
                    break;
                }
                case 39u: // SJRMT_UNGET_CHUNK
                {
                    uint32_t handle = 0;
                    uint32_t streamId = 0;
                    uint32_t len = 0;
                    (void)readSendWord(0u, handle);
                    (void)readSendWord(1u, streamId);
                    (void)readSendWord(3u, len);

                    std::lock_guard<std::mutex> lock(g_dtx_rpc_mutex);
                    auto it = g_dtx_sjrmt_by_handle.find(handle);
                    if (it != g_dtx_sjrmt_by_handle.end())
                    {
                        DtxSjrmtState &state = it->second;
                        const uint32_t cap = (state.wkSize == 0u) ? 0x4000u : state.wkSize;
                        if (streamId == 0u)
                        {
                            const uint32_t delta = (cap == 0u) ? 0u : (len % cap);
                            if (cap != 0u)
                            {
                                state.writePos = (state.writePos + cap - delta) % cap;
                            }
                            state.roomBytes = std::min(cap, state.roomBytes + len);
                        }
                        else if (streamId == 1u)
                        {
                            const uint32_t delta = (cap == 0u) ? 0u : (len % cap);
                            if (cap != 0u)
                            {
                                state.readPos = (state.readPos + cap - delta) % cap;
                            }
                            state.dataBytes = std::min(cap, state.dataBytes + len);
                        }
                    }

                    outWords[0] = 1u;
                    outWordCount = 1u;
                    break;
                }
                case 40u: // SJRMT_PUT_CHUNK
                {
                    uint32_t handle = 0;
                    uint32_t streamId = 0;
                    uint32_t len = 0;
                    (void)readSendWord(0u, handle);
                    (void)readSendWord(1u, streamId);
                    (void)readSendWord(3u, len);

                    std::lock_guard<std::mutex> lock(g_dtx_rpc_mutex);
                    auto it = g_dtx_sjrmt_by_handle.find(handle);
                    if (it != g_dtx_sjrmt_by_handle.end())
                    {
                        DtxSjrmtState &state = it->second;
                        const uint32_t cap = (state.wkSize == 0u) ? 0x4000u : state.wkSize;
                        if (streamId == 0u)
                        {
                            state.roomBytes = std::min(cap, state.roomBytes + len);
                        }
                        else if (streamId == 1u)
                        {
                            state.dataBytes = std::min(cap, state.dataBytes + len);
                        }
                    }

                    outWords[0] = 1u;
                    outWordCount = 1u;
                    break;
                }
                case 41u: // SJRMT_GET_NUM_DATA
                {
                    uint32_t handle = 0;
                    uint32_t streamId = 0;
                    (void)readSendWord(0u, handle);
                    (void)readSendWord(1u, streamId);

                    std::lock_guard<std::mutex> lock(g_dtx_rpc_mutex);
                    auto it = g_dtx_sjrmt_by_handle.find(handle);
                    if (it != g_dtx_sjrmt_by_handle.end())
                    {
                        outWords[0] = (streamId == 0u) ? it->second.roomBytes : it->second.dataBytes;
                    }
                    else
                    {
                        outWords[0] = 0u;
                    }
                    outWordCount = 1u;
                    break;
                }
                case 42u: // SJRMT_IS_GET_CHUNK
                {
                    uint32_t handle = 0;
                    uint32_t streamId = 0;
                    uint32_t nbyte = 0;
                    (void)readSendWord(0u, handle);
                    (void)readSendWord(1u, streamId);
                    (void)readSendWord(2u, nbyte);

                    uint32_t available = 0u;
                    std::lock_guard<std::mutex> lock(g_dtx_rpc_mutex);
                    auto it = g_dtx_sjrmt_by_handle.find(handle);
                    if (it != g_dtx_sjrmt_by_handle.end())
                    {
                        available = (streamId == 0u) ? it->second.roomBytes : it->second.dataBytes;
                    }
                    outWords[0] = (available >= nbyte) ? 1u : 0u;
                    outWords[1] = available;
                    outWordCount = 2u;
                    break;
                }
                case 43u: // SJRMT_INIT
                case 44u: // SJRMT_FINISH
                {
                    outWords[0] = 1u;
                    outWordCount = 1u;
                    break;
                }
                default:
                {
                    uint32_t urpcRet = 1u;
                    if (sendBuf && sendSize >= sizeof(uint32_t))
                    {
                        (void)readRpcU32(sendBuf, urpcRet);
                    }
                    if (urpcCommand == 0u)
                    {
                        std::lock_guard<std::mutex> lock(g_dtx_rpc_mutex);
                        urpcRet = dtxAllocUrpcHandleLocked();
                    }
                    if (urpcRet == 0u)
                    {
                        urpcRet = 1u;
                    }
                    outWords[0] = urpcRet;
                    outWordCount = 1u;
                    break;
                }
                }

                if (recvBuf && recvSize > 0u)
                {
                    const uint32_t recvWordCapacity = static_cast<uint32_t>(recvSize / sizeof(uint32_t));
                    const uint32_t wordsToWrite = std::min(outWordCount, recvWordCapacity);
                    for (uint32_t i = 0; i < wordsToWrite; ++i)
                    {
                        (void)writeRpcU32(recvBuf + (i * sizeof(uint32_t)), outWords[i]);
                    }

                    // SJRMT_IsGetChunk callers read rbuf[1] even when nout==1.
                    if (urpcCommand == 42u && outWordCount > 1u)
                    {
                        (void)writeRpcU32(recvBuf + sizeof(uint32_t), outWords[1]);
                    }

                    if (recvSize > (wordsToWrite * sizeof(uint32_t)))
                    {
                        rpcZeroRdram(rdram, recvBuf + (wordsToWrite * sizeof(uint32_t)),
                                     recvSize - (wordsToWrite * sizeof(uint32_t)));
                    }
                }

                handled = true;
                resultPtr = recvBuf;
            }
        }

        if (recvBuf && recvSize > 0)
        {
            if (handled && resultPtr && resultPtr != recvBuf)
            {
                rpcCopyToRdram(rdram, recvBuf, resultPtr, recvSize);
            }
            else if (!handled && sendBuf && sendSize > 0 && sendBuf != recvBuf)
            {
                size_t copySize = (sendSize < recvSize) ? sendSize : recvSize;
                rpcCopyToRdram(rdram, recvBuf, sendBuf, copySize);
            }
            else if (!handled)
            {
                rpcZeroRdram(rdram, recvBuf, recvSize);
            }
        }

        if (isDtxUrpc)
        {
            static int dtxUrpcLogCount = 0;
            if (dtxUrpcLogCount < 64)
            {
                uint32_t dtxUrpcRecv0 = 0;
                if (recvBuf && recvSize >= sizeof(uint32_t))
                {
                    (void)readRpcU32(recvBuf, dtxUrpcRecv0);
                }
                RUNTIME_LOG("[SifCallRpc:DTX] rpcNum=0x" << std::hex << rpcNum
                                                         << " cmd=0x" << dtxUrpcCommand
                                                         << " name=" << dtxUrpcCommandName(dtxUrpcCommand)
                                                         << " fn=0x" << dtxUrpcFn
                                                         << " obj=0x" << dtxUrpcObj
                                                         << " send0=0x" << dtxUrpcSend0
                                                         << " recv0=0x" << dtxUrpcRecv0
                                                         << " resultPtr=0x" << resultPtr
                                                         << " handled=" << std::dec << (handled ? 1 : 0)
                                                         << " dispatch=" << (dtxUrpcDispatchAttempted ? 1 : 0)
                                                         << " emu=" << (dtxUrpcFallbackEmulated ? 1 : 0)
                                                         << " emu34=" << (dtxUrpcFallbackCreate34 ? 1 : 0)
                                                         << std::endl);

                if (dtxUrpcCommand >= 37u && dtxUrpcCommand <= 42u)
                {
                    std::lock_guard<std::mutex> lock(g_dtx_rpc_mutex);
                    auto it = g_dtx_sjrmt_by_handle.find(dtxUrpcSend0);
                    if (it != g_dtx_sjrmt_by_handle.end())
                    {
                        const DtxSjrmtState &state = it->second;
                        RUNTIME_LOG("[SifCallRpc:DTX_SJRMT] handle=0x" << std::hex << dtxUrpcSend0
                                                                       << " cmd=" << dtxUrpcCommandName(dtxUrpcCommand)
                                                                       << " wk=0x" << state.wkAddr
                                                                       << " size=0x" << state.wkSize
                                                                       << " read=0x" << state.readPos
                                                                       << " write=0x" << state.writePos
                                                                       << std::dec
                                                                       << " room=" << state.roomBytes
                                                                       << " data=" << state.dataBytes);
                        if ((dtxUrpcCommand == 38u || dtxUrpcCommand == 42u) && sendBuf && sendSize >= 12u)
                        {
                            uint32_t streamId = 0u;
                            uint32_t nbyte = 0u;
                            (void)readRpcU32(sendBuf + 4u, streamId);
                            (void)readRpcU32(sendBuf + 8u, nbyte);
                            RUNTIME_LOG(" stream=" << dtxStreamName(streamId)
                                                   << " req=" << nbyte);
                        }
                        RUNTIME_LOG(std::endl);
                    }
                }
                ++dtxUrpcLogCount;
            }
        }

        if (endFunc)
        {
            bool callbackInvoked = rpcInvokeFunction(rdram, ctx, runtime, endFunc, endParam, 0, 0, 0, nullptr);

            if (!callbackInvoked && endFunc >= 0x10000u)
            {
                const uint32_t normalizedEndFunc = endFunc - 0x10000u;
                if (runtime->hasFunction(normalizedEndFunc))
                {
                    callbackInvoked = rpcInvokeFunction(rdram, ctx, runtime, normalizedEndFunc, endParam, 0, 0, 0, nullptr);
                }
            }

            PS2SoundDriverCompatLayout soundCompat{};
            {
                std::lock_guard<std::mutex> lock(g_rpc_mutex);
                soundCompat = g_soundDriverCompatLayout;
            }

            if (soundCompat.matchesCompletionCallback(endFunc))
            {
                uint32_t semaId = static_cast<uint32_t>(client->hdr.sema_id);
                if (semaId == 0xFFFFFFFFu || semaId == 0u)
                {
                    semaId = endParam;
                }
                (void)signalRpcCompletionSema(semaId);
                if (rdram && soundCompat.busyFlagAddr != 0u && soundCompat.matchesClearBusyCallback(endFunc))
                {
                    if (uint32_t *busy = reinterpret_cast<uint32_t *>(getMemPtr(rdram, soundCompat.busyFlagAddr)))
                    {
                        *busy = 0u;
                    }
                }
            }

            if (!callbackInvoked)
            {
                uint32_t semaId = static_cast<uint32_t>(client->hdr.sema_id);
                if (semaId == 0xFFFFFFFFu || semaId == 0u)
                {
                    semaId = endParam;
                }
                const bool fallbackSignaledSema = signalRpcCompletionSema(semaId);

                static uint32_t unresolvedEndFuncWarnCount = 0;
                if (unresolvedEndFuncWarnCount < 32u)
                {
                    std::cerr << "[SifCallRpc] unresolved end callback endFunc=0x" << std::hex << endFunc
                              << " semaId=0x" << semaId
                              << " fallbackSignal=" << std::dec << (fallbackSignaledSema ? 1 : 0)
                              << std::endl;
                    ++unresolvedEndFuncWarnCount;
                }
            }
        }

        static int logCount = 0;
        if (logCount < 10)
        {
            RUNTIME_LOG("[SifCallRpc] client=0x" << std::hex << clientPtr
                                                 << " sid=0x" << sid
                                                 << " rpcNum=0x" << rpcNum
                                                 << " mode=0x" << mode
                                                 << " sendBuf=0x" << sendBuf
                                                 << " recvBuf=0x" << recvBuf
                                                 << " recvSize=0x" << recvSize
                                                 << " size=" << std::dec << sendSize << std::endl);
            ++logCount;
        }

        {
            std::lock_guard<std::mutex> lock(g_rpc_mutex);
            g_rpc_clients[clientPtr].busy = false;
        }

        setReturnS32(ctx, 0);
    }

    void SifRegisterRpc(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        uint32_t sdPtr = getRegU32(ctx, 4);
        uint32_t sid = getRegU32(ctx, 5);
        uint32_t func = getRegU32(ctx, 6);
        uint32_t buf = getRegU32(ctx, 7);
        // stack args: cfunc, cbuf, qd...
        uint32_t sp = getRegU32(ctx, 29);
        uint32_t cfunc = 0;
        uint32_t cbuf = 0;
        uint32_t qd = 0;
        readStackU32(rdram, sp, 0x10, cfunc);
        readStackU32(rdram, sp, 0x14, cbuf);
        readStackU32(rdram, sp, 0x18, qd);

        t_SifRpcServerData *sd = reinterpret_cast<t_SifRpcServerData *>(getMemPtr(rdram, sdPtr));
        if (!sd)
        {
            setReturnS32(ctx, -1);
            return;
        }

        sd->sid = static_cast<int>(sid);
        sd->func = func;
        sd->buf = buf;
        sd->size = 0;
        sd->cfunc = cfunc;
        sd->cbuf = cbuf;
        sd->size2 = 0;
        sd->client = 0;
        sd->pkt_addr = 0;
        sd->rpc_number = 0;
        sd->recvbuf = 0;
        sd->rsize = 0;
        sd->rmode = 0;
        sd->rid = 0;
        sd->base = qd;
        sd->link = 0;
        sd->next = 0;

        {
            std::lock_guard<std::mutex> lock(g_rpc_mutex);

            if (qd)
            {
                t_SifRpcDataQueue *queue = reinterpret_cast<t_SifRpcDataQueue *>(getMemPtr(rdram, qd));
                if (queue)
                {
                    if (!queue->link)
                    {
                        queue->link = sdPtr;
                    }
                    else
                    {
                        uint32_t curPtr = queue->link;
                        for (int guard = 0; guard < 1024 && curPtr; ++guard)
                        {
                            t_SifRpcServerData *cur = reinterpret_cast<t_SifRpcServerData *>(getMemPtr(rdram, curPtr));
                            if (!cur)
                                break;
                            if (!cur->link)
                            {
                                cur->link = sdPtr;
                                break;
                            }
                            if (cur->link == sdPtr)
                                break;
                            curPtr = cur->link;
                        }
                    }
                }
            }

            g_rpc_servers[sid] = {sid, sdPtr};
            for (auto &entry : g_rpc_clients)
            {
                if (entry.second.sid == sid)
                {
                    t_SifRpcClientData *cd = reinterpret_cast<t_SifRpcClientData *>(getMemPtr(rdram, entry.first));
                    if (cd)
                    {
                        cd->server = sdPtr;
                        cd->buf = sd->buf;
                        cd->cbuf = sd->cbuf;
                    }
                }
            }
        }

        RUNTIME_LOG("[SifRegisterRpc] sid=0x" << std::hex << sid << " sd=0x" << sdPtr << std::dec);
        setReturnS32(ctx, 0);
    }

    void SifCheckStatRpc(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        uint32_t clientPtr = getRegU32(ctx, 4);
        std::lock_guard<std::mutex> lock(g_rpc_mutex);
        auto it = g_rpc_clients.find(clientPtr);
        if (it == g_rpc_clients.end())
        {
            setReturnS32(ctx, 0);
            return;
        }
        setReturnS32(ctx, it->second.busy ? 1 : 0);
    }

    void SifSetRpcQueue(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        uint32_t qdPtr = getRegU32(ctx, 4);
        int threadId = static_cast<int>(getRegU32(ctx, 5));

        t_SifRpcDataQueue *qd = reinterpret_cast<t_SifRpcDataQueue *>(getMemPtr(rdram, qdPtr));
        if (!qd)
        {
            setReturnS32(ctx, -1);
            return;
        }

        qd->thread_id = threadId;
        qd->active = 0;
        qd->link = 0;
        qd->start = 0;
        qd->end = 0;
        qd->next = 0;

        {
            std::lock_guard<std::mutex> lock(g_rpc_mutex);
            if (!g_rpc_active_queue)
            {
                g_rpc_active_queue = qdPtr;
            }
            else
            {
                uint32_t curPtr = g_rpc_active_queue;
                for (int guard = 0; guard < 1024 && curPtr; ++guard)
                {
                    if (curPtr == qdPtr)
                        break;
                    t_SifRpcDataQueue *cur = reinterpret_cast<t_SifRpcDataQueue *>(getMemPtr(rdram, curPtr));
                    if (!cur)
                        break;
                    if (!cur->next)
                    {
                        cur->next = qdPtr;
                        break;
                    }
                    curPtr = cur->next;
                }
            }
        }

        setReturnS32(ctx, 0);
    }

    void SifRemoveRpcQueue(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        uint32_t qdPtr = getRegU32(ctx, 4);
        if (!qdPtr)
        {
            setReturnU32(ctx, 0);
            return;
        }

        std::lock_guard<std::mutex> lock(g_rpc_mutex);
        if (!g_rpc_active_queue)
        {
            setReturnU32(ctx, 0);
            return;
        }

        if (g_rpc_active_queue == qdPtr)
        {
            t_SifRpcDataQueue *qd = reinterpret_cast<t_SifRpcDataQueue *>(getMemPtr(rdram, qdPtr));
            g_rpc_active_queue = qd ? qd->next : 0;
            setReturnU32(ctx, qdPtr);
            return;
        }

        uint32_t curPtr = g_rpc_active_queue;
        for (int guard = 0; guard < 1024 && curPtr; ++guard)
        {
            t_SifRpcDataQueue *cur = reinterpret_cast<t_SifRpcDataQueue *>(getMemPtr(rdram, curPtr));
            if (!cur)
                break;
            if (cur->next == qdPtr)
            {
                t_SifRpcDataQueue *rem = reinterpret_cast<t_SifRpcDataQueue *>(getMemPtr(rdram, qdPtr));
                cur->next = rem ? rem->next : 0;
                setReturnU32(ctx, qdPtr);
                return;
            }
            curPtr = cur->next;
        }

        setReturnU32(ctx, 0);
    }

    void SifRemoveRpc(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        uint32_t sdPtr = getRegU32(ctx, 4);
        uint32_t qdPtr = getRegU32(ctx, 5);

        t_SifRpcDataQueue *qd = reinterpret_cast<t_SifRpcDataQueue *>(getMemPtr(rdram, qdPtr));
        if (!qd || !sdPtr)
        {
            setReturnU32(ctx, 0);
            return;
        }

        std::lock_guard<std::mutex> lock(g_rpc_mutex);

        if (qd->link == sdPtr)
        {
            t_SifRpcServerData *sd = reinterpret_cast<t_SifRpcServerData *>(getMemPtr(rdram, sdPtr));
            qd->link = sd ? sd->link : 0;
            if (sd)
                sd->link = 0;
            setReturnU32(ctx, sdPtr);
            return;
        }

        uint32_t curPtr = qd->link;
        for (int guard = 0; guard < 1024 && curPtr; ++guard)
        {
            t_SifRpcServerData *cur = reinterpret_cast<t_SifRpcServerData *>(getMemPtr(rdram, curPtr));
            if (!cur)
                break;
            if (cur->link == sdPtr)
            {
                t_SifRpcServerData *sd = reinterpret_cast<t_SifRpcServerData *>(getMemPtr(rdram, sdPtr));
                cur->link = sd ? sd->link : 0;
                if (sd)
                    sd->link = 0;
                setReturnU32(ctx, sdPtr);
                return;
            }
            curPtr = cur->link;
        }

        setReturnU32(ctx, 0);
    }

    void sceSifCallRpc(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        SifCallRpc(rdram, ctx, runtime);
    }

    void sceSifSendCmd(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        uint32_t cid = getRegU32(ctx, 4);
        uint32_t packetAddr = getRegU32(ctx, 5);
        uint32_t packetSize = getRegU32(ctx, 6);
        uint32_t srcExtra = getRegU32(ctx, 7);

        uint32_t sp = getRegU32(ctx, 29);
        uint32_t destExtra = 0;
        uint32_t sizeExtra = 0;
        readStackU32(rdram, sp, 0x10, destExtra);
        readStackU32(rdram, sp, 0x14, sizeExtra);

        if (sizeExtra > 0 && srcExtra && destExtra)
        {
            rpcCopyToRdram(rdram, destExtra, srcExtra, sizeExtra);
        }

        static int logCount = 0;
        if (logCount < 5)
        {
            RUNTIME_LOG("[sceSifSendCmd] cid=0x" << std::hex << cid
                                                 << " packet=0x" << packetAddr
                                                 << " psize=0x" << packetSize
                                                 << " extra=0x" << destExtra << std::dec << std::endl);
            ++logCount;
        }

        // Return non-zero on success.
        setReturnS32(ctx, 1);
    }

    void sceRpcGetPacket(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        uint32_t queuePtr = getRegU32(ctx, 4);
        setReturnS32(ctx, static_cast<int32_t>(queuePtr));
    }
}
