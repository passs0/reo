#pragma once
#include <cstdint>
namespace vu_program_collection {
void recordMpg(const void* memoryIdentity, const uint8_t* code, uint32_t codeBytes,
    uint32_t destinationByte, uint32_t instructionCount,
    const uint8_t* payload, uint32_t payloadBytes) noexcept;
void recordLaunch(const void* memoryIdentity, const uint8_t* code, uint32_t codeBytes,
    uint32_t startPc, uint32_t maxPairs, uint32_t itop) noexcept;
// Diagnostic join key only: hash is the first64bits of the full SHA256 image ID.
bool currentIdentity(const void* memoryIdentity, uint64_t& generation,
    uint64_t& hash) noexcept;
}
