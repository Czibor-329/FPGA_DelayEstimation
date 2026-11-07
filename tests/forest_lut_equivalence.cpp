// Exhaust the LUT's independent feature partitions, then check actual integer
// values around/away from thresholds against the original scalar four trees.
#include "../src/components/forest/fitted_model.hpp"
#include "../src/ring/runtime/forest_lut_fast.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace {
using Model = compact_forest4::Model;
constexpr int LANES = 8;
struct Input {
    int dx, ay, minimum, maximum, slope, median, eligible, q1, lift, margin;
};
alignas(32) int features[Model::FEATURE_COUNT * LANES];
struct Normalized {
    alignas(32) int dx[LANES], dy[LANES], source_site[LANES], target_site[LANES];
    alignas(32) int valid[LANES], zero[LANES], correction_valid[LANES];
} normalized;
alignas(32) int base_values[LANES], medians[LANES], slopes[LANES], margins[LANES], lifts[LANES];
int observed_min = 1000, observed_max = -1000;

void write_lane(const Input& input, int lane, bool valid = true, bool identity = false) {
    normalized.dx[lane] = input.dx;
    normalized.dy[lane] = (lane & 1) ? -input.ay : input.ay;
    normalized.source_site[lane] = input.minimum + 120 * (lane * 73);
    normalized.target_site[lane] = input.maximum + 120 * ((7 - lane) * 61);
    normalized.valid[lane] = valid ? -1 : 0;
    normalized.zero[lane] = identity ? -1 : 0;
    normalized.correction_valid[lane] = input.eligible ? -1 : 0;
    base_values[lane] = input.q1;
    medians[lane] = input.median;
    slopes[lane] = input.slope;
    margins[lane] = input.margin;
    lifts[lane] = input.lift;
    int full[64]{};
    full[0] = input.q1;
    full[1] = input.median;
    full[10] = input.dx;
    full[12] = std::abs(input.dx);
    full[13] = input.ay;
    full[16] = full[12] / 10;
    full[17] = input.ay / 12;
    full[33] = input.minimum;
    full[34] = input.maximum;
    full[59] = input.eligible;
    full[60] = input.slope;
    full[61] = input.margin;
    full[62] = input.lift;
    if (!valid || identity) {
        std::fill(full + 3, full + 64, 0);
        full[60] = -1;
    }
    for (int feature = 0; feature < Model::FEATURE_COUNT; ++feature)
        features[feature * LANES + lane] = full[Model::FEATURE_IDS[feature]];
}

void verify(int expected_first_index = -1) {
    alignas(32) int indices[LANES], values[LANES], direct_indices[LANES], direct_values[LANES];
    auto load = [](const int* values) { return _mm256_load_si256(reinterpret_cast<const __m256i*>(values)); };
    auto keys = compact_forest4_lut_fast::key8<Model>(features, LANES, 0);
    auto direct_keys = compact_forest4_lut_fast::direct_key8<Model>(normalized, 0,
        load(base_values), load(medians), load(slopes), load(margins), load(lifts));
    _mm256_store_si256(reinterpret_cast<__m256i*>(indices), keys);
    _mm256_store_si256(reinterpret_cast<__m256i*>(direct_indices), direct_keys);
    for (int lane = 0; lane < LANES; ++lane) {
        if (indices[lane] < 0 || indices[lane] >= compact_forest4_lut::TABLE_SIZE)
            throw std::runtime_error("SIMD key out of range");
        if (expected_first_index >= 0 && indices[lane] != expected_first_index + lane)
            throw std::runtime_error("SIMD mixed-radix index differs from enumeration");
        if (direct_indices[lane] != indices[lane])
            throw std::runtime_error("Direct normalized key differs from original prepared features");
    }
    _mm256_store_si256(reinterpret_cast<__m256i*>(values), compact_forest4_lut_fast::lookup8(keys));
    _mm256_store_si256(reinterpret_cast<__m256i*>(direct_values), compact_forest4_lut_fast::lookup8(direct_keys));
    for (int lane = 0; lane < LANES; ++lane) {
        const int expected = dual150::round_q4096(dual150::scalar_q<Model>(features, LANES, lane));
        if (values[lane] != expected) {
            std::fprintf(stderr, "lane=%d key=%d expected=%d actual=%d\n", lane, indices[lane], expected, values[lane]);
            throw std::runtime_error("LUT differs from original scalar forest");
        }
        if (direct_values[lane] != expected || compact_forest4_lut_fast::rounded_scalar<Model>(features, LANES, lane) != expected)
            throw std::runtime_error("Direct/scalar LUT differs from original scalar forest");
        observed_min = std::min(observed_min, values[lane]);
        observed_max = std::max(observed_max, values[lane]);
    }
}
}

int main() {
    try {
        constexpr int dimensions[] = {7, 6, 6, 6, 2, 2, 2, 2, 3};
        constexpr int dx[] = {0, 38, 50, 70, -70, 80, -80};
        constexpr int ay[] = {0, 48, 82, 84, 86, 108};
        constexpr int position[][2] = {{0, 0}, {0, 76}, {0, 85}, {83, 83}, {83, 85}, {89, 89}};
        constexpr int slope[] = {-1, 128, 129, 133, 134, 135};
        constexpr int margin[] = {0, 23, 43};
        static_assert(compact_forest4_lut::TABLE_SIZE % LANES == 0);
        for (int first = 0; first < compact_forest4_lut::TABLE_SIZE; first += LANES) {
            for (int lane = 0; lane < LANES; ++lane) {
                int index = first + lane, state[9];
                for (int dimension = 8; dimension >= 0; --dimension) {
                    state[dimension] = index % dimensions[dimension];
                    index /= dimensions[dimension];
                }
                write_lane({dx[state[0]], ay[state[1]], position[state[2]][0], position[state[2]][1],
                            slope[state[3]], state[4], state[5], state[6] * 2142,
                            state[7], margin[state[8]]}, lane);
            }
            verify(first);
        }
        // A separate distribution uses actual values instead of the LUT's
        // representatives, including dx=-70 and strict integer thresholds.
        uint64_t state = 0x35fdb848b019fe52ULL;
        auto random = [&](unsigned range) {
            state ^= state << 13; state ^= state >> 7; state ^= state << 17;
            return int(state % range);
        };
        constexpr int boundary_dx[] = {-133, -81, -80, -79, -71, -70, -69, -50, -49, -38, -37, 0,
                                        37, 38, 49, 50, 69, 70, 79, 80, 81, 133};
        constexpr int boundary_y[] = {0, 47, 48, 81, 82, 83, 84, 85, 86, 107, 108, 549};
        constexpr int boundary_slope[] = {-1, 0, 125, 127, 128, 129, 132, 133, 134, 135};
        constexpr int boundary_margin[] = {0, 21, 22, 23, 41, 42, 43, 1023};
        constexpr int RANDOM_ROWS = 65536;
        for (int first = 0; first < RANDOM_ROWS; first += LANES) {
            for (int lane = 0; lane < LANES; ++lane) {
                int a = random(120), b = random(120);
                Input input{random(267) - 133, random(550), std::min(a, b), std::max(a, b),
                            random(141) - 1, random(40), random(2), random(16384), random(64), random(1024)};
                if (lane & 1) {
                    input.dx = boundary_dx[random(sizeof(boundary_dx) / sizeof(*boundary_dx))];
                    input.ay = boundary_y[random(sizeof(boundary_y) / sizeof(*boundary_y))];
                    input.slope = boundary_slope[random(sizeof(boundary_slope) / sizeof(*boundary_slope))];
                    input.margin = boundary_margin[random(sizeof(boundary_margin) / sizeof(*boundary_margin))];
                    input.q1 = 2140 + random(4);
                }
                write_lane(input, lane, lane % 4 != 0, lane % 4 == 1);
            }
            verify();
        }
        if (observed_min != compact_forest4_lut::VALUE_MIN || observed_max != compact_forest4_lut::VALUE_MAX)
            throw std::runtime_error("Signed byte range was not fully exercised");
        std::printf("{\"exhaustive_states\":%d,\"boundary_random_rows\":%d,\"direct_and_scalar_checked\":true,\"inactive_lanes_checked\":true,\"min\":%d,\"max\":%d,\"status\":\"passed\"}\n",
                    compact_forest4_lut::TABLE_SIZE, RANDOM_ROWS, observed_min, observed_max);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
