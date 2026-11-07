#define FAMILY_GLOBAL_BASE
#include "../endpoint/family_direct_runtime.hpp"
#include "points_packed.hpp"
#pragma once
#include "../../tables/core_packed.hpp"
#include "../../tables/final_arcs.hpp"
#include "../../tables/expanded_slopes_pool.hpp"
#include "../../tables/select_lines.hpp"
#include "../../tables/huge_allocator_pool.hpp"
#include <immintrin.h>
#include <array>
#include <vector>
#include <algorithm>
#include <cstring>
#include <stdexcept>
namespace corecost {
#pragma pack(push, 1)
struct Entry {
    uint16_t basecode;
    uint8_t delta;
};
#pragma pack(pop)
class Tables : public family_direct::Tables {
    static constexpr int B = 64, NP = 160, NO = 288, INF = 16000;
    static constexpr int costs[2][6] = {{127, 128, 129, 132, 134, 135},
                                        {125, 130, 132, 133, 134, 135}};

  public:
    void expand_sign(const corepack::Tables &core, int signToExpand, const std::string &slopefile) {
        constexpr size_t POINTS = size_t(208) * 139 * 12, SP = size_t(208) * 2 * 10 * 12;
        static_assert(POINTS % B == 0 && B % 8 == 0, "packed selection requires complete blocks");
        std::vector<int16_t> input(6 * NP * B), output(6 * NO * B);
        std::array<uint8_t, NP> active;
        std::array<std::array<int, 1024>, 6> gain{};
        for (int s = signToExpand; s <= signToExpand; s++) {
            desc[s].resize(POINTS * NO * 4);
            const auto encoded_cost = s ? _mm256_setr_epi32(0, 5, 7, 8, 9, 10, 10, 10)
                                        : _mm256_setr_epi32(2, 3, 4, 7, 9, 10, 10, 10);
            for (int c = 1; c < 6; c++)
                for (int d = 1; d < 1024; d++) {
                    int g = 0;
                    for (int k = 4; k <= 45; k++)
                        g += (46 - k) * std::max(0, d - k * (costs[s][c] - costs[s][0]));
                    gain[c][d] = g;
                }
            for (size_t begin = 0; begin < POINTS; begin += B) {
                int nb = int(std::min(size_t(B), POINTS - begin));
                std::fill(input.begin(), input.end(), INF);
                std::fill(output.begin(), output.end(), INF);
                active.fill(1);
                for (int b = 0; b < nb; b++)
                    for (int p = 0; p < NP; p++) {
                        uint32_t v = core.value[s][(begin + b) * NP + p];
                        int f = int(v & 4095) - 64, c = (v >> 12) & 7, d = (v >> 16) & 255;
                        input[p * B + b] = f;
                        if (c) {
                            input[(c * NP + p) * B + b] = f - 2 * d;
                            active[p] |= 1 << c;
                        }
                    }
                for (int p = 0; p < NP; p++)
                    for (int c = 0; c < 6; c++)
                        if (active[p] & (1 << c)) {
                            const auto *ip = input.data() + (c * NP + p) * B;
                            __m256i v0 = _mm256_loadu_si256((const __m256i *)(ip)),
                                    v1 = _mm256_loadu_si256((const __m256i *)(ip + 16)),
                                    v2 = _mm256_loadu_si256((const __m256i *)(ip + 32)),
                                    v3 = _mm256_loadu_si256((const __m256i *)(ip + 48));
                            for (int z = finalarcs::offset[p]; z < finalarcs::offset[p + 1]; z++) {
                                auto e = finalarcs::edges[z];
                                auto *op = output.data() + (c * NO + e.target) * B;
                                auto w = _mm256_set1_epi16(e.cost);
                                _mm256_storeu_si256(
                                    (__m256i *)op,
                                    _mm256_min_epi16(_mm256_loadu_si256((const __m256i *)op),
                                                     _mm256_add_epi16(v0, w)));
                                _mm256_storeu_si256(
                                    (__m256i *)(op + 16),
                                    _mm256_min_epi16(_mm256_loadu_si256((const __m256i *)(op + 16)),
                                                     _mm256_add_epi16(v1, w)));
                                _mm256_storeu_si256(
                                    (__m256i *)(op + 32),
                                    _mm256_min_epi16(_mm256_loadu_si256((const __m256i *)(op + 32)),
                                                     _mm256_add_epi16(v2, w)));
                                _mm256_storeu_si256(
                                    (__m256i *)(op + 48),
                                    _mm256_min_epi16(_mm256_loadu_si256((const __m256i *)(op + 48)),
                                                     _mm256_add_epi16(v3, w)));
                            }
                        }
                // These geometry constants are shared by all 288 target outputs.
                alignas(32) int32_t normalization[B];
                for (int b = 0; b < B; ++b) {
                    int x = int(((begin + b) / 12) % 139) - 69;
                    normalization[b] = 125 * (std::abs(x) / 10) + 39;
                }
                auto *words = reinterpret_cast<uint32_t *>(desc[s].data());
                for (int t = 0; t < NO; ++t)
                    for (int b = 0; b < nb; b += 8) {
                        auto selected = family_three_packed::select_words8(
                            output.data() + t * B + b, NO * B, s, normalization + b);
                        alignas(32) uint32_t packed[8];
                        _mm256_store_si256((__m256i *)packed, selected);
                        for (int j = 0; j < 8; ++j)
                            words[(begin + b + j) * NO + t] = packed[j];
                    }

            }
        }
    }
};
}
