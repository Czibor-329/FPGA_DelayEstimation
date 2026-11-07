#pragma once
#include <immintrin.h>
#include <algorithm>
#include <cstdlib>
#include <cstdint>

namespace fixed_sites {
template<class Layout> bool same(const Layout& q,size_t n) {
    if(n<8 || n%8 || q.xy1[1]!=q.xy1[0] || (q.px[1]>>16)!=(q.px[0]>>16) ||
       uint16_t(q.yp[1])!=uint16_t(q.yp[0]))return false;
    const auto source=_mm256_set1_epi32(q.xy1[0]);
    const auto target_x=_mm256_set1_epi32(q.px[0]&0xffff0000u);
    const auto target_y=_mm256_set1_epi32(uint16_t(q.yp[0]));
    auto mismatch=_mm256_setzero_si256();
    for(size_t i=0;i<n;i+=8) {
        const auto xy=_mm256_load_si256((const __m256i*)(q.xy1+i));
        const auto px=_mm256_load_si256((const __m256i*)(q.px+i));
        const auto yp=_mm256_load_si256((const __m256i*)(q.yp+i));
        mismatch=_mm256_or_si256(mismatch,_mm256_xor_si256(xy,source));
        // Bit 9 marks an endpoint that needs the general hop normalizer.
        mismatch=_mm256_or_si256(mismatch,_mm256_and_si256(_mm256_xor_si256(px,target_x),_mm256_set1_epi32(0xffff0200u)));
        mismatch=_mm256_or_si256(mismatch,_mm256_and_si256(_mm256_xor_si256(yp,target_y),_mm256_set1_epi32(0x0200ffffu)));
    }
    return _mm256_testz_si256(mismatch,mismatch);
}

// For a fixed displacement, the arena addresses are affine in the source and
// target ports. Only the geometry is shared. Every port pair is still evaluated.
template<class Layout,class Offsets,class Normalized,class Axes,class Median>
void prepare(const Layout& q,size_t n,Offsets& o,Normalized& normalized,int* corrections,
             unsigned* near_rows,unsigned& near_count,const Axes& tables,const Median& median,
             int dx,int dy,int geo,bool eligible,int si,int ti,bool near,int prefix) {
    const int ax=std::abs(dx),ay=std::abs(dy),kx=ax/10,extra=std::max(0,kx-6);
    const bool corner=ax<=36 && ay<=48,horizontal=ay<=48 && !corner,direct=!ax&&!ay;
    int stride,base;
    if(corner) {
        const bool inner=ay<=36;
        const int height=inner?73:24;
        const int y=inner?dy+36:(dy<0?dy+48:dy-25);
        stride=73*height*432;
        base=int(inner?tables.corner:tables.ring)+((dx+36)*height+y)*432;
    }else {
        const int col=69+dx-(dx<0?-10:10)*extra;
        stride=139*12*1152;
        base=int(dy<0?tables.v1:tables.v0)+(col*12+ay%12)*1152;
    }
    const int hbase=int(dx<0?tables.h1:tables.h0)+((dy+48)*10+ax%10)*864;
    const int ybin=72*((ay>42)+(ay>48)+(ay>59)+(ay>71)+(ay>94));
    const uint32_t flags=unsigned(corner)|(direct?4u:0u)|(dx<0?8u:0u)|(dy<0?16u:0u);
    const uint32_t meta=unsigned(ay/12)|(unsigned(kx)<<8)|(unsigned(extra)<<16)|(flags<<24);
    const int* from=median.fixed_port_values(0,si);
    const int* to=median.fixed_port_values(1,ti);
    const __m128i shift=_mm_cvtsi32_si128(8*((dx<0)+2*(dy<0)));
    const auto k=[](int x){return _mm256_set1_epi32(x);};
    for(size_t i=0;i<n;i+=8) {
        const auto src=_mm256_and_si256(_mm256_load_si256((const __m256i*)(q.px+i)),k(65535));
        const auto dst=_mm256_srli_epi32(_mm256_load_si256((const __m256i*)(q.yp+i)),16);
        const auto target=corner?_mm256_add_epi32(dst,_mm256_srli_epi32(dst,1)):_mm256_slli_epi32(dst,2);
        const auto v=_mm256_add_epi32(k(base),_mm256_add_epi32(_mm256_mullo_epi32(src,k(stride)),target));
        const auto h=horizontal?_mm256_add_epi32(k(hbase),_mm256_add_epi32(_mm256_mullo_epi32(src,k(97*10*864)),_mm256_mullo_epi32(dst,k(3)))):k(0);
        auto store=[i](auto* p,__m256i data){_mm256_storeu_si256((__m256i*)(p+i),data);};
        store(o.v,v);store(o.h,h);store(o.s,corner?_mm256_slli_epi32(_mm256_and_si256(dst,k(1)),2):k(0));
        store(o.m0,_mm256_or_si256(k(geo),_mm256_slli_epi32(dst,16)));
        store(o.m1,direct?_mm256_or_si256(k(meta),_mm256_slli_epi32(src,16)):k(meta));
        const int phase=4*(((unsigned(q.xy1[0])>>16)%100)/25)+((uint16_t(q.yp[0])%100)/25);
        store(normalized.forest_position,k((prefix*432+ybin)*16+phase));
        auto correction=k(0);
        if(eligible) {
            const auto a=_mm256_i32gather_epi32(from,src,4),b=_mm256_i32gather_epi32(to,dst,4);
            correction=_mm256_and_si256(k(255),_mm256_srl_epi32(_mm256_max_epu8(a,b),shift));
        }
        store(corrections,correction);

        for(size_t j=i;j<i+8;++j) {
            __builtin_prefetch(compact_arena::base+o.v[j],0,2);
            if(horizontal)__builtin_prefetch(compact_arena::base+o.h[j],0,3);
        }
    }
    near_count=0;
}
}
