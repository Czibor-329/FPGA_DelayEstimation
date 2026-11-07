#pragma once
#include "core_data.hpp"
#include <immintrin.h>
#include <algorithm>
#include <cstdint>
#include <vector>
namespace corner_expand {
// All arithmetic is on architecture distances, independent of query pairs.
constexpr int POINTS = 73 * 73, NI = 160, NO = 288, BLOCK = 128;
__attribute__((target("avx2"))) inline void source(const uint16_t *input, uint16_t *output,
                                                   int src) {
    alignas(32) uint16_t a[NI * BLOCK], b[NO * BLOCK];
    for (int begin = 0; begin < POINTS; begin += BLOCK) {
        int count = std::min(BLOCK, POINTS - begin);
        for (int p = 0; p < NI; p++)
            for (int j = 0; j < count; j++)
                a[p * BLOCK + j] = input[(begin + j) * NI + p];
        std::fill(b, b + NO * BLOCK, uint16_t(30000));
        for (int t = 0; t < NO; t++)
            for (int k = 0; k < coredata::counts[t]; k++) {
                int p = coredata::indices[t * coredata::FAN_PAD + k],
                    cost = coredata::costs[t * coredata::FAN_PAD + k];
                auto c = _mm256_set1_epi16(cost);
                auto *dest = b + t * BLOCK;
                const auto *in = a + p * BLOCK;
                for (int j = 0; j < count; j += 16) {
                    auto iv = _mm256_load_si256((const __m256i *)(in + j));
                    auto ov = _mm256_load_si256((const __m256i *)(dest + j));
                    ov = _mm256_min_epu16(ov, _mm256_add_epi16(iv, c));
                    _mm256_store_si256((__m256i *)(dest + j), ov);
                }
            }
        for (int j = 0; j < count; j++)
            for (int t = 0; t < NO; t++)
                output[(begin + j) * NO + t] = b[t * BLOCK + j];
    }
    const int center = (36 * 73 + 36) * NO;
    for (int t = 0; t < NO; t++)
        output[center + t] = std::min(output[center + t], coredata::direct[src * NO + t]);
}
}
