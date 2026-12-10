#pragma once
#include "runtime/ps2_memory.h"
#include <array>
#include <atomic>
#include <mutex>

// Private CPU/event front authority. Never hold this across a GPU call/drain.
inline std::mutex g_gsPrivFrontMutex;
inline std::atomic<uint64_t> g_gsPrivResetEpoch{1};
inline uint64_t gsPrivCurrentEpoch() {
    return g_gsPrivResetEpoch.load(std::memory_order_acquire);
}

// Implementation-only access policy. Public GSRegisters layout remains intact.
inline uint64_t gsPrivLoad(uint64_t& word) {
    return std::atomic_ref<uint64_t>(word).load(std::memory_order_acquire);
}
inline void gsPrivStore(uint64_t& word, uint64_t value) {
    std::atomic_ref<uint64_t>(word).store(value, std::memory_order_release);
}
template<class F> inline uint64_t gsPrivUpdate(uint64_t& word, F update) {
    auto atom = std::atomic_ref<uint64_t>(word);
    uint64_t old = atom.load(std::memory_order_relaxed), next;
    do { next = update(old); }
    while (!atom.compare_exchange_weak(old, next, std::memory_order_acq_rel,
                                      std::memory_order_relaxed));
    return next;
}
inline uint64_t gsPrivWriteLane(uint64_t& word, unsigned lane, unsigned width,
                               uint64_t value, bool csr) {
    const uint64_t mask = width == 8 ? ~uint64_t(0) : ((uint64_t(1) << (width*8))-1) << (lane*8);
    const uint64_t bits = (value << (lane*8)) & mask;
    return gsPrivUpdate(word, [=](uint64_t old) {
        const uint64_t status = csr ? uint64_t(3) & mask : 0;
        return ((old & ~mask) | (bits & ~status) | (old & status)) & ~(bits & status);
    });
}
inline std::array<uint64_t*,19> gsPrivWords(GSRegisters& gs) {
    return {&gs.pmode,&gs.smode1,&gs.smode2,&gs.srfsh,&gs.synch1,&gs.synch2,
        &gs.syncv,&gs.dispfb1,&gs.display1,&gs.dispfb2,&gs.display2,&gs.extbuf,
        &gs.extdata,&gs.extwrite,&gs.bgcolor,&gs.csr,&gs.imr,&gs.busdir,&gs.siglblid};
}
inline std::array<uint64_t,19> gsPrivSnapshot(GSRegisters& gs) {
    std::array<uint64_t,19> result{};
    auto words = gsPrivWords(gs);
    for (size_t i=0;i<words.size();++i) result[i]=gsPrivLoad(*words[i]);
    return result;
}
inline void gsPrivPublish(GSRegisters& gs, const std::array<uint64_t,19>& values) {
    auto words = gsPrivWords(gs);
    for (size_t i=0;i<words.size();++i) gsPrivStore(*words[i],values[i]);
}
// Absolute GS CSR offset and exact CPU input. Status bits 0..4 are W1C;
// other writes do not replace CSR. RESET immediately retires the old epoch.
inline uint64_t gsPrivCsrInput(uint32_t offset, unsigned width, uint64_t value) {
    if (offset < 0x1000u || offset >= 0x1008u ||
        (width != 1u && width != 2u && width != 4u && width != 8u) ||
        width > 8u - (offset - 0x1000u)) return 0;
    const unsigned shift = (offset - 0x1000u) * 8u;
    const uint64_t inputMask = width == 8u ? ~uint64_t(0) : (uint64_t(1) << (width * 8u)) - 1u;
    return (value & inputMask) << shift;
}
// Caller holds the front mutex. Used only for queue->front RESET insertion.
inline bool gsPrivCpuCsrWriteLocked(GSRegisters& gs, uint32_t offset, unsigned width, uint64_t value) {
    const uint64_t input = gsPrivCsrInput(offset, width, value);
    if (input & (uint64_t(1) << 9u)) {
        std::array<uint64_t,19> reset{};
        reset[15] = 0x551B4000ull;
        reset[16] = 0x7F00ull;
        gsPrivPublish(gs, reset);
        g_gsPrivResetEpoch.fetch_add(1u, std::memory_order_release);
        return true;
    }
    gsPrivUpdate(gs.csr, [input](uint64_t old) { return old & ~(input & 0x1Full); });
    return false;
}
inline bool gsPrivCpuCsrWrite(GSRegisters& gs, uint32_t offset, unsigned width, uint64_t value) {
    std::lock_guard<std::mutex> lock(g_gsPrivFrontMutex);
    return gsPrivCpuCsrWriteLocked(gs, offset, width, value);
}
inline void gsPrivFieldTick(GSRegisters& gs) {
    std::lock_guard<std::mutex> lock(g_gsPrivFrontMutex);
    gsPrivUpdate(gs.csr, [](uint64_t old) { return (old ^ (uint64_t(1) << 13u)) | (uint64_t(1) << 3u); });
}
// Returns an IRQ request; caller raises it only after this short mutex is released.
inline bool gsPrivCpuImrWrite(GSRegisters& gs, uint32_t offset, unsigned width, uint64_t value) {
    if (offset < 0x1010u || offset >= 0x1018u ||
        (width != 1u && width != 2u && width != 4u && width != 8u) ||
        width > 8u - (offset - 0x1010u)) return false;
    const unsigned shift = (offset - 0x1010u) * 8u;
    const uint64_t mask = width == 8u ? ~uint64_t(0) : ((uint64_t(1) << (width * 8u)) - 1u) << shift;
    const uint64_t bits = (value << shift) & mask;
    std::lock_guard<std::mutex> lock(g_gsPrivFrontMutex);
    const uint64_t old = gsPrivLoad(gs.imr);
    const uint64_t next = (((old & ~mask) | bits) & 0x1F00ull) | 0x6000ull;
    gsPrivStore(gs.imr, next);
    return (gsPrivLoad(gs.csr) & 0x1Full & ((old & ~next) >> 8u)) != 0;
}
