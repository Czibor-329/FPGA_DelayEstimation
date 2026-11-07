#pragma once
#include "../../architecture/core_data.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <immintrin.h>

namespace corner_expand_fast {
constexpr int POINTS = 73 * 73, NI = 160, NO = 288, BLOCK = 64;

// Eight contiguous u16s from each of eight rows become eight contiguous
// columns. Both directions use this exact transpose; all addresses are valid
// full8x8 tiles, with the final partial source tile handled separately.
inline void transpose8(const uint16_t *input, size_t input_stride,
                       uint16_t *output, size_t output_stride) {
    const auto r0 = _mm_loadu_si128((const __m128i *)(input + 0 * input_stride));
    const auto r1 = _mm_loadu_si128((const __m128i *)(input + 1 * input_stride));
    const auto r2 = _mm_loadu_si128((const __m128i *)(input + 2 * input_stride));
    const auto r3 = _mm_loadu_si128((const __m128i *)(input + 3 * input_stride));
    const auto r4 = _mm_loadu_si128((const __m128i *)(input + 4 * input_stride));
    const auto r5 = _mm_loadu_si128((const __m128i *)(input + 5 * input_stride));
    const auto r6 = _mm_loadu_si128((const __m128i *)(input + 6 * input_stride));
    const auto r7 = _mm_loadu_si128((const __m128i *)(input + 7 * input_stride));
    const auto t0 = _mm_unpacklo_epi16(r0, r1), t1 = _mm_unpackhi_epi16(r0, r1);
    const auto t2 = _mm_unpacklo_epi16(r2, r3), t3 = _mm_unpackhi_epi16(r2, r3);
    const auto t4 = _mm_unpacklo_epi16(r4, r5), t5 = _mm_unpackhi_epi16(r4, r5);
    const auto t6 = _mm_unpacklo_epi16(r6, r7), t7 = _mm_unpackhi_epi16(r6, r7);
    const auto u0 = _mm_unpacklo_epi32(t0, t2), u1 = _mm_unpackhi_epi32(t0, t2);
    const auto u2 = _mm_unpacklo_epi32(t1, t3), u3 = _mm_unpackhi_epi32(t1, t3);
    const auto u4 = _mm_unpacklo_epi32(t4, t6), u5 = _mm_unpackhi_epi32(t4, t6);
    const auto u6 = _mm_unpacklo_epi32(t5, t7), u7 = _mm_unpackhi_epi32(t5, t7);
    _mm_storeu_si128((__m128i *)(output + 0 * output_stride), _mm_unpacklo_epi64(u0, u4));
    _mm_storeu_si128((__m128i *)(output + 1 * output_stride), _mm_unpackhi_epi64(u0, u4));
    _mm_storeu_si128((__m128i *)(output + 2 * output_stride), _mm_unpacklo_epi64(u1, u5));
    _mm_storeu_si128((__m128i *)(output + 3 * output_stride), _mm_unpackhi_epi64(u1, u5));
    _mm_storeu_si128((__m128i *)(output + 4 * output_stride), _mm_unpacklo_epi64(u2, u6));
    _mm_storeu_si128((__m128i *)(output + 5 * output_stride), _mm_unpackhi_epi64(u2, u6));
    _mm_storeu_si128((__m128i *)(output + 6 * output_stride), _mm_unpacklo_epi64(u3, u7));
    _mm_storeu_si128((__m128i *)(output + 7 * output_stride), _mm_unpackhi_epi64(u3, u7));
}

__attribute__((target("avx2"))) inline void source(const uint16_t *input,
                                                   uint16_t *output, int source_id) {
    alignas(32) uint16_t a[NI * BLOCK], b[NO * BLOCK];
    const auto infinity = _mm256_set1_epi16(30000);
    for (int begin = 0; begin < POINTS; begin += BLOCK) {
        const int count = std::min(BLOCK, POINTS - begin);
        const int tiled = count / 8 * 8;
        if (count != BLOCK)
            std::fill(a, a + NI * BLOCK, uint16_t(30000));
        for (int p = 0; p < NI; p += 8)
            for (int j = 0; j < tiled; j += 8)
                transpose8(input + size_t(begin + j) * NI + p, NI,
                           a + p * BLOCK + j, BLOCK);
        for (int j = tiled; j < count; ++j)
            for (int p = 0; p < NI; ++p)
                a[p * BLOCK + j] = input[size_t(begin + j) * NI + p];

        for (int target = 0; target < NO; ++target) {
            auto m0 = infinity, m1 = infinity, m2 = infinity, m3 = infinity;
            for (int k = 0; k < coredata::counts[target]; ++k) {
                const int p = coredata::indices[target * coredata::FAN_PAD + k];
                const auto cost = _mm256_set1_epi16(coredata::costs[target * coredata::FAN_PAD + k]);
                const uint16_t *row = a + p * BLOCK;
                m0 = _mm256_min_epu16(m0, _mm256_add_epi16(_mm256_load_si256((const __m256i *)(row + 0)), cost));
                m1 = _mm256_min_epu16(m1, _mm256_add_epi16(_mm256_load_si256((const __m256i *)(row + 16)), cost));
                m2 = _mm256_min_epu16(m2, _mm256_add_epi16(_mm256_load_si256((const __m256i *)(row + 32)), cost));
                m3 = _mm256_min_epu16(m3, _mm256_add_epi16(_mm256_load_si256((const __m256i *)(row + 48)), cost));
            }
            uint16_t *row = b + target * BLOCK;
            _mm256_store_si256((__m256i *)(row + 0), m0);
            _mm256_store_si256((__m256i *)(row + 16), m1);
            _mm256_store_si256((__m256i *)(row + 32), m2);
            _mm256_store_si256((__m256i *)(row + 48), m3);
        }
        for (int target = 0; target < NO; target += 8)
            for (int j = 0; j < tiled; j += 8)
                transpose8(b + target * BLOCK + j, BLOCK,
                           output + size_t(begin + j) * NO + target, NO);
        for (int j = tiled; j < count; ++j)
            for (int target = 0; target < NO; ++target)
                output[size_t(begin + j) * NO + target] = b[target * BLOCK + j];
    }
    constexpr int center = (36 * 73 + 36) * NO;
    for (int target = 0; target < NO; ++target)
        output[center + target] = std::min(output[center + target],
                                         coredata::direct[source_id * NO + target]);
}
}
