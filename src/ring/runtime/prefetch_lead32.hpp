#pragma once
#include <cstddef>
#include <cstdint>

// Scheduling only: retain the original addresses, read intent and locality.
// The caller derives every address before entering this bounded schedule.
namespace ring_prefetch_lead32 {
inline constexpr size_t LEAD = 32;
inline constexpr size_t LANES = 8;

template<class Emit>
__attribute__((always_inline)) inline void visit_range(size_t first, size_t width,
                                                      size_t count, Emit&& emit) {
    if (first >= count) return;
    const size_t remaining = count - first;
    const size_t end = first + (remaining < width ? remaining : width);
    for (size_t i = first; i < end; ++i) emit(i);
}
template<class Emit>
__attribute__((always_inline)) inline void warmup(size_t count, Emit&& emit) {
    visit_range(0, LEAD, count, emit);
}
template<class Emit>
__attribute__((always_inline)) inline void ahead(size_t first, size_t count, Emit&& emit) {
    // Subtraction first avoids unsigned overflow even for an out-of-contract
    // first. Production first/count are bounded by the 512-row batch storage.
    if (first >= count || count - first <= LEAD) return;
    visit_range(first + LEAD, LANES, count, emit);
}
template<class Offsets>
__attribute__((always_inline)) inline void row(const Offsets& offsets, size_t i,
        const char* arena, const uint8_t* corrections,
        const uint32_t* source, const uint32_t* target) {
    __builtin_prefetch(corrections + source[i], 0, 3);
    __builtin_prefetch(corrections + target[i], 0, 3);
    __builtin_prefetch(arena + offsets.v[i], 0, 3);
#ifndef RING_NO_SHIFT_PREFETCH
    __builtin_prefetch(arena + offsets.s[i], 0, 3);
#endif
    __builtin_prefetch(arena + offsets.h[i], 0, 3);
}
}
