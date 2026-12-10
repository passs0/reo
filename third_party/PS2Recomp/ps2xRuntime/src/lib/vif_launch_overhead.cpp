#include "vif_launch_overhead.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <memory>

namespace vif_launch_overhead {
namespace {
struct ProgramWork {
    bool identityKnown = false, overflow = false;
    uint64_t firstPair = 0, shaPrefix = 0, generationMin = UINT64_MAX, generationMax = 0;
    uint32_t codeBytes = 0, firstPc = 0, lastPc = 0;
    uint64_t launches = 0, returned = 0, wrapperNs = 0, bodyNs = 0, programObserverNs = 0;
    uint64_t pairs = 0, bodyCalls = 0, capped = 0;
    std::array<uint64_t, StageCount> stageNs{}, stageCalls{}, stageBytes{};
};
struct Work {
    Work* previous = nullptr;
    LaunchScope* previousLaunch = nullptr;
    std::array<ProgramWork, 16> programs{};
    ProgramWork overflow{};
    uint32_t used = 0;
    uint64_t launchNs = 0, launches = 0, parserNs = 0, parserCalls = 0, streamLockNs = 0;
    uint64_t setupNs = 0, identityProviderNs = 0;
    std::array<uint64_t, 128> commandNs{}, commandCalls{}, commandLaunchNs{};
    std::array<uint64_t, StageCount> stageNs{}, stageCalls{}, stageBytes{};
};
thread_local Work* currentWork = nullptr;
thread_local LaunchScope* currentLaunch = nullptr;
std::atomic<IdentityProvider> identityProvider{nullptr};

void printProgram(const ProgramWork& p, uint32_t kick, uint64_t startNs) noexcept {
    if (!p.launches) return;
    const uint64_t nestedXg = p.stageNs[XgkickPrep] + p.stageNs[XgkickSubmit];
    std::fprintf(stderr, "[VIF-LAUNCH-PROGRAM] kick_n=%u kick_ns=%llu overflow=%u identity_known=%u code_first_pair=%016llx sha256_prefix64=%016llx generation_min=%llu generation_max=%llu code_bytes=%u first_pc=%04x last_pc=%04x launches=%llu returned=%llu wrapper_ns=%llu vu_body_ns=%llu wrapper_outside_vu_ns=%llu code_observer_ns=%llu wrapper_other_ns=%llu vu_non_xgkick_ns=%llu actual_pairs=%llu vu_body_calls=%llu capped=%llu\n",
        kick, static_cast<unsigned long long>(startNs), unsigned(p.overflow), unsigned(p.identityKnown),
        static_cast<unsigned long long>(p.firstPair), static_cast<unsigned long long>(p.shaPrefix),
        static_cast<unsigned long long>(p.identityKnown ? p.generationMin : 0),
        static_cast<unsigned long long>(p.generationMax), p.codeBytes, p.firstPc, p.lastPc,
        static_cast<unsigned long long>(p.launches), static_cast<unsigned long long>(p.returned),
        static_cast<unsigned long long>(p.wrapperNs), static_cast<unsigned long long>(p.bodyNs),
        static_cast<unsigned long long>(p.wrapperNs >= p.bodyNs ? p.wrapperNs - p.bodyNs : 0),
        static_cast<unsigned long long>(p.programObserverNs),
        static_cast<unsigned long long>(p.wrapperNs >= p.bodyNs + p.programObserverNs ? p.wrapperNs - p.bodyNs - p.programObserverNs : 0),
        static_cast<unsigned long long>(p.bodyNs >= nestedXg ? p.bodyNs - nestedXg : 0),
        static_cast<unsigned long long>(p.pairs), static_cast<unsigned long long>(p.bodyCalls),
        static_cast<unsigned long long>(p.capped));
    for (unsigned stage = 0; stage < StageCount; ++stage)
        if (p.stageCalls[stage]) std::fprintf(stderr,
            "[VIF-LAUNCH-STAGE] kick_n=%u identity_known=%u sha256_prefix64=%016llx code_first_pair=%016llx overflow=%u stage=%u calls=%llu ns=%llu bytes=%llu\n",
            kick, unsigned(p.identityKnown), static_cast<unsigned long long>(p.shaPrefix),
            static_cast<unsigned long long>(p.firstPair), unsigned(p.overflow), stage,
            static_cast<unsigned long long>(p.stageCalls[stage]),
            static_cast<unsigned long long>(p.stageNs[stage]), static_cast<unsigned long long>(p.stageBytes[stage]));
}
}

void setIdentityProvider(IdentityProvider provider) noexcept { identityProvider.store(provider, std::memory_order_release); }
bool active() noexcept { return currentWork != nullptr; }
uint64_t nestedLaunchNs() noexcept { return currentWork ? currentWork->launchNs : 0; }

DmaScope::DmaScope() {
    const auto started = Clock::now();
    auto work = std::make_unique<Work>();
    work->previous = currentWork;
    work->previousLaunch = currentLaunch;
    work->setupNs = durationNs(started);
    currentWork = work.get();
    currentLaunch = nullptr;
    impl_ = work.release();
}
DmaScope::~DmaScope() {
    auto* work = static_cast<Work*>(impl_);
    if (work) { currentWork = work->previous; currentLaunch = work->previousLaunch; delete work; }
}
void DmaScope::complete(uint32_t kick, uint64_t startNs, uint64_t wallUs) noexcept {
    const auto* w = static_cast<const Work*>(impl_);
    if (!w) return;
    std::fprintf(stderr, "[VIF-LAUNCH-DMA] kick_n=%u kick_ns=%llu kick_wall_us=%llu launches=%llu programs=%u parser_calls=%llu parser_ns=%llu stream_lock_ns=%llu launch_wrapper_ns=%llu collector_setup_ns=%llu identity_provider_ns=%llu clock_overhead_subtracted=0\n",
        kick, static_cast<unsigned long long>(startNs), static_cast<unsigned long long>(wallUs),
        static_cast<unsigned long long>(w->launches), w->used,
        static_cast<unsigned long long>(w->parserCalls), static_cast<unsigned long long>(w->parserNs),
        static_cast<unsigned long long>(w->streamLockNs), static_cast<unsigned long long>(w->launchNs),
        static_cast<unsigned long long>(w->setupNs), static_cast<unsigned long long>(w->identityProviderNs));
    for (const auto& p : w->programs) printProgram(p, kick, startNs);
    printProgram(w->overflow, kick, startNs);
    for (unsigned stage = 0; stage < StageCount; ++stage) if (w->stageCalls[stage])
        std::fprintf(stderr, "[VIF-LAUNCH-DMA-STAGE] kick_n=%u stage=%u calls=%llu ns=%llu bytes=%llu\n",
            kick, stage, static_cast<unsigned long long>(w->stageCalls[stage]),
            static_cast<unsigned long long>(w->stageNs[stage]), static_cast<unsigned long long>(w->stageBytes[stage]));
    for (unsigned opcode = 0; opcode < 128; ++opcode) if (w->commandCalls[opcode])
        std::fprintf(stderr, "[VIF-LAUNCH-COMMAND] kick_n=%u opcode=%02x calls=%llu ns=%llu nested_launch_ns=%llu outside_launch_ns=%llu\n",
            kick, opcode, static_cast<unsigned long long>(w->commandCalls[opcode]),
            static_cast<unsigned long long>(w->commandNs[opcode]),
            static_cast<unsigned long long>(w->commandLaunchNs[opcode]),
            static_cast<unsigned long long>(w->commandNs[opcode] >= w->commandLaunchNs[opcode] ?
                w->commandNs[opcode] - w->commandLaunchNs[opcode] : 0));
}

LaunchScope::LaunchScope(const void* owner, const uint8_t* code, uint32_t bytes,
    uint32_t pc, uint32_t budget, uint32_t top)
    : memoryIdentity(owner), codeBytes(bytes), startPc(pc), maxPairs(budget), itop(top), started(Clock::now()) {
    if (code && bytes >= sizeof(codeFirstPair)) std::memcpy(&codeFirstPair, code, sizeof(codeFirstPair));
    previous = currentLaunch;
    currentLaunch = this;
}
LaunchScope::~LaunchScope() {
    const uint64_t wrapperNs = durationNs(started);
    currentLaunch = previous;
    auto* w = currentWork;
    if (!w) return;
    uint64_t generation = 0, hash = 0;
    bool known = false;
    if (const auto provider = identityProvider.load(std::memory_order_acquire)) {
        const auto identityStart = Clock::now();
        known = provider(memoryIdentity, generation, hash);
        w->identityProviderNs += durationNs(identityStart);
    }
    ProgramWork* p = nullptr;
    for (uint32_t i = 0; i < w->used; ++i) {
        auto& candidate = w->programs[i];
        if (candidate.identityKnown == known && candidate.codeBytes == codeBytes &&
            (known ? candidate.shaPrefix == hash : candidate.firstPair == codeFirstPair)) { p = &candidate; break; }
    }
    if (!p && w->used < w->programs.size()) {
        p = &w->programs[w->used++];
        p->identityKnown = known; p->shaPrefix = hash; p->firstPair = codeFirstPair;
        p->codeBytes = codeBytes; p->firstPc = startPc;
    }
    if (!p) { p = &w->overflow; p->overflow = true; }
    ++p->launches; p->returned += unsigned(returned); p->wrapperNs += wrapperNs;
    p->lastPc = startPc; p->bodyNs += bodyNs; p->pairs += pairs; p->bodyCalls += bodyCalls; p->capped += capped;
    p->programObserverNs += programObserverNs;
    if (known && !p->overflow) {
        p->generationMin = std::min(p->generationMin, generation);
        p->generationMax = std::max(p->generationMax, generation);
    }
    for (unsigned i = 0; i < StageCount; ++i) {
        p->stageNs[i] += stageNs[i]; p->stageCalls[i] += stageCalls[i]; p->stageBytes[i] += stageBytes[i];
    }
    ++w->launches; w->launchNs += wrapperNs;
}

void recordStage(unsigned stage, uint64_t ns, uint64_t bytes) noexcept {
    if (!currentWork || stage >= StageCount) return;
    currentWork->stageNs[stage] += ns; ++currentWork->stageCalls[stage]; currentWork->stageBytes[stage] += bytes;
    if (auto* launch = currentLaunch) {
        launch->stageNs[stage] += ns; ++launch->stageCalls[stage]; launch->stageBytes[stage] += bytes;
    }
}
void recordVu(uint64_t ns, uint32_t pairs, bool capped) noexcept {
    if (auto* launch = currentLaunch) {
        launch->bodyNs += ns; launch->pairs += pairs; ++launch->bodyCalls; launch->capped += unsigned(capped);
    }
}
void recordProgramObserver(uint64_t ns) noexcept {
    if (auto* launch = currentLaunch) launch->programObserverNs += ns;
}
void recordParse(uint64_t ns, uint64_t lockNs) noexcept {
    if (auto* w = currentWork) { ++w->parserCalls; w->parserNs += ns; w->streamLockNs += lockNs; }
}
void recordCommand(uint8_t opcode, uint64_t ns, uint64_t nestedLaunch) noexcept {
    if (auto* w = currentWork; w && opcode < 128u) {
        ++w->commandCalls[opcode]; w->commandNs[opcode] += ns; w->commandLaunchNs[opcode] += nestedLaunch;
    }
}
}
