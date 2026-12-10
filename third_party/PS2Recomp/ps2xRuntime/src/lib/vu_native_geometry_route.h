#pragma once
// Private runtime extension. Public VU class/header/layout remains unchanged.
#include "vu_specialized_route.h"
namespace vu_native_geometry {
struct Result { uint32_t pairs=0,vertices=0; };
struct Exit {uint32_t pc,target;};
inline constexpr uint32_t maxLegalExits=16u;
struct DynamicLoop {
    uint32_t firstPC,lastPC,minPairs; // Inclusive legal body span; no E or XGKICK.
    // minPairs is a cheap admission-budget threshold, not a consumed-pair lower
    // bound: rigid loop reserves80 but a complete clipped vertex consumes78.
    // Zero means complete refusal BEFORE mutation. Positive means exact completed
    // iteration prefix with complete state/data/PC/branch residue and no callbacks.
    // Must not consume E or XGKICK, exceed remainingPairs, or return pending E/branch.
    Result (*execute)(vu_specialized::Invocation&);
    // Optional borrowed immutable return metadata. Default aggregate fields keep
    // every existing four-field initializer and strict complete-prefix behavior.
    // When present, ONLY these (PC,branchTarget) pairs are legal positive exits.
    // PC is any aligned position within this exact image; target stays in body.
    // The game owner proves semantic exits; metadata grants no E/XGKICK callback.
    const Exit* legalExits=nullptr;
    uint32_t legalExitCount=0u;
};
inline bool exitAllowed(const DynamicLoop& loop,uint32_t pc,uint32_t target) noexcept {
    if(!loop.legalExitCount)
        return !loop.legalExits && target==loop.lastPC &&
            (pc==loop.firstPC||pc==loop.lastPC+8u);
    if(!loop.legalExits||loop.legalExitCount>maxLegalExits)return false;
    for(uint32_t i=0u;i<loop.legalExitCount;++i)
        if(loop.legalExits[i].pc==pc&&loop.legalExits[i].target==target)return true;
    return false;
}
struct Program {
    const vu_specialized::Program* legacyProgram;
    const DynamicLoop* const* entryLoops; // codeBytes/8 entries, normally sparse.
};
struct ProgramTable {const Program* programs;uint32_t count;};
// Publish immutable caller-owned table/legacy program/images/entry arrays before
// runtime initialization. Every replaced object, including exit arrays, must live
// until all VU calls end. Exits must be aligned/in-image, targets inside the body.
// Invalid/duplicate/over-bound exits reject publication and retain the old table.
// Registration is not concurrent mutation permission. No hidden native defaults.
bool registerProgramTable(const ProgramTable*) noexcept;
uint32_t registeredProgramCount() noexcept;
// Once per synchronous launch AFTER existing full-image legacy selection. Adds
// state/CODE and state/data disjointness, capture exclusion, immutable key matching.
// Code/data stability includes any later generic callbacks; no async MPG promise.
const Program* selectProgram(const vu_specialized::Program*,const uint8_t* code,
    uint32_t codeBytes,const uint8_t* data,uint32_t dataBytes,
    const VU1State* state,bool captureActive) noexcept;
}
