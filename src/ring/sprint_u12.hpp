#pragma once
#include <immintrin.h>
#include <cstdint>
#include <stdexcept>
namespace sprint_u12 {
inline void put(uint8_t* out,__m256i values) {
    const auto bad=_mm256_set1_epi16(int16_t(0xf000));
    if(!_mm256_testz_si256(values,bad)) throw std::runtime_error("packed twelve-bit value overflow");
    const auto packed=_mm256_or_si256(_mm256_and_si256(values,_mm256_set1_epi32(4095)),_mm256_and_si256(_mm256_srli_epi32(values,4),_mm256_set1_epi32(0xfff000)));
    const auto bytes=_mm256_shuffle_epi8(packed,_mm256_broadcastsi128_si256(_mm_setr_epi8(0,1,2,4,5,6,8,9,10,12,13,14,-1,-1,-1,-1)));
    auto lo=_mm256_castsi256_si128(bytes),hi=_mm256_extracti128_si256(bytes,1);
    _mm_storeu_si128((__m128i*)out,_mm_or_si128(lo,_mm_slli_si128(hi,12)));
    _mm_storel_epi64((__m128i*)(out+16),_mm_srli_si128(hi,4));
}
inline __m256i get(const uint8_t* in) {
    auto v=_mm256_inserti128_si256(_mm256_castsi128_si256(_mm_loadu_si128((const __m128i*)in)),_mm_srli_si128(_mm_loadu_si128((const __m128i*)(in+8)),4),1);
    auto p=_mm256_shuffle_epi8(v,_mm256_broadcastsi128_si256(_mm_setr_epi8(0,1,2,-1,3,4,5,-1,6,7,8,-1,9,10,11,-1)));
    return _mm256_or_si256(_mm256_and_si256(p,_mm256_set1_epi32(4095)),_mm256_and_si256(_mm256_slli_epi32(p,4),_mm256_set1_epi32(0xfff0000)));
}
}
