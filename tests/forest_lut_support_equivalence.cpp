// Candidate-table equivalence, NOT equality to the original four trees.
// Standalone fixture; production uses no raw oracle files or old-table lookup.
#ifndef RING_FOREST_LUT_TABLE_HEADER
#define RING_FOREST_LUT_TABLE_HEADER "../../components/forest/forest_lut_support_adapter.hpp"
#endif
#include "../src/components/forest/fitted_model.hpp"
#include "../src/ring/runtime/forest_lut_fast.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <stdexcept>

namespace {
using Model = compact_forest4::Model;
constexpr int N = 72576, STRIDE = 16, FIRST = 8;
alignas(32) int features[Model::FEATURE_COUNT * STRIDE]{};
void require(bool ok, const char* why) { if (!ok) throw std::runtime_error(why); }
std::array<int8_t, N + 3> read_oracle(const char* path) {
    std::array<int8_t, N + 3> values{};
    std::ifstream f(path, std::ios::binary);
    require(bool(f), "Cannot open raw LUT oracle");
    f.read(reinterpret_cast<char*>(values.data()), N);
    require(f.gcount() == N, "Raw LUT oracle must contain 72576 bytes");
    char extra;
    require(!f.read(&extra, 1) && f.eof(), "Unexpected raw LUT trailing data");
    return values;
}
void write_lane(int index, int lane) {
    constexpr int radices[] = {7, 6, 6, 6, 2, 2, 2, 2, 3};
    constexpr int dx[] = {0, 38, 50, 70, -70, 80, -80};
    constexpr int ay[] = {0, 48, 82, 84, 86, 108};
    constexpr int position[][2] = {{0,0}, {0,76}, {0,85}, {83,83}, {83,85}, {89,89}};
    constexpr int slope[] = {-1, 128, 129, 133, 134, 135}, margin[] = {0, 23, 43};
    int state[9], full[64]{};
    for (int i = 8; i >= 0; --i) { state[i] = index % radices[i]; index /= radices[i]; }
    full[0] = 2142 * state[6]; full[1] = state[4];
    full[10] = dx[state[0]]; full[12] = std::abs(full[10]); full[13] = ay[state[1]];
    full[16] = full[12] / 10; full[17] = full[13] / 12;
    full[33] = position[state[2]][0]; full[34] = position[state[2]][1];
    full[59] = state[5]; full[60] = slope[state[3]]; full[61] = margin[state[8]]; full[62] = state[7];
    for (int j = 0; j < Model::FEATURE_COUNT; ++j)
        features[j * STRIDE + FIRST + lane] = full[Model::FEATURE_IDS[j]];
}
struct ChangedBaseModel : Model { static constexpr int BIAS_Q = Model::BIAS_Q + 1; };
static_assert(compact_forest4_lut::IS_FITTED_U50M && !compact_forest4_lut::EQUIVALENT_TO_ORIGINAL_FOREST);
static_assert(compact_forest4_lut::model_fingerprint<Model>() == compact_forest4_lut::MODEL_FINGERPRINT);
static_assert(compact_forest4_lut::model_fingerprint<ChangedBaseModel>() != compact_forest4_lut::MODEL_FINGERPRINT);
static_assert(&compact_forest4_lut::TABLE[0] == &fitted_lut_support::TABLE[0], "Adapter must alias one array");
static_assert(sizeof(compact_forest4_lut::TABLE) == N + 3);
}

int main(int argc, char** argv) {
    try {
        require(argc == 3, "Usage: fixture fitted_lut.i8 old_lut.i8");
        const auto expected = read_oracle(argv[1]), old = read_oracle(argv[2]);
        require(reinterpret_cast<uintptr_t>(compact_forest4_lut::TABLE) % 64 == 0, "Table alignment");
        int changed = 0, minimum = 127, maximum = -128;
        for (int i = 0; i < N + 3; ++i) {
            require(compact_forest4_lut::TABLE[i] == expected[i], "Compiled table / guard differs from frozen bytes");
            if (i < N) {
                changed += expected[i] != old[i];
                minimum = std::min(minimum, int(expected[i])); maximum = std::max(maximum, int(expected[i]));
            }
        }
        require(changed == 1895, "Frozen candidate changed-key count");
        require(minimum == compact_forest4_lut::VALUE_MIN && maximum == compact_forest4_lut::VALUE_MAX, "Value bounds");
        for (int first = 0; first < N; first += 8) {
            for (int lane = 0; lane < 8; ++lane) write_lane(first + lane, lane);
            alignas(32) int key[8], value[8];
            _mm256_store_si256(reinterpret_cast<__m256i*>(key),
                compact_forest4_lut_fast::key8<Model>(features, STRIDE, FIRST));
            _mm256_store_si256(reinterpret_cast<__m256i*>(value),
                compact_forest4_lut_fast::rounded8<Model>(features, STRIDE, FIRST));
            for (int lane = 0; lane < 8; ++lane) {
                require(key[lane] == first + lane, "Mixed-radix key changed");
                require(value[lane] == expected[first + lane], "SIMD fitted lookup / sign extension mismatch");
                require(compact_forest4_lut_fast::rounded_scalar<Model>(features, STRIDE, FIRST + lane) == expected[first + lane],
                        "Scalar tail must use fitted table too");
            }
        }
        std::printf("{\"status\":\"passed\",\"keys\":72576,\"guard_bytes\":3,\"changed_keys\":%d,\"min\":%d,\"max\":%d,\"original_forest_equivalent\":false}\n",
                    changed, minimum, maximum);
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what()); return 1;
    }
}
