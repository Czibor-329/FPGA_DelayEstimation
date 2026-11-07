#pragma once
#include <immintrin.h>

namespace fixed_pin {
// A run can share a source pin and the target site while the target ports
// vary. Reuse the geometry and model row addresses only.
template<class Layout,class Axes,class Median>
uint64_t evaluate(const Layout& q,size_t n,const Axes& tables,const Median& median,
                  const char* arena,const int* direct,int* values,int dx,int dy,int geo,bool eligible,
                  int si,int ti,bool near,int prefix) {
    const int src=uint16_t(q.px[0]),ax=std::abs(dx),ay=std::abs(dy),kx=ax/10,ky=ay/12;
    const bool corner=ax<=36&&ay<=48,horizontal=ay<=48&&!corner;
    const int group=(dx<0)+2*(dy<0),sign=dy<0;
    const char* primary;
    if(corner) {
        const bool inner=ay<=36;
        const int row=inner?dy+36:(dy<0?dy+48:dy-25);
        primary=arena+(inner?tables.corner:tables.ring)+(((src*73+dx+36)*(inner?73:24))+row)*432;
    }else {
        const int fold=dx-(dx<0?-10:10)*std::max(0,kx-6);
        primary=arena+(sign?tables.v1:tables.v0)+((src*139+fold+69)*12+ay%12)*1152;
    }
    const char* hrow=horizontal?arena+(dx<0?tables.h1:tables.h0)+((src*97+dy+48)*10+ax%10)*864:nullptr;
    const auto k=[](int n){return _mm256_set1_epi32(n);};
    const auto add=[](__m256i a,__m256i b){return _mm256_add_epi32(a,b);};
    const auto sub=[](__m256i a,__m256i b){return _mm256_sub_epi32(a,b);};
    const auto band=[&](__m256i a,int b){return _mm256_and_si256(a,k(b));};
    const int* source_values=median.fixed_port_values(0,si);
    const int* target_values=median.fixed_port_values(1,ti);
    const unsigned source_correction=(unsigned(source_values[src])>>(8*group))&255;
    const auto shift=_mm_cvtsi32_si128(8*group);
    const int phase=4*(((unsigned(q.xy1[0])>>16)%100)/25)+((uint16_t(q.yp[0])%100)/25);
    const auto bucket=k((prefix*432+72*((ay>42)+(ay>48)+(ay>59)+(ay>71)+(ay>94)))*16+phase);
    auto sum=k(0);
    for(size_t i=0;i<n;i+=8) {
        const auto t=_mm256_srli_epi32(_mm256_load_si256((const __m256i*)(q.yp+i)),16);
        auto margin=k(0),slope=k(-1),lift=k(0),v=k(0);
        if(corner) {
            const auto offset=add(t,_mm256_srli_epi32(t,1));
            const auto packed=_mm256_i32gather_epi32((const int*)primary,offset,1);
            v=band(_mm256_srlv_epi32(packed,_mm256_slli_epi32(band(t,1),2)),4095);
            if(!ax&&!ay) v=_mm256_min_epi32(v,_mm256_i32gather_epi32(direct+src*288,t,4));
        }else {
            const auto e=_mm256_i32gather_epi32((const int*)primary,t,4);
            const auto pc=_mm256_i32gather_epi32((const int*)family_direct::pair_costs.data()+16*sign,_mm256_srli_epi32(e,28),4);
            const auto c1=band(pc,255),c2=_mm256_srli_epi32(pc,8),fs=k(sign?125:127);
            const auto a=sub(_mm256_mullo_epi16(k(ky),c1),band(_mm256_srli_epi32(e,10),511));
            const auto b=sub(_mm256_mullo_epi16(k(ky),c2),band(_mm256_srli_epi32(e,19),511));
            const auto fast=k(ky*(sign?125:127)),lo=_mm256_min_epi32(a,b),best=_mm256_min_epi32(lo,fast);
            margin=sub(_mm256_min_epi32(_mm256_max_epi32(a,b),_mm256_max_epi32(lo,fast)),best);
            slope=_mm256_blendv_epi8(fs,_mm256_blendv_epi8(c1,c2,_mm256_cmpgt_epi32(a,b)),_mm256_cmpgt_epi32(fast,lo));
            v=add(add(band(e,1023),k(39+125*kx)),best);
            if(horizontal) {
                const auto h=_mm256_i32gather_epi32((const int*)hrow,add(t,add(t,t)),1);
                const auto delta=band(_mm256_srli_epi32(h,16),255);
                const auto extra=sub(_mm256_mullo_epi16(k(kx),band(_mm256_srli_epi32(h,12),15)),add(delta,delta));
                const auto hv=add(add(band(h,4095),k(125*kx)),_mm256_min_epi32(k(0),extra));
                lift=_mm256_max_epi32(k(0),sub(hv,v));v=add(v,lift);
            }
        }
        auto correction=k(0);
        if(eligible) {
            auto targets=_mm256_i32gather_epi32(target_values,t,4);
            correction=_mm256_max_epi32(k(source_correction),band(_mm256_srl_epi32(targets,shift),255));
        }
        const auto old=add(_mm256_max_epi32(k(0),add(v,k(geo))),correction);
        const auto answer=_mm256_max_epi32(k(0),add(old,sprint_terrain::from_base(bucket,slope,correction,lift,margin)));
        _mm256_storeu_si256((__m256i*)(values+i),answer);
        sum=add(sum,answer);
    }
    alignas(32) uint32_t sums[8];
    _mm256_store_si256((__m256i*)sums,sum);
    uint64_t total=0;
    for(auto v:sums)total+=v;
    // TES-NEAR0 disables near correction on this path too.
    return total;
}
}
