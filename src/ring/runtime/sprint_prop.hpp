#pragma once
#include <immintrin.h>
#include <algorithm>
#include <cstdint>
#include "../../tables/final_arcs.hpp"
namespace startup_propagate {
using Vec=__m256i;
inline void prop(const int16_t* input,const uint8_t* active,int nc,int16_t* output){
    constexpr int N=160,T=288,B=64,INF=16000;
    for(int c=0;c<nc;++c){
        const int m=1<<c;
        auto* out=output+c*T*B;
        const auto* in=input+c*N*B;
        std::fill(out,out+T*B,INF);
        for(int p=0;p<N;++p){
            if(!(active[p]&m)) continue;
            auto a=_mm256_loadu_si256((const Vec*)(in+p*B)),b=_mm256_loadu_si256((const Vec*)(in+p*B+16));
            auto d=_mm256_loadu_si256((const Vec*)(in+p*B+32)),e=_mm256_loadu_si256((const Vec*)(in+p*B+48));
            for(int j=finalarcs::offset[p];j<finalarcs::offset[p+1];++j){
                const auto arc=finalarcs::edges[j];
                auto* row=out+arc.target*B;
                auto cost=_mm256_set1_epi16(arc.cost);
                _mm256_storeu_si256((Vec*)row,_mm256_min_epi16(_mm256_loadu_si256((const Vec*)row),_mm256_add_epi16(a,cost)));
                _mm256_storeu_si256((Vec*)(row+16),_mm256_min_epi16(_mm256_loadu_si256((const Vec*)(row+16)),_mm256_add_epi16(b,cost)));
                _mm256_storeu_si256((Vec*)(row+32),_mm256_min_epi16(_mm256_loadu_si256((const Vec*)(row+32)),_mm256_add_epi16(d,cost)));
                _mm256_storeu_si256((Vec*)(row+48),_mm256_min_epi16(_mm256_loadu_si256((const Vec*)(row+48)),_mm256_add_epi16(e,cost)));
            }
        }
    }
}
}
