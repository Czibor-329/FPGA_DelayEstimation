#pragma once
#include "csv_role_ids.hpp"
#include <immintrin.h>
namespace net_query_full {
template<class Layout,class Source,class Target,class Mapping>
bool project(const Layout& input,Layout& output,size_t count,const Source& source,
             const Target& target,const Mapping& mapping) {
    if(!count || count%8 || count>Layout::capacity)return false;
    auto k=[](int n){return _mm256_set1_epi32(n);};
    auto gather=[](const auto& table,__m256i index){return _mm256_i32gather_epi32((const int*)table.data(),index,4);};
    auto add=[](__m256i a,__m256i b){return _mm256_add_epi32(a,b);};
    const auto mask=k(65535);auto bits=k(0);
    for(size_t i=0;i<count;i+=8)bits=_mm256_or_si256(bits,_mm256_or_si256(
        _mm256_load_si256((const __m256i*)(input.px+i)),
        _mm256_srli_epi32(_mm256_load_si256((const __m256i*)(input.yp+i)),16)));
    if(_mm256_testz_si256(bits,k(512)))return false;
    for(size_t i=0;i<count;i+=8) {
        const auto xy=_mm256_load_si256((const __m256i*)(input.xy1+i));
        const auto px=_mm256_load_si256((const __m256i*)(input.px+i));
        const auto yp=_mm256_load_si256((const __m256i*)(input.yp+i));
        const auto sc=_mm256_and_si256(px,mask),tc=_mm256_srli_epi32(yp,16);
        const auto tx=_mm256_or_si256(_mm256_srli_epi32(px,16),_mm256_slli_epi32(yp,16));
        const auto same=_mm256_cmpeq_epi32(xy,tx);
        if(!_mm256_testz_si256(same,same)) {
            const auto identity=_mm256_and_si256(same,_mm256_cmpeq_epi32(
                gather(csv_io::role_ids::source_raw,sc),gather(csv_io::role_ids::target_raw,tc)));
            if(!_mm256_testz_si256(identity,identity))return false;
        }
        const auto sm=gather(source,sc),tm=gather(target,tc);
        const auto sp=_mm256_srli_epi32(sm,23),tp=_mm256_srli_epi32(tm,23);
        auto bad=_mm256_or_si256(_mm256_cmpgt_epi32(sp,k(207)),_mm256_cmpgt_epi32(tp,k(287)));
        const auto stride=k(1|(120<<16));
        const auto a=gather(mapping,add(_mm256_and_si256(sm,k((1<<23)-1)),_mm256_madd_epi16(xy,stride)));
        const auto b=gather(mapping,add(_mm256_and_si256(tm,k((1<<23)-1)),_mm256_madd_epi16(tx,stride)));
        bad=_mm256_or_si256(bad,_mm256_cmpeq_epi32(_mm256_or_si256(a,b),k(-1)));
        if(!_mm256_testz_si256(bad,bad))return false;
        auto store=[](uint32_t* p,__m256i v){_mm256_store_si256((__m256i*)p,v);};
        store(output.xy1+i,_mm256_or_si256(_mm256_and_si256(a,k(127)),_mm256_slli_epi32(_mm256_and_si256(a,k(1023<<7)),9)));
        store(output.px+i,_mm256_or_si256(sp,_mm256_slli_epi32(_mm256_and_si256(b,k(127)),16)));
        store(output.yp+i,_mm256_or_si256(_mm256_and_si256(_mm256_srli_epi32(b,7),k(1023)),_mm256_slli_epi32(tp,16)));
        store(output.hop_delay+i,add(_mm256_srli_epi32(a,17),_mm256_srli_epi32(b,17)));
    }
    output.hop_adjusted=true;return true;
}
}
