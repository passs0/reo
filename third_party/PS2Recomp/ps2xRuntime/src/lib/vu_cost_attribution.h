#pragma once
// Private opt-in bounded diagnostics; no public runtime class fields.
#include <cstdint>
namespace vu_specialized {struct Program;}
namespace vu_cost_attribution {
struct Snapshot {uint64_t prepNs=0u,submitNs=0u;};
class DmaScope {
 void* impl_=nullptr;
public:
 explicit DmaScope(bool boundedKickSelected) noexcept;
 ~DmaScope() noexcept;
 DmaScope(const DmaScope&)=delete;
 DmaScope& operator=(const DmaScope&)=delete;
 void complete(uint32_t kickNumber) noexcept;
};
bool configured() noexcept;
bool active() noexcept;
Snapshot beginLaunch() noexcept;
// Feed ONLY already-measured existing stage0/1 deltas. No clocks here.
void recordStage(unsigned stage,uint64_t ns) noexcept;
// Use the EXISTING full-run clock result/nativeattempt duration, once per launch.
// key is the exact legacy Program* selected by the real full-image selector;
// unknown firstPair is a coarse bucket ONLY, never collision-free identity.
void recordRun(const vu_specialized::Program* key,uint64_t unknownFirstPair,
 uint32_t startPC,Snapshot begin,uint64_t wallNs,uint64_t nativeNs,uint32_t pairs,
 uint64_t nativePairs,uint64_t matchedPairs,uint64_t nativeLoops,uint64_t attempts) noexcept;
}
