#pragma once
// Private implementation API. No public VU class fields or headers change.
#include <cstdint>

struct VU1State;
class GS;
class PS2Memory;

namespace vu_specialized {
struct Invocation {
    VU1State& state;
    uint8_t* data;
    uint32_t dataBytes;
    GS& gs;
    PS2Memory* memory; // May be null: original interpreter supports this.
    bool& branchPending;
    uint32_t& branchTarget;
    uint32_t remainingPairs;
    void* interpreter;
    // Created inside VU1Interpreter::run to retain exact private C++ handlers.
    void (*genericUpper)(void*, uint32_t upper);
    void (*genericLower)(void*, uint32_t lower, uint8_t*, uint32_t, GS&, PS2Memory*, uint32_t upper);
};

// Adaptor for existing generated template<class Generic> block implementations.
// A stack value, not std::function; no allocation or per-pair code comparison.
struct GenericFallback {
    Invocation& invocation;
    void operator()(uint32_t lower, uint32_t upper, bool isUpper) const {
        if (isUpper) invocation.genericUpper(invocation.interpreter, upper);
        else invocation.genericLower(invocation.interpreter, lower,
            invocation.data, invocation.dataBytes, invocation.gs, invocation.memory, upper);
    }
};

struct Block {
    uint32_t instructionPairs;
    // Must complete exactly instructionPairs. No partial execution/refusal.
    // Preserve original per-pair scheduling, zero-register invariants, PC,
    // branchPending/branchTarget, arithmetic fallbacks and ordered side effects.
    // Registered blocks contain no E pair or XGKICK; generic code handles them.
    uint32_t (*execute)(Invocation&);
};

struct Program {
    const uint8_t* exactCodeImage;
    uint32_t codeBytes;
    uint32_t dataBytes;
    // Dense array of codeBytes/8 entries, null except complete block entries.
    const Block* const* entryBlocks;
};

struct ProgramTable {
    const Program* programs;
    uint32_t count;
};

// Publish immutable caller-owned program/table/image storage before runtime init.
// All storage, including replaced tables, must live until every VU call ends.
// Shared first-pair images are allowed. Exact duplicate images with identical
// code/data dimensions are rejected. Registration derives distinguishing words;
// these only reject candidates, and a final comparison admits one. The default
// API compares the complete bank; the explicit extent API below covers only
// a prefix and rejects blocks outside it.
// There are 16 immutable metadata snapshots, each supporting at most 64 programs.
// Null clears without consuming a slot. Identical metadata re-publication reuses
// a snapshot; exhaustion rejects registration and preserves the active table.
// All borrowed tables/images/blocks remain immutable for their active VU calls;
// the selector owns no game image and no mutable-upload identity cache.
// Null clears the registry. Failed validation leaves the prior table unchanged.
bool registerProgramTable(const ProgramTable*) noexcept;
// Opt-in prefix coverage for block specialization. Every registered block must
// fit entirely inside comparedBytes. Bytes outside it ALWAYS execute through
// the interpreter, unless a native loop separately proves its entire body is
// covered. This is not permission to execute a whole-program AOT from a prefix.
bool registerProgramTableCodeExtent(const ProgramTable*, uint32_t comparedBytes) noexcept;
uint32_t codeComparisonBytes(const Program*) noexcept;
uint32_t registeredProgramCount() noexcept;

// One call per synchronous launch. Requires code stability for the whole launch,
// including its generic XGKICK callbacks. Caller serializes concurrent/reentrant MPG writes; this API
// creates no async VU/MPG lifetime protocol and never caches mutable code pointers.
const Program* selectProgram(const uint8_t* code, uint32_t codeBytes,
    const uint8_t* data, uint32_t dataBytes, bool captureActive) noexcept;
}
