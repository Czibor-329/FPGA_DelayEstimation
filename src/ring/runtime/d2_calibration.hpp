#pragma once
#include <immintrin.h>
#include <cstdint>
#include "d2_calibration_data.hpp"

namespace d2_calibration {
inline constexpr unsigned geometry(int sign, int x, int ry) {
    const unsigned magnitude = unsigned(x < 0 ? -x : x);
    return unsigned(((sign * 2 + (x < 0)) * 7 + magnitude / 10) * 192 + ry);
}
inline unsigned key_scalar(uint32_t word, unsigned geometry_key) {
    const unsigned d2 = (word >> 19) & 511;
    const unsigned bucket = d2 < 256 ? d2 / 16 : 15;
    return (word >> 28) * 5376 + bucket * 12 + geometry_key;
}
inline uint32_t scalar(uint32_t word, unsigned geometry_key) {
    const uint32_t delta = corrections[key_scalar(word, geometry_key)];
    unsigned da = delta & 65535, db = delta >> 16;
    const unsigned d1 = (word >> 10) & 511, d2 = (word >> 19) & 511;
    if (da > d1) da = d1;
    if (db > d2) db = d2;
    return word - (da << 10) - (db << 19);
}
inline __m256i eight(__m256i word, const int32_t* geometry_key) {
    const auto d2 = _mm256_and_si256(_mm256_srli_epi32(word, 19), _mm256_set1_epi32(511));
    const auto bucket = _mm256_min_epu32(_mm256_srli_epi32(d2, 4), _mm256_set1_epi32(15));
    const auto index = _mm256_add_epi32(_mm256_loadu_si256(reinterpret_cast<const __m256i*>(geometry_key)),
        _mm256_add_epi32(_mm256_mullo_epi32(_mm256_srli_epi32(word, 28), _mm256_set1_epi32(5376)),
                         _mm256_mullo_epi32(bucket, _mm256_set1_epi32(12))));
    const auto delta = _mm256_i32gather_epi32(reinterpret_cast<const int*>(corrections), index, 4);
    const auto d1 = _mm256_and_si256(_mm256_srli_epi32(word, 10), _mm256_set1_epi32(511));
    const auto da = _mm256_min_epu32(d1, _mm256_and_si256(delta, _mm256_set1_epi32(65535)));
    const auto db = _mm256_min_epu32(d2, _mm256_srli_epi32(delta, 16));
    return _mm256_sub_epi32(word, _mm256_add_epi32(_mm256_slli_epi32(da, 10), _mm256_slli_epi32(db, 19)));
}
}
