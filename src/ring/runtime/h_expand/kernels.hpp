#pragma once
#include "../far_expand/transpose32.hpp"
#include "../../../tables/final_arcs.hpp"
#include <array>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <immintrin.h>
#include <stdexcept>

namespace h_expand_kernel {
constexpr int B=64, NP=160, NO=288, INF=16000;
struct Incoming { uint16_t source, cost; };
struct Reverse {
    std::array<uint16_t,NO+1> offsets{};
    std::array<Incoming,5824> edges{};
    constexpr Reverse() {
        for(int p=0;p<NP;++p)for(int i=finalarcs::offset[p];i<finalarcs::offset[p+1];++i)
            ++offsets[finalarcs::edges[i].target+1];
        for(int t=0;t<NO;++t)offsets[t+1]+=offsets[t];
        auto next=offsets;
        for(int p=0;p<NP;++p)for(int i=finalarcs::offset[p];i<finalarcs::offset[p+1];++i) {
            auto edge=finalarcs::edges[i];
            edges[next[edge.target]++]={uint16_t(p),edge.cost};
        }
    }
};
inline constexpr Reverse reverse{};
static_assert(finalarcs::offset[160]==5824 && reverse.offsets[288]==5824,"frozen reverse arc count");

inline __m128i narrow8(__m256i value) {
    return _mm_packs_epi32(_mm256_castsi256_si128(value),_mm256_extracti128_si256(value,1));
}

inline void decode(const uint32_t* words,size_t begin,int nb,int nc,int16_t* input,uint8_t* active) {
    const auto mask12=_mm256_set1_epi32(4095),mask7=_mm256_set1_epi32(7),mask8=_mm256_set1_epi32(255);
    const auto bias=_mm256_set1_epi32(64),infinity=_mm256_set1_epi32(INF);
    const int tiled=nb/8*8;
    for(int p=0;p<NP;p+=8)for(int b=0;b<tiled;b+=8) {
        __m256i rows[8],columns[8];
        for(int j=0;j<8;++j)rows[j]=_mm256_loadu_si256((const __m256i*)(words+(begin+b+j)*NP+p));
        far_expand_tiles::transpose8x8(rows,columns);
        for(int j=0;j<8;++j) {
            auto word=columns[j];
            auto fast=_mm256_sub_epi32(_mm256_and_si256(word,mask12),bias);
            auto category=_mm256_and_si256(_mm256_srli_epi32(word,12),mask7);
            auto delta=_mm256_and_si256(_mm256_srli_epi32(word,16),mask8);
            if(_mm256_movemask_epi8(_mm256_cmpgt_epi32(category,_mm256_set1_epi32(nc-1))))
                throw std::runtime_error("H input category outside frozen sign family");
            _mm_storeu_si128((__m128i*)(input+(p+j)*B+b),narrow8(fast));
            auto slow=_mm256_sub_epi32(fast,_mm256_slli_epi32(delta,1));
            for(int c=1;c<nc;++c) {
                auto mask=_mm256_cmpeq_epi32(category,_mm256_set1_epi32(c));
                if(_mm256_movemask_epi8(mask)) {
                    active[p+j]|=uint8_t(1u<<c);
                    auto selected=_mm256_blendv_epi8(infinity,slow,mask);
                    _mm_storeu_si128((__m128i*)(input+(c*NP+p+j)*B+b),narrow8(selected));
                }
            }
        }
    }
    for(int b=tiled;b<nb;++b)for(int p=0;p<NP;++p) {
        uint32_t v=words[(begin+b)*NP+p];
        int f=int(v&4095)-64,c=(v>>12)&7,d=(v>>16)&255;
        if(c>=nc)throw std::runtime_error("H tail category outside frozen sign family");
        input[p*B+b]=int16_t(f);
        if(c){input[(c*NP+p)*B+b]=int16_t(f-2*d);active[p]|=uint8_t(1u<<c);}
    }
}

inline void propagate(const int16_t* input,const uint8_t* active,int nc,int16_t* output) {
    const auto infinity=_mm256_set1_epi16(INF);
    for(int c=0;c<nc;++c)for(int t=0;t<NO;++t) {
        auto m0=infinity,m1=infinity,m2=infinity,m3=infinity;
        for(int i=reverse.offsets[t];i<reverse.offsets[t+1];++i) {
            auto edge=reverse.edges[i];
            if(!(active[edge.source]&(1u<<c)))continue;
            const auto* from=input+(c*NP+edge.source)*B;
            auto cost=_mm256_set1_epi16(edge.cost);
            m0=_mm256_min_epi16(m0,_mm256_add_epi16(_mm256_loadu_si256((const __m256i*)(from+0)),cost));
            m1=_mm256_min_epi16(m1,_mm256_add_epi16(_mm256_loadu_si256((const __m256i*)(from+16)),cost));
            m2=_mm256_min_epi16(m2,_mm256_add_epi16(_mm256_loadu_si256((const __m256i*)(from+32)),cost));
            m3=_mm256_min_epi16(m3,_mm256_add_epi16(_mm256_loadu_si256((const __m256i*)(from+48)),cost));
        }
        auto* to=output+(c*NO+t)*B;
        _mm256_storeu_si256((__m256i*)(to+0),m0);
        _mm256_storeu_si256((__m256i*)(to+16),m1);
        _mm256_storeu_si256((__m256i*)(to+32),m2);
        _mm256_storeu_si256((__m256i*)(to+48),m3);
    }
}

inline void store24(uint8_t* destination,__m256i eight_words) {
    const auto shuffle=_mm256_setr_epi8(0,1,2,4,5,6,8,9,10,12,13,14,-1,-1,-1,-1,
                                       0,1,2,4,5,6,8,9,10,12,13,14,-1,-1,-1,-1);
    auto packed=_mm256_shuffle_epi8(eight_words,shuffle);
    auto low=_mm256_castsi256_si128(packed),high=_mm256_extracti128_si256(packed,1);
    // Exactly24bytes: no overlap/out-of-bounds write beyond the final Entry.
    _mm_storeu_si128((__m128i*)destination,_mm_or_si128(low,_mm_slli_si128(high,12)));
    _mm_storel_epi64((__m128i*)(destination+16),_mm_srli_si128(high,4));
}

inline void store_packed(const uint32_t* selected,void* destination,int nb) {
    auto* bytes=static_cast<uint8_t*>(destination);
    const int tiled=nb/8*8;
    for(int t=0;t<NO;t+=8)for(int b=0;b<tiled;b+=8) {
        __m256i rows[8],columns[8];
        for(int j=0;j<8;++j)rows[j]=_mm256_loadu_si256((const __m256i*)(selected+(t+j)*B+b));
        far_expand_tiles::transpose8x8(rows,columns);
        for(int j=0;j<8;++j)store24(bytes+(size_t(b+j)*NO+t)*3,columns[j]);
    }
    for(int b=tiled;b<nb;++b)for(int t=0;t<NO;++t) {
        auto word=selected[t*B+b];auto* out=bytes+(size_t(b)*NO+t)*3;
        out[0]=uint8_t(word);out[1]=uint8_t(word>>8);out[2]=uint8_t(word>>16);
    }
}
}
