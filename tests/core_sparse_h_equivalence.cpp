// Compare the actual queued H path against the original full SIMD H evaluator.
// Build in WSL with g++ -std=c++17 -O2 -mavx2 ... -llzma. No assets are read.
#ifndef RING_CORE_GEOMETRY_ONLY
#define RING_CORE_GEOMETRY_ONLY
#endif
#ifndef RING_CORE_SPARSE_H
#define RING_CORE_SPARSE_H
#endif
#define main sparse_h_reference_estimator_not_run
#include "../src/ring/estimate.cpp"
#undef main

namespace {
constexpr size_t CAPACITY = 512;
constexpr uint32_t H_START = 4 + 4 * CAPACITY;
// The original SIMD evaluator gathers four bytes, including at the last 3B H.
using Arena = std::array<uint8_t, H_START + 3 * CAPACITY + 1>;
constexpr int POISON = -1234567;

void require(bool ok, const char* why) {
    if (!ok) throw std::runtime_error(why);
}

void fill(derive_offsets::PackedBatch& offsets, Arena& arena, unsigned mask, bool mixed) {
    for (size_t row = 0; row < CAPACITY; ++row) {
        const bool corner = mixed && row % 7 == 0;
        const bool direct = corner && row % 3 == 0;
        const bool zero = mixed && row % 11 == 0;
        const uint32_t flags = unsigned(corner) | unsigned(zero) << 1 |
            unsigned(direct) << 2 | unsigned(row & 1) << 4;
        const uint32_t e = uint32_t((row * 73) & 1023) | uint32_t((row * 127) & 511) << 10 |
            uint32_t((row * 251) & 511) << 19 | uint32_t(row % 16) << 28;
        offsets.v[row] = uint32_t(4 + 4 * row);
        std::memcpy(arena.data() + offsets.v[row], &e, sizeof(e));
        const uint32_t ho = uint32_t(H_START + 3 * row);
        const uint16_t code = uint16_t(((row & 2) ? 4095 : 0) | ((row & 4) ? 15 << 12 : 0));
        std::memcpy(arena.data() + ho, &code, sizeof(code));
        arena[ho + 2] = uint8_t((row & 1) ? 255 : 0);
        // Positive offsets on ZERO rows verify the queue's active mask.
        offsets.h[row] = !corner && (mask & (1U << (row % 8))) ? ho : 0;
        offsets.s[row] = corner ? uint32_t(4 * (row & 1)) : 0;
        offsets.m0[row] = uint32_t((row * 71) & 1023) | uint32_t(row % 288) << 16;
        offsets.m1[row] = uint32_t(row % 46) | uint32_t(row % 12) << 8 |
            uint32_t(row % 208) << 16 | flags << 24;
    }
}
}

int main() {
    try {
        derive_offsets::PackedBatch offsets{};
        Arena arena{};
        const auto* bytes = reinterpret_cast<const char*>(arena.data());
        std::array<int, 208 * 288> direct{};
        for (size_t i = 0; i < direct.size(); ++i) direct[i] = int(i % 251);
        fused_pipeline::SparseHorizontalRows<CAPACITY> queue;
        uint64_t comparisons = 0, corrected = 0, unchanged = 0;
        auto check = [&](size_t n) {
            std::array<int, CAPACITY> original, candidate;
            original.fill(POISON);
            candidate.fill(POISON);
            uint64_t expected_sum = 314159, actual_sum = expected_sum;
            const size_t expected_end = fused_pipeline::core_batch<true>(offsets, n, bytes,
                direct.data(), original.data(), expected_sum);
            queue.prepare(offsets, n / 8 * 8, bytes);
            const size_t actual_end = fused_pipeline::core_batch<false>(offsets, n, bytes,
                direct.data(), candidate.data(), actual_sum);
            require(actual_end == expected_end && actual_end == n / 8 * 8, "Scalar tail boundary");
            for (size_t i = 0; i < actual_end; ++i) {
                corrected += original[i] > candidate[i];
                unchanged += original[i] == candidate[i];
            }
            queue.apply(offsets, bytes, candidate.data(), actual_sum);
            require(candidate == original, "Sparse H changed a prediction or touched the scalar tail");
            require(actual_sum == expected_sum, "Checksum differs after sparse H correction");
            ++comparisons;
        };
        for (unsigned mask = 0; mask < 256; ++mask) {
            fill(offsets, arena, mask, false);
            check(8);
        }
        // Reuse the same queue across full, empty and partially active batches.
        for (unsigned mask : {0xffU, 0x00U, 0x55U, 0x81U}) {
            fill(offsets, arena, mask, mask != 0xffU);
            for (size_t n = 0; n <= CAPACITY; ++n) check(n);
        }
        require(corrected > 0 && unchanged > 0, "Fixture failed to exercise both uplift outcomes");
        std::cout << "{\"status\":\"passed\",\"comparisons\":" << comparisons
                  << ",\"corrected_vector_rows\":" << corrected
                  << ",\"unchanged_vector_rows\":" << unchanged << "}\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
