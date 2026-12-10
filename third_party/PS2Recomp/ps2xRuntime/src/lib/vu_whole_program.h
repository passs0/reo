#pragma once
// Private runtime implementation API. No public VU header or class layout changes.
#include <cstdint>
struct VU1State;class GS;class PS2Memory;
namespace vu_whole_program {
struct Invocation {
    VU1State& state;uint8_t* data;uint32_t dataBytes;GS& gs;PS2Memory* memory;
    uint32_t maxPairs;void* interpreter;
    void (*genericUpper)(void*,uint32_t);
    void (*genericLower)(void*,uint32_t,uint8_t*,uint32_t,GS&,PS2Memory*,uint32_t);
};
struct Result {uint32_t executedPairs;bool ended,bounds;};
struct Program {
    const uint8_t* code;uint32_t codeBytes,dataBytes;
    const uint32_t* entryPcs;uint32_t entryCount;
    Result (*execute)(Invocation&);
};
struct Table {const Program* programs;uint32_t count;};
// Table, images, entries, executors and replaced tables must outlive all VU calls.
// Current ABI preserves existing paired-interpreter semantics, not a new hardware
// pipeline model. Whole executors include E/XGKICK and every reached control edge.
bool registerProgramTable(const Table*) noexcept;
uint32_t registeredProgramCount() noexcept;
// Full immutable image equality once per launch; no mutable-pointer cache.
// State must be disjoint from code/data before any specialized mutation.
// Caller serializes MPG and excludes code changes/reentrant MPG during execution.
// Unknown image/start, alias, size or active capture keeps the existing runtime.
const Program* selectProgram(const uint8_t* code,uint32_t codeBytes,
    const uint8_t* data,uint32_t dataBytes,uint32_t startPc,bool captureActive,const VU1State* state) noexcept;
}
