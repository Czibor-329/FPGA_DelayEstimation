#pragma once
#include "../../../tables/expand_hcore_cost.hpp"
#include "../../../model/hcore_packed.hpp"
#include "../../../tables/final_arcs.hpp"
#include "../../../tables/select_lines.hpp"
#include "../../../tables/huge_allocator_pool.hpp"
#ifdef RING_EXPAND_NOINIT
#include "../../../tables/expanded_noinit_allocator.hpp"
#endif
#include <immintrin.h>
#include <array>
#include <vector>
#include <algorithm>
#include <cstring>
#include <stdexcept>
#include "kernels.hpp"
#include "../sprint_prop.hpp"
#include "../sprint_hselect.hpp"
#ifdef RING_STAGE_PROFILE
#include "../../../runtime/stage_profile.hpp"
#endif
#ifdef RING_TERMINAL_PAIR_CSE16
#include "../../../tables/terminal_pair_cse16.hpp"
#endif
namespace hcorecost_fast {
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
#ifdef RING_EXPAND_NOINIT
    std::array<expanded_noinit::Vector<Entry>, 2> value;
#else
    std::array<HugeVector<Entry>, 2> value;
#endif
    int radius = 36;
    void expand_sign(const hcorepack::Tables &core, int signToExpand, int corner = 36) {
#ifdef RING_CORE_H_RADIUS
        radius = RING_CORE_H_RADIUS;
        if (core.radius != 48 || radius < 0 || radius > core.radius)
            throw std::runtime_error("unexpected H source or query radius");
        const size_t kept = (2 * radius + 1) * 10;
        const size_t original = (2 * core.radius + 1) * 10;
#else
        radius = core.radius;
#endif
        const size_t POINTS = size_t(208) * (2 * radius + 1) * 10;
        std::vector<int16_t> input(7 * NP * B), output(7 * NO * B);
        std::array<uint8_t, NP> active;
        std::vector<uint32_t> packed_tile(NO * B);
        std::vector<int> gain(10 * 7 * 1024);
        for (int s = signToExpand; s <= signToExpand; s++) {
            const int NC = s ? 7 : 6;
#ifdef RING_STAGE_PROFILE
            ring_stage_profile::Probe allocation_profile(0,0);
#endif
            value[s].resize(POINTS * NO);
#ifdef RING_STAGE_PROFILE
            allocation_profile.mark(ring_stage_profile::HResize,POINTS*NO*sizeof(Entry));
#endif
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
            for (size_t begin = 0; begin < POINTS; ) {
#ifdef RING_STAGE_PROFILE
                ring_stage_profile::Probe profile(uint64_t(begin/B)+uint64_t(s)*100000+0x48000000,63);
#endif
#ifdef RING_CORE_H_RADIUS
                // Each source keeps its central dy rows.  End the tile before the next
                // source, where the unexpanded architecture asset has a gap.
                const size_t local = begin % kept;
                const size_t source_begin = begin / kept * original + (core.radius - radius) * 10 + local;
                const int nb = int(std::min(size_t(B), kept - local));
#else
                const size_t source_begin = begin;
                const int nb = int(std::min(size_t(B), POINTS - begin));
#endif
                std::fill(input.begin(), input.end(), INF);
                active.fill(1);
                h_expand_kernel::decode(core.value[s].data(), source_begin, nb, NC, input.data(), active.data());
#ifdef RING_STAGE_PROFILE
                profile.mark(ring_stage_profile::HDecode,nb*NO);
#endif
                startup_propagate::prop(input.data(),active.data(),NC,output.data());
#ifdef RING_STAGE_PROFILE
                profile.mark(ring_stage_profile::HPropagate,nb*NO);
#endif
                for (int t = 0; t < NO; t++) {
                    int b = 0;
                    for (; b + 8 <= nb; b += 8) {
                        auto selected = start_h::eight<true>(output.data(), t, b, NC,
                                                                  gain.data(), begin + b);
                        auto ci =
                            _mm256_and_si256(_mm256_srli_epi32(selected, 12), _mm256_set1_epi32(7));
                        selected = _mm256_or_si256(
                            _mm256_and_si256(selected, _mm256_set1_epi32(0xff0fff)),
                            _mm256_slli_epi32(_mm256_permutevar8x32_epi32(encoded_cost, ci), 12));
                        _mm256_storeu_si256((__m256i *)(packed_tile.data() + t * B + b), selected);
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
                        packed_tile[t * B + b] = uint32_t(f | ((costs[s][bestC] - 125) << 12) | (q << 16));
                    }
                }
#ifdef RING_STAGE_PROFILE
                profile.mark(ring_stage_profile::HSelect,nb*NO);
#endif
                h_expand_kernel::store_packed(packed_tile.data(), value[s].data() + begin * NO, nb);
#ifdef RING_STAGE_PROFILE
                profile.mark(ring_stage_profile::HStore,nb*NO);
#endif
                begin += nb;
            }
        }
    }
    void expand(const hcorepack::Tables &core, int corner = 36) {
        expand_sign(core, 0, corner);
        expand_sign(core, 1, corner);
    }
};
}
