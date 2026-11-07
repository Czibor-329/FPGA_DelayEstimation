#pragma once
#include <immintrin.h>
#include <cstdint>
#include <stdexcept>
namespace start_h {
struct PointOffsets {
    alignas(32) int rows[10][8]{};
    constexpr PointOffsets() {
        for(int phase=0;phase<10;++phase)
            for(int lane=0;lane<8;++lane)rows[phase][lane]=((phase+lane)%10)*7*1024;
    }
};
inline constexpr PointOffsets point_offsets;
template <bool Horizontal>
inline __m256i eight(const int16_t *output, int t, int b, int nc, const int *gain, size_t point) {
    auto load = [](const int16_t *p) {
        return _mm256_cvtepi16_epi32(_mm_loadu_si128((const __m128i *)p));
    };
    auto f = load(output + t * 64 + b), best = _mm256_setzero_si256(), code = best, delta = best;
    auto offset = _mm256_setzero_si256();
    if constexpr (Horizontal)
        offset = _mm256_load_si256(reinterpret_cast<const __m256i*>(point_offsets.rows[point%10]));
    for (int c = 1; c < nc; c++) {
        auto d = _mm256_sub_epi32(f, load(output + (c * 288 + t) * 64 + b));
        if (!_mm256_movemask_epi8(_mm256_cmpgt_epi32(d, _mm256_setzero_si256()))) continue;
        auto index =
            _mm256_min_epi32(_mm256_max_epi32(d, _mm256_setzero_si256()), _mm256_set1_epi32(1023));
        index = _mm256_add_epi32(index, _mm256_add_epi32(offset, _mm256_set1_epi32(c * 1024)));
        auto g = _mm256_i32gather_epi32(gain, index, 4), win = _mm256_cmpgt_epi32(g, best);
        best = _mm256_max_epi32(best, g);
        code = _mm256_blendv_epi8(code, _mm256_set1_epi32(c), win);
        delta = _mm256_blendv_epi8(delta, d, win);
    }
    auto odd = _mm256_and_si256(
        _mm256_cmpeq_epi32(_mm256_and_si256(delta, _mm256_set1_epi32(3)), _mm256_set1_epi32(3)),
        _mm256_set1_epi32(1));
    auto q = _mm256_add_epi32(_mm256_srli_epi32(delta, 1), odd);
    auto bad = _mm256_or_si256(_mm256_cmpgt_epi32(_mm256_setzero_si256(), f),
                               _mm256_or_si256(_mm256_cmpgt_epi32(f, _mm256_set1_epi32(4095)),
                                               _mm256_cmpgt_epi32(q, _mm256_set1_epi32(255))));
    if (_mm256_movemask_epi8(bad))
        throw std::runtime_error("vector selection overflow");
    return _mm256_or_si256(f,
                           _mm256_or_si256(_mm256_slli_epi32(code, 12), _mm256_slli_epi32(q, 16)));
}
}
