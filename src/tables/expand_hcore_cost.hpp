#pragma once
#include "../model/hcore_packed.hpp"
#include "final_arcs.hpp"
#include "select_lines.hpp"
#include "huge_allocator_pool.hpp"
#include <immintrin.h>
#include <array>
#include <vector>
#include <algorithm>
#include <cstring>
#include <stdexcept>
namespace hcorecost {
#pragma pack(push, 1)
struct Entry {
    uint16_t basecode;
    uint8_t delta;
};
#pragma pack(pop)
class Tables {
    static constexpr int B = 64, NP = 160, NO = 288, INF = 16000;
    static constexpr int costs[2][7] = {{125, 126, 127, 128, 133, 134, 134},
                                        {125, 129, 131, 132, 133, 134, 135}};

  public:
    std::array<HugeVector<Entry>, 2> value;
    int radius = 36;
    void expand_sign(const hcorepack::Tables &core, int signToExpand, int corner = 36) {
        radius = core.radius;
        const size_t POINTS = size_t(208) * (2 * radius + 1) * 10;
        std::vector<int16_t> input(7 * NP * B), output(7 * NO * B);
        std::array<uint8_t, NP> active;
        std::vector<int> gain(10 * 7 * 1024);
        for (int s = signToExpand; s <= signToExpand; s++) {
            const int NC = s ? 7 : 6;
            value[s].resize(POINTS * NO);
            const auto encoded_cost = s ? _mm256_setr_epi32(0, 4, 6, 7, 8, 9, 10, 10)
                                        : _mm256_setr_epi32(0, 1, 2, 3, 8, 9, 9, 9);
            for (int rx = 0; rx < 10; rx++)
                for (int c = 1; c < NC; c++)
                    for (int d = 1; d < 1024; d++) {
                        int g = 0;
                        for (int k = 3; k <= 11; k++)
                            if (10 * k + rx > corner)
                                g += (120 - 10 * k - rx) *
                                     std::max(0, d - k * (costs[s][c] - costs[s][0]));
                        gain[(rx * 7 + c) * 1024 + d] = g;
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
                    for (int c = 0; c < NC; c++)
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
                for (int t = 0; t < NO; t++) {
                    int b = 0;
                    for (; b + 8 <= nb; b += 8) {
                        alignas(32) uint32_t packed[8];
                        auto selected = select_lines::eight<true>(output.data(), t, b, NC,
                                                                  gain.data(), begin + b);
                        auto ci =
                            _mm256_and_si256(_mm256_srli_epi32(selected, 12), _mm256_set1_epi32(7));
                        selected = _mm256_or_si256(
                            _mm256_and_si256(selected, _mm256_set1_epi32(0xff0fff)),
                            _mm256_slli_epi32(_mm256_permutevar8x32_epi32(encoded_cost, ci), 12));
                        _mm256_store_si256((__m256i *)packed, selected);
                        for (int j = 0; j < 8; j++)
                            value[s][(begin + b + j) * NO + t] = {uint16_t(packed[j]),
                                                                  uint8_t(packed[j] >> 16)};
                    }
                    for (; b < nb; b++) {
                        int f = output[t * B + b], bestGain = 0, bestC = 0, bestD = 0;
                        for (int c = 1; c < NC; c++) {
                            int d = f - output[(c * NO + t) * B + b];
                            if (d > 0) {
                                int g =
                                    gain[(((begin + b) % 10) * 7 + c) * 1024 + std::min(d, 1023)];
                                if (g > bestGain) {
                                    bestGain = g;
                                    bestC = c;
                                    bestD = d;
                                }
                            }
                        }
                        int q = (bestD >> 1) + ((bestD & 3) == 3);
                        if (f < 0 || f >= 4096 || q > 255)
                            throw std::runtime_error("expanded overflow");
                        value[s][(begin + b) * NO + t] = {
                            uint16_t(f | ((costs[s][bestC] - 125) << 12)), uint8_t(q)};
                    }
                }
            }
        }
    }
    void expand(const hcorepack::Tables &core, int corner = 36) {
        expand_sign(core, 0, corner);
        expand_sign(core, 1, corner);
    }
};
}
