#include "vu_specialized_route.h"
#include <atomic>
#include <algorithm>
#include <array>
#include <mutex>
#include <cstring>
#include <limits>

namespace vu_specialized {
namespace {
constexpr uint32_t maxPrograms = 64u;
constexpr uint32_t maxSnapshots = 16u;
struct WordFilter { uint32_t offset = 0u, value = 0u; };
struct ProgramIndex {
    const Program* program = nullptr;
    const uint8_t* image = nullptr;
    const Block* const* entries = nullptr;
    uint64_t prefix = 0u;
    uint32_t codeBytes = 0u, dataBytes = 0u, comparedBytes = 0u, filterCount = 0u;
    std::array<WordFilter, maxPrograms - 1u> filters{};
};
struct RegistrySnapshot {
    const ProgramTable* table = nullptr;
    uint32_t count = 0u;
    std::array<ProgramIndex, maxPrograms> programs{};
};
// Startup publication only. Storage never moves or gets overwritten, so a
// launch holding a previous snapshot remains safe after a table replacement.
// No registration allocation, per-launch lock, hash, refcount or reclamation.
std::array<RegistrySnapshot, maxSnapshots> snapshots{};
uint32_t usedSnapshots = 0u;
std::mutex registrationMutex;
std::atomic<const RegistrySnapshot*> publishedSnapshot{nullptr};

uint32_t wordAt(const uint8_t* code, uint32_t offset) noexcept {
    uint32_t word;
    std::memcpy(&word, code + offset, sizeof(word));
    return word;
}

bool addFilter(ProgramIndex& p, uint32_t offset) noexcept {
    for (uint32_t i = 0u; i < p.filterCount; ++i)
        if (p.filters[i].offset == offset) return true;
    if (p.filterCount == p.filters.size()) return false;
    p.filters[p.filterCount++] = {offset, wordAt(p.image, offset)};
    return true;
}

bool sameSnapshot(const RegistrySnapshot& a, const RegistrySnapshot& b) noexcept {
    if (a.table != b.table || a.count != b.count) return false;
    for (uint32_t i = 0u; i < a.count; ++i) {
        const auto& x = a.programs[i];
        const auto& y = b.programs[i];
        if (x.program != y.program || x.image != y.image || x.entries != y.entries ||
            x.prefix != y.prefix || x.codeBytes != y.codeBytes || x.dataBytes != y.dataBytes ||
            x.comparedBytes != y.comparedBytes ||
            x.filterCount != y.filterCount) return false;
        for (uint32_t j = 0u; j < x.filterCount; ++j)
            if (x.filters[j].offset != y.filters[j].offset ||
                x.filters[j].value != y.filters[j].value) return false;
    }
    return true;
}

uint64_t firstPair(const uint8_t* code) noexcept {
    uint64_t value;
    std::memcpy(&value, code, sizeof(value));
    return value;
}

bool disjoint(const uint8_t* a, uint32_t aBytes, const uint8_t* b, uint32_t bBytes) noexcept {
    const uintptr_t x = reinterpret_cast<uintptr_t>(a);
    const uintptr_t y = reinterpret_cast<uintptr_t>(b);
    const uintptr_t max = std::numeric_limits<uintptr_t>::max();
    if (!a || !b || x > max - aBytes || y > max - bBytes) return false;
    return x + aBytes <= y || y + bBytes <= x;
}
}

bool registerProgramTable(const ProgramTable* table) noexcept {
    return registerProgramTableCodeExtent(table, 0u);
}

bool registerProgramTableCodeExtent(const ProgramTable* table, uint32_t comparedBytes) noexcept {
    if (comparedBytes && (comparedBytes < 8u || (comparedBytes & 7u))) return false;
    if (!table || !table->count) {
        // Serialize writers so null/replacement publication has one order.
        try {
            std::lock_guard<std::mutex> lock(registrationMutex);
            publishedSnapshot.store(nullptr, std::memory_order_release);
            return true;
        } catch (...) { return false; }
    }
    if (!table->programs || table->count > maxPrograms) return false;
    for (uint32_t i = 0; i < table->count; ++i) {
        const auto& p = table->programs[i];
        if (!p.exactCodeImage || !p.entryBlocks || p.codeBytes < 8u ||
            p.codeBytes > 16384u || (p.codeBytes & 7u) || !p.dataBytes || p.dataBytes > 16384u)
            return false;
        const uint32_t checkedBytes = comparedBytes ? comparedBytes : p.codeBytes;
        if (checkedBytes > p.codeBytes) return false;
        for (uint32_t entry = 0; entry < p.codeBytes / 8u; ++entry) {
            const Block* block = p.entryBlocks[entry];
            if (!block) continue;
            if (!block->execute || !block->instructionPairs ||
                block->instructionPairs > p.codeBytes / 8u - entry ||
                (entry + block->instructionPairs) * 8u > checkedBytes)
                return false;
            for (uint32_t pair = 0; pair < block->instructionPairs; ++pair) {
                uint32_t lower, upper;
                const auto* bytes = p.exactCodeImage + (entry + pair) * 8u;
                std::memcpy(&lower, bytes, 4);
                std::memcpy(&upper, bytes + 4, 4);
                if (upper & 0x40000000u) return false;
                if (!(upper & 0x80000000u) && ((lower >> 25) & 0x7Fu) == 0x40u &&
                    (lower & 0x7FFu) == 0x6FCu)
                    return false;
            }
        }
    }
    RegistrySnapshot candidate{};
    candidate.table = table;
    candidate.count = table->count;
    for (uint32_t i = 0u; i < table->count; ++i) {
        const Program& p = table->programs[i];
        auto& index = candidate.programs[i];
        index.program = &p;
        index.image = p.exactCodeImage;
        index.entries = p.entryBlocks;
        index.prefix = firstPair(p.exactCodeImage);
        index.codeBytes = p.codeBytes;
        index.comparedBytes = comparedBytes ? comparedBytes : p.codeBytes;
        index.dataBytes = p.dataBytes;
    }
    // For every same-prefix, same-dimension pair, find one differing aligned
    // word and require it on BOTH entries. Thus no upload can pass both entries'
    // word filters. Bytes8..end suffice: the first8 are known equal here.
    // Pairwise offsets deduplicate within each entry; <=count-1 words suffice.
    for (uint32_t i = 0u; i < candidate.count; ++i) {
        auto& a = candidate.programs[i];
        for (uint32_t j = 0u; j < i; ++j) {
            auto& b = candidate.programs[j];
            if (a.prefix != b.prefix || a.codeBytes != b.codeBytes || a.dataBytes != b.dataBytes)
                continue;
            uint32_t offset = 8u;
            const uint32_t limit = std::min(a.comparedBytes, b.comparedBytes);
            while (offset < limit && wordAt(a.image, offset) == wordAt(b.image, offset))
                offset += 4u;
            if (offset == limit) return false; // Ambiguous covered identity.
            if (!addFilter(a, offset) || !addFilter(b, offset)) return false;
        }
    }
    try {
        std::lock_guard<std::mutex> lock(registrationMutex);
        for (uint32_t i = 0u; i < usedSnapshots; ++i) {
            if (!sameSnapshot(snapshots[i], candidate)) continue;
            publishedSnapshot.store(&snapshots[i], std::memory_order_release);
            return true;
        }
        if (usedSnapshots == maxSnapshots) return false;
        snapshots[usedSnapshots] = candidate;
        publishedSnapshot.store(&snapshots[usedSnapshots++], std::memory_order_release);
        return true;
    } catch (...) { return false; }
}

uint32_t registeredProgramCount() noexcept {
    const RegistrySnapshot* snapshot = publishedSnapshot.load(std::memory_order_acquire);
    return snapshot ? snapshot->count : 0u;
}

uint32_t codeComparisonBytes(const Program* program) noexcept {
    const auto* snapshot = publishedSnapshot.load(std::memory_order_acquire);
    if (snapshot) for (uint32_t i = 0; i < snapshot->count; ++i)
        if (snapshot->programs[i].program == program) return snapshot->programs[i].comparedBytes;
    return program ? program->codeBytes : 0u;
}

const Program* selectProgram(const uint8_t* code, uint32_t codeBytes,
    const uint8_t* data, uint32_t dataBytes, bool captureActive) noexcept {
    const RegistrySnapshot* snapshot = publishedSnapshot.load(std::memory_order_acquire);
    if (!snapshot || captureActive || codeBytes < 8u || !disjoint(code, codeBytes, data, dataBytes))
        return nullptr;
    const uint64_t prefix = firstPair(code);
    for (uint32_t i = 0u; i < snapshot->count; ++i) {
        const auto& p = snapshot->programs[i];
        if (p.codeBytes != codeBytes || p.dataBytes != dataBytes || p.prefix != prefix)
            continue;
        bool wordsMatch = true;
        for (uint32_t j = 0u; j < p.filterCount; ++j) {
            const WordFilter& filter = p.filters[j];
            if (wordAt(code, filter.offset) == filter.value) continue;
            wordsMatch = false;
            break;
        }
        if (!wordsMatch) continue;
        // Filters prove at most one candidate here. They never admit an image:
        // Every covered byte still needs exact equality. Uncovered instructions
        // have no registered block and execute from the actual live bank.
#if defined(REO_VU_SELECTOR_ORACLE)
        extern void fullComparisonObserved() noexcept;
        fullComparisonObserved();
#endif
        return std::memcmp(code, p.image, p.comparedBytes) == 0 ? p.program : nullptr;
    }
    return nullptr;
}
}
