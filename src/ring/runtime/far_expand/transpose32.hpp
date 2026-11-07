#pragma once
#include <immintrin.h>

namespace far_expand_tiles {
// Exact AVX2 8x8 transpose of32bit lanes. Row/column arrays may be stack
// temporaries; callers own all boundary and final-layout decisions.
inline void transpose8x8(const __m256i (&r)[8], __m256i (&c)[8]) {
    const auto t0=_mm256_unpacklo_epi32(r[0],r[1]),t1=_mm256_unpackhi_epi32(r[0],r[1]);
    const auto t2=_mm256_unpacklo_epi32(r[2],r[3]),t3=_mm256_unpackhi_epi32(r[2],r[3]);
    const auto t4=_mm256_unpacklo_epi32(r[4],r[5]),t5=_mm256_unpackhi_epi32(r[4],r[5]);
    const auto t6=_mm256_unpacklo_epi32(r[6],r[7]),t7=_mm256_unpackhi_epi32(r[6],r[7]);
    const auto u0=_mm256_unpacklo_epi64(t0,t2),u1=_mm256_unpackhi_epi64(t0,t2);
    const auto u2=_mm256_unpacklo_epi64(t1,t3),u3=_mm256_unpackhi_epi64(t1,t3);
    const auto u4=_mm256_unpacklo_epi64(t4,t6),u5=_mm256_unpackhi_epi64(t4,t6);
    const auto u6=_mm256_unpacklo_epi64(t5,t7),u7=_mm256_unpackhi_epi64(t5,t7);
    c[0]=_mm256_permute2x128_si256(u0,u4,0x20);c[4]=_mm256_permute2x128_si256(u0,u4,0x31);
    c[1]=_mm256_permute2x128_si256(u1,u5,0x20);c[5]=_mm256_permute2x128_si256(u1,u5,0x31);
    c[2]=_mm256_permute2x128_si256(u2,u6,0x20);c[6]=_mm256_permute2x128_si256(u2,u6,0x31);
    c[3]=_mm256_permute2x128_si256(u3,u7,0x20);c[7]=_mm256_permute2x128_si256(u3,u7,0x31);
}
}
