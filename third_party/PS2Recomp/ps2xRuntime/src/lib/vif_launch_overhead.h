#pragma once
// Private, opt-in diagnostics. No public runtime header or class changes.
#include <array>
#include <chrono>
#include <cstdint>

namespace vif_launch_overhead {
using Clock = std::chrono::steady_clock;
using IdentityProvider = bool (*)(const void*, uint64_t& generation, uint64_t& sha256Prefix64) noexcept;
void setIdentityProvider(IdentityProvider) noexcept;
bool active() noexcept;
constexpr unsigned StageCount = 11;
enum Stage : unsigned {
    XgkickPrep = 0, XgkickSubmit = 1, GsPacketAllocationCopy = 2,
    GsQueueLock = 3, GsQueueWait = 4, ArbiterAllocationZero = 5,
    ArbiterCopy = 6, ArbiterPush = 7, ArbiterSort = 8, ArbiterDispatch = 9, GsPushNotify = 10
};
void recordStage(unsigned, uint64_t ns, uint64_t bytes) noexcept;
void recordVu(uint64_t ns, uint32_t pairs, bool capped) noexcept;
void recordProgramObserver(uint64_t ns) noexcept;
void recordParse(uint64_t ns, uint64_t lockNs) noexcept;
void recordCommand(uint8_t opcode, uint64_t ns, uint64_t nestedLaunchNs) noexcept;
uint64_t nestedLaunchNs() noexcept;

class DmaScope {
    void* impl_ = nullptr;
public:
    DmaScope(); // Construct only inside an already selected bounded kick.
    ~DmaScope();
    DmaScope(const DmaScope&) = delete;
    DmaScope& operator=(const DmaScope&) = delete;
    void complete(uint32_t kickNumber, uint64_t kickStartNs, uint64_t kickWallUs) noexcept;
};

class LaunchScope {
public: // Implementation-only TLS accounting; not a runtime public class.
    const void* memoryIdentity;
    uint64_t codeFirstPair = 0;
    uint32_t codeBytes, startPc, maxPairs, itop;
    uint64_t bodyNs = 0, pairs = 0, bodyCalls = 0, capped = 0, programObserverNs = 0;
    std::array<uint64_t, StageCount> stageNs{}, stageCalls{}, stageBytes{};
    Clock::time_point started;
    LaunchScope* previous = nullptr;
    bool returned = false;
    LaunchScope(const void*, const uint8_t* code, uint32_t codeBytes,
        uint32_t startPc, uint32_t maxPairs, uint32_t itop);
    ~LaunchScope();
    LaunchScope(const LaunchScope&) = delete;
    LaunchScope& operator=(const LaunchScope&) = delete;
};

inline uint64_t durationNs(Clock::time_point begin) noexcept {
    return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - begin).count());
}

class ProgramObserverScope {
    bool enabled_;
    Clock::time_point started_{};
public:
    explicit ProgramObserverScope(bool enabled) : enabled_(enabled) {
        if (enabled_) started_ = Clock::now();
    }
    ~ProgramObserverScope() { if (enabled_) recordProgramObserver(durationNs(started_)); }
};

class ParseScope {
    bool enabled_;
    Clock::time_point started_{};
    uint64_t lockNs_ = 0;
public:
    explicit ParseScope(bool enabled) : enabled_(enabled) {
        if (enabled_) started_ = Clock::now();
    }
    void lockAcquired() noexcept { if (enabled_) lockNs_ = durationNs(started_); }
    ~ParseScope() { if (enabled_) recordParse(durationNs(started_), lockNs_); }
};

class CommandScope {
    bool enabled_;
    uint8_t opcode_;
    Clock::time_point started_{};
    uint64_t nestedBefore_ = 0;
public:
    CommandScope(bool enabled, uint8_t opcode) : enabled_(enabled), opcode_(opcode) {
        if (enabled_) { nestedBefore_ = nestedLaunchNs(); started_ = Clock::now(); }
    }
    ~CommandScope() {
        if (enabled_) recordCommand(opcode_, durationNs(started_), nestedLaunchNs() - nestedBefore_);
    }
};
}
