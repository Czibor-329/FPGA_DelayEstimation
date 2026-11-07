#pragma once
#include "../endpoint/family_three_lines.hpp"
#include <immintrin.h>
namespace family_three_packed {
// Architecture-only approximation: retain the best slow line at k=0, then
// the best distinct slow line at k=12, together with the canonical fast line.
template<int Sign> inline __m256i select_words8_impl(const int16_t* input,int stride,const int32_t* normalization){
    __m256i b[6];for(int c=0;c<6;++c)b[c]=_mm256_cvtepi16_epi32(_mm_loadu_si128((const __m128i*)(input+c*stride)));
    for(int c=1;c<6;++c)b[0]=_mm256_min_epi32(b[0],_mm256_add_epi32(b[c],_mm256_set1_epi32(45*(family_envelope::costs[Sign][c]-family_envelope::costs[Sign][0]))));
    auto first=_mm256_set1_epi32(1),value=b[1],first_b=b[1];
    for(int c=2;c<6;++c){auto win=_mm256_cmpgt_epi32(value,b[c]);value=_mm256_min_epi32(value,b[c]);
        first=_mm256_blendv_epi8(first,_mm256_set1_epi32(c),win);first_b=_mm256_blendv_epi8(first_b,b[c],win);}
    auto second=_mm256_setzero_si256(),second_b=second;value=_mm256_set1_epi32(INT32_MAX);
    for(int c=1;c<6;++c){auto v=_mm256_add_epi32(b[c],_mm256_set1_epi32(12*family_envelope::costs[Sign][c]));
        auto excluded=_mm256_cmpeq_epi32(first,_mm256_set1_epi32(c));
        v=_mm256_blendv_epi8(v,_mm256_set1_epi32(INT32_MAX),excluded);
        auto win=_mm256_cmpgt_epi32(value,v);value=_mm256_min_epi32(value,v);
        second=_mm256_blendv_epi8(second,_mm256_set1_epi32(c),win);second_b=_mm256_blendv_epi8(second_b,b[c],win);}
    auto swap=_mm256_cmpgt_epi32(first,second);
    auto a=_mm256_min_epi32(first,second),d=_mm256_max_epi32(first,second);
    auto p=_mm256_add_epi32(d,_mm256_permutevar8x32_epi32(_mm256_setr_epi32(0,-2,1,3,4,0,0,0),a));
    auto d1=_mm256_max_epi32(_mm256_sub_epi32(b[0],_mm256_blendv_epi8(first_b,second_b,swap)),_mm256_setzero_si256());
    auto d2=_mm256_max_epi32(_mm256_sub_epi32(b[0],_mm256_blendv_epi8(second_b,first_b,swap)),_mm256_setzero_si256());
    auto base = _mm256_sub_epi32(b[0], _mm256_load_si256((const __m256i*)normalization));
    auto zero = _mm256_setzero_si256();
    auto bad = _mm256_or_si256(_mm256_cmpgt_epi32(zero, base),
                              _mm256_cmpgt_epi32(base, _mm256_set1_epi32(1023)));
    bad = _mm256_or_si256(bad, _mm256_cmpgt_epi32(d1, _mm256_set1_epi32(511)));
    bad = _mm256_or_si256(bad, _mm256_cmpgt_epi32(d2, _mm256_set1_epi32(511)));
    bad = _mm256_or_si256(bad, _mm256_or_si256(_mm256_cmpgt_epi32(zero, p),
                                             _mm256_cmpgt_epi32(p, _mm256_set1_epi32(9))));
    if (_mm256_movemask_epi8(bad)) throw std::runtime_error("packed three-line descriptor overflow");
    return _mm256_or_si256(base,
        _mm256_or_si256(_mm256_slli_epi32(d1, 10),
            _mm256_or_si256(_mm256_slli_epi32(d2, 19), _mm256_slli_epi32(p, 28))));
}
inline __m256i select_words8(const int16_t* input,int stride,int sign,const int32_t* normalization){
    return sign ? select_words8_impl<1>(input,stride,normalization)
                : select_words8_impl<0>(input,stride,normalization);
}
}
