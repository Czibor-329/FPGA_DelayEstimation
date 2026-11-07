#pragma once
#include <immintrin.h>
#include <stdexcept>
#include "../../components/far/points_packed.hpp"
#include "d2_calibration.hpp"
namespace startup_select {
using V=__m256i;
template<int Sign> inline void sixteen(const int16_t* in,int stride,const int32_t* norm,uint32_t* out,const int32_t* geometry){
    auto c=[](int x){return _mm256_set1_epi16(x);};
    auto load=[](const int16_t*p){return _mm256_loadu_si256((const V*)p);};
    V fast=load(in), keys[6];
    V first=c(INT16_MAX);
    auto unusual=_mm256_setzero_si256();
    for(int i=1;i<6;++i){
        auto val=load(in+i*stride);
        unusual=_mm256_or_si256(unusual,_mm256_andnot_si256(_mm256_cmpeq_epi16(val,c(16000)),_mm256_cmpgt_epi16(val,c(3500))));
        const int delta=family_envelope::costs[Sign][i]-family_envelope::costs[Sign][0];
        fast=_mm256_min_epi16(fast,_mm256_add_epi16(val,c(45*delta)));
        keys[i]=_mm256_or_si256(_mm256_slli_epi16(_mm256_min_epi16(val,c(3500)),3),c(i));
        first=_mm256_min_epi16(first,keys[i]);
    }
    if(!_mm256_testz_si256(unusual,unusual)) {
        for(int i=0;i<16;i+=8)_mm256_storeu_si256((V*)(out+i),d2_calibration::eight(family_three_packed::select_words8_impl<Sign>(in+i,stride,norm+i),geometry+i));
        return;
    }
    V second=c(INT16_MAX);
    const auto ia=_mm256_and_si256(first,c(7));
    for(int i=1;i<6;++i){
        const int delta=family_envelope::costs[Sign][i]-family_envelope::costs[Sign][0];
        auto key=_mm256_add_epi16(keys[i],c(96*delta));
        key=_mm256_blendv_epi8(key,c(INT16_MAX),_mm256_cmpeq_epi16(ia,c(i)));
        second=_mm256_min_epi16(second,key);
    }
    auto ib=_mm256_and_si256(second,c(7));
    const auto table=Sign?_mm_setr_epi8(0,60,84,96,108,120,0,0,0,0,0,0,0,0,0,0):_mm_setr_epi8(0,12,24,60,84,96,0,0,0,0,0,0,0,0,0,0);
    const auto inc=_mm256_and_si256(_mm256_shuffle_epi8(_mm256_broadcastsi128_si256(table),ib),c(255));
    const auto aValue=_mm256_srai_epi16(first,3),bValue=_mm256_sub_epi16(_mm256_srai_epi16(second,3),inc);
    const auto before=_mm256_cmpgt_epi16(ia,ib);
    auto ua=_mm256_max_epi16(c(0),_mm256_sub_epi16(fast,_mm256_blendv_epi8(aValue,bValue,before)));
    auto ub=_mm256_max_epi16(c(0),_mm256_sub_epi16(fast,_mm256_blendv_epi8(bValue,aValue,before)));
    const auto lo=_mm256_min_epi16(ia,ib),hi=_mm256_max_epi16(ia,ib);
    // Add unsigned offsets 0,3,5,6 to hi-2, equivalent to the original -2,1,3,4.
    const auto off=_mm256_and_si256(_mm256_shuffle_epi8(_mm256_broadcastsi128_si256(_mm_setr_epi8(0,0,3,5,6,0,0,0,0,0,0,0,0,0,0,0)),lo),c(255));
    auto pair=_mm256_sub_epi16(_mm256_add_epi16(hi,off),c(2));
    for(int half=0;half<2;++half) {
        auto expand=[&](V x){return _mm256_cvtepi16_epi32(half?_mm256_extracti128_si256(x,1):_mm256_castsi256_si128(x));};
        auto base=_mm256_sub_epi32(expand(fast),_mm256_loadu_si256((const V*)(norm+half*8)));
        auto da=expand(ua),db=expand(ub);
        const auto bad=_mm256_or_si256(_mm256_srai_epi32(base,31),_mm256_or_si256(_mm256_srli_epi32(base,10),_mm256_srli_epi32(_mm256_or_si256(da,db),9)));
        if(!_mm256_testz_si256(bad,bad))throw std::runtime_error("V16 descriptor overflow");
        const auto word=_mm256_or_si256(base,_mm256_or_si256(_mm256_slli_epi32(da,10),_mm256_or_si256(_mm256_slli_epi32(db,19),_mm256_slli_epi32(expand(pair),28))));
        _mm256_storeu_si256((V*)(out+half*8),d2_calibration::eight(word,geometry+half*8));
    }
}
}
