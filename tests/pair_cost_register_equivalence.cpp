// No assets or estimator run: compare the actual register helper with the
// original table/gather and an independent signed scalar three-line oracle.
#include <immintrin.h>
#ifndef RING_PAIR_COST_REGISTER
#define RING_PAIR_COST_REGISTER
#endif
#include "../src/components/endpoint/family_direct_runtime.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <stdexcept>

namespace {
constexpr int LANES = 8;
struct Batch {
    alignas(32) int index[LANES], active[LANES], ky[LANES], kx[LANES];
    alignas(32) int d1[LANES], d2[LANES], base[LANES];
};
std::uint64_t groups = 0, lanes_checked = 0;
bool coverage[32][2][46]{};
std::uint64_t random_state = 0x9d6d91c9ee07bafdULL;

unsigned random_bounded(unsigned bound) {
    random_state ^= random_state << 13;
    random_state ^= random_state >> 7;
    random_state ^= random_state << 17;
    return unsigned(random_state % bound);
}

__m256i load(const int* p) {
    return _mm256_load_si256(reinterpret_cast<const __m256i*>(p));
}

// Preserve the production arithmetic order, including inactive intermediates:
// a masked-off gather produces zero costs, not a zero final arithmetic result.
__m256i three_lines(const Batch& b, __m256i costs) {
    const auto index = load(b.index), ky = load(b.ky);
    const auto negative_y = _mm256_cmpgt_epi32(index, _mm256_set1_epi32(15));
    const auto fast_cost = _mm256_blendv_epi8(_mm256_set1_epi32(127),
                                             _mm256_set1_epi32(125), negative_y);
    const auto fast = _mm256_mullo_epi32(ky, fast_cost);
    const auto slow1 = _mm256_sub_epi32(_mm256_mullo_epi32(ky,
        _mm256_and_si256(costs, _mm256_set1_epi32(255))), load(b.d1));
    const auto slow2 = _mm256_sub_epi32(_mm256_mullo_epi32(ky,
        _mm256_srli_epi32(costs, 8)), load(b.d2));
    const auto minimum = _mm256_min_epi32(fast, _mm256_min_epi32(slow1, slow2));
    return _mm256_add_epi32(minimum, _mm256_add_epi32(
        _mm256_add_epi32(load(b.base), _mm256_set1_epi32(39)),
        _mm256_mullo_epi32(load(b.kx), _mm256_set1_epi32(125))));
}

void check(const Batch& b) {
    const auto index = load(b.index), active = load(b.active);
    const auto original = _mm256_mask_i32gather_epi32(_mm256_setzero_si256(),
        reinterpret_cast<const int*>(family_direct::pair_costs.data()), index, active, 4);
    const auto actual = family_direct::pair_costs8(index, active);
    alignas(32) int old_cost[LANES], new_cost[LANES], old_value[LANES], new_value[LANES];
    _mm256_store_si256(reinterpret_cast<__m256i*>(old_cost), original);
    _mm256_store_si256(reinterpret_cast<__m256i*>(new_cost), actual);
    _mm256_store_si256(reinterpret_cast<__m256i*>(old_value), three_lines(b, original));
    _mm256_store_si256(reinterpret_cast<__m256i*>(new_value), three_lines(b, actual));
    for (int lane = 0; lane < LANES; ++lane) {
        const int at = b.index[lane], sign = at / 16;
        if (at < 0 || at >= 32 || b.ky[lane] < 0 || b.ky[lane] > 45 ||
            (b.active[lane] != 0 && b.active[lane] != -1))
            throw std::runtime_error("Invalid test input domain");
        const unsigned expected_cost = b.active[lane] ? family_direct::pair_costs[at] : 0;
        const int scalar = std::min(b.ky[lane] * family_envelope::costs[sign][0],
            std::min(b.ky[lane] * int(expected_cost & 255) - b.d1[lane],
                     b.ky[lane] * int(expected_cost >> 8) - b.d2[lane]))
            + b.base[lane] + 39 + 125 * b.kx[lane];
        if (old_cost[lane] != int(expected_cost) || new_cost[lane] != int(expected_cost) ||
            old_value[lane] != scalar || new_value[lane] != scalar) {
            std::fprintf(stderr,
                "lane=%d index=%d active=%d ky=%d kx=%d d1=%d d2=%d base=%d "
                "cost expected=%u old=%d new=%d value scalar=%d old=%d new=%d\n",
                lane, at, b.active[lane], b.ky[lane], b.kx[lane], b.d1[lane], b.d2[lane],
                b.base[lane], expected_cost, old_cost[lane], new_cost[lane], scalar,
                old_value[lane], new_value[lane]);
            throw std::runtime_error("Register/table/scalar equivalence failed");
        }
        coverage[at][b.active[lane] != 0][b.ky[lane]] = true;
        ++lanes_checked;
    }
    ++groups;
}

void initialize(Batch& b, int first_index, unsigned active_bits, int ky) {
    for (int lane = 0; lane < LANES; ++lane) {
        // Odd stride mixes all four positions within each packed word and
        // both y signs; rotating first_index puts every index in every lane.
        b.index[lane] = (first_index + 5 * lane) & 31;
        b.active[lane] = (active_bits & (1U << lane)) ? -1 : 0;
        b.ky[lane] = ky;
        b.kx[lane] = int(random_bounded(12));
        b.d1[lane] = int(random_bounded(512));
        b.d2[lane] = int(random_bounded(512));
        b.base[lane] = int(random_bounded(1024));
    }
}
}

int main() {
    try {
        static_assert(family_direct::pair_costs.size() == 32, "Pair table domain changed");
        static_assert(family_envelope::costs[0][0] == 127 &&
                      family_envelope::costs[1][0] == 125, "Fast-line slope changed");
        Batch b{};
        // Exhaust index 0..31, every one of the 256 active-lane masks, and
        // every ky 0..45.  Delta/base values are deterministic random inputs.
        for (int first = 0; first < 32; ++first)
            for (unsigned mask = 0; mask < 256; ++mask)
                for (int ky = 0; ky <= 45; ++ky) {
                    initialize(b, first, mask, ky);
                    check(b);
                }

        // Cross d1/d2 boundaries explicitly, including 511/511, with endpoint
        // bases 0/1023 and kx 0/11.  Mixed masks cover both 128-bit halves.
        constexpr int deltas[] = {0, 1, 255, 256, 510, 511};
        constexpr unsigned masks[] = {0x00, 0xff, 0x55, 0xaa, 0x0f, 0xf0, 0x81, 0x18};
        for (int first = 0; first < 32; ++first)
            for (unsigned mask : masks)
                for (int ky = 0; ky <= 45; ++ky)
                    for (int d1 : deltas)
                        for (int d2 : deltas) {
                            initialize(b, first, mask, ky);
                            for (int lane = 0; lane < LANES; ++lane) {
                                b.d1[lane] = d1;
                                b.d2[lane] = d2;
                                b.base[lane] = (lane & 1) ? 1023 : 0;
                                b.kx[lane] = (lane & 2) ? 11 : 0;
                            }
                            check(b);
                        }
        for (int at = 0; at < 32; ++at)
            for (int active = 0; active < 2; ++active)
                for (int ky = 0; ky <= 45; ++ky)
                    if (!coverage[at][active][ky])
                        throw std::runtime_error("Index/active/ky coverage incomplete");
        std::printf("{\"status\":\"passed\",\"groups\":%llu,\"lanes_checked\":%llu,"
                    "\"index_values\":32,\"active_lane_masks\":256,\"ky_values\":46,"
                    "\"delta_max\":511,\"base_max\":1023,"
                    "\"scope\":\"register helper versus original gather and scalar three-line oracle\"}\n",
                    static_cast<unsigned long long>(groups),
                    static_cast<unsigned long long>(lanes_checked));
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}
