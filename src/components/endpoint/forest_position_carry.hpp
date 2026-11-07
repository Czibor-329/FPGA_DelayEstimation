#pragma once
#include <immintrin.h>

// Architecture-only position radix of the frozen forest LUT. No labels,
// predictions, or profile classes are stored here. The consumer masks inactive
// lanes exactly as it previously masked the two site IDs before recovering x.
namespace forest_position_carry {
inline int weighted_scalar(int source_x, int target_x) {
    const int minimum = source_x < target_x ? source_x : target_x;
    const int maximum = source_x < target_x ? target_x : source_x;
    return 288 * (maximum > 75) + 288 * (maximum > 84) +
           576 * (minimum > 82) + 288 * (minimum > 88);
}

inline __m256i weighted8(__m256i source_x, __m256i target_x) {
    const auto minimum = _mm256_min_epi32(source_x, target_x);
    const auto maximum = _mm256_max_epi32(source_x, target_x);
    auto gt = [](__m256i x, int border, int weight) {
        return _mm256_and_si256(_mm256_cmpgt_epi32(x, _mm256_set1_epi32(border)),
                                _mm256_set1_epi32(weight));
    };
    return _mm256_add_epi32(
        _mm256_add_epi32(gt(maximum, 75, 288), gt(maximum, 84, 288)),
        _mm256_add_epi32(gt(minimum, 82, 576), gt(minimum, 88, 288)));
}
}
