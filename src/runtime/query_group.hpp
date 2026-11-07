#pragma once
#include <array>
#include <cstring>
#include <immintrin.h>
namespace query_group {
struct Order {
    alignas(32) unsigned lane[256][8]{};
    constexpr Order() {
        for(unsigned mask=0;mask<256;++mask) {
            unsigned j=0;
            for(unsigned i=0;i<8;++i)if(mask&(1u<<i))lane[mask][j++]=i;
            for(unsigned i=0;i<8;++i)if(!(mask&(1u<<i)))lane[mask][j++]=i;
        }
    }
};
inline constexpr Order permutation;
template<class Layout>
inline bool arrange_projected(const Layout& original,Layout& grouped,size_t count,unsigned* order) {
    if(count%8 || count>512)return false;
    const auto k=[](int x){return _mm256_set1_epi32(x);};
    grouped.hop_adjusted=original.hop_adjusted;
    Layout tail;
    alignas(32) unsigned tail_order[512];
    size_t nf=0,nn=0;
    for(size_t i=0;i<count;i+=8) {
        const auto xy=_mm256_load_si256((const __m256i*)(original.xy1+i));
        const auto px=_mm256_load_si256((const __m256i*)(original.px+i));
        const auto yp=_mm256_load_si256((const __m256i*)(original.yp+i));
        const auto dy=_mm256_sub_epi32(_mm256_and_si256(yp,k(65535)),_mm256_srli_epi32(xy,16));
        const unsigned m=unsigned(_mm256_movemask_ps(_mm256_castsi256_ps(_mm256_cmpgt_epi32(_mm256_abs_epi32(dy),k(49)))));
        const auto f=_mm256_load_si256((const __m256i*)permutation.lane[m]);
        const auto n=_mm256_load_si256((const __m256i*)permutation.lane[m^255]);
        auto put=[&](unsigned* a,unsigned* b,__m256i v){
            _mm256_storeu_si256((__m256i*)(a+nf),_mm256_permutevar8x32_epi32(v,f));
            _mm256_storeu_si256((__m256i*)(b+nn),_mm256_permutevar8x32_epi32(v,n));
        };
        if(original.hop_adjusted)put(grouped.hop_delay,tail.hop_delay,
            _mm256_load_si256((const __m256i*)(original.hop_delay+i)));
        put(grouped.xy1,tail.xy1,xy);put(grouped.px,tail.px,px);put(grouped.yp,tail.yp,yp);
        put(order,tail_order,_mm256_add_epi32(k(int(i)),_mm256_setr_epi32(0,1,2,3,4,5,6,7)));
        const size_t c=__builtin_popcount(m);nf+=c;nn+=8-c;
    }
    grouped.span_rows=nf/8*8; // complete vectors known to have |dy| >= 50
    std::memcpy(grouped.xy1+nf,tail.xy1,nn*4);
    std::memcpy(grouped.px+nf,tail.px,nn*4);
    std::memcpy(grouped.yp+nf,tail.yp,nn*4);
    if(original.hop_adjusted)std::memcpy(grouped.hop_delay+nf,tail.hop_delay,nn*4);
    std::memcpy(order+nf,tail_order,nn*4);
    return true;
}
}
