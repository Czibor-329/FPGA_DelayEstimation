#pragma once
#include <array>
#include <cstdint>
#include <cstring>
#include <immintrin.h>

namespace net_query_layout {
template<class Layout, class Source, class Target, class Axis, class XClass, class YClass>
bool project(const Layout& input, Layout& output, size_t count,
             const Source& source, const Target& target,
             const Axis& axis, const XClass& xc, const YClass& yc) {
    if (!count || count > Layout::capacity) return false;
    output.exact_count=0;
    auto k=[](int n){return _mm256_set1_epi32(n);};
    auto add=[](__m256i a,__m256i b){return _mm256_add_epi32(a,b);};
    auto gather=[](const auto& table,__m256i index){return _mm256_i32gather_epi32(reinterpret_cast<const int*>(table.data()),index,4);};
    const auto mask=k(65535),zero=k(0);
    for(size_t i=0;i<count;i+=8) {
        __m256i xy,px,yp;
        if(i+8<=count) {
            xy=_mm256_load_si256((const __m256i*)(input.xy1+i));
            px=_mm256_load_si256((const __m256i*)(input.px+i));
            yp=_mm256_load_si256((const __m256i*)(input.yp+i));
        }else{
            alignas(32) uint32_t a[8]{},b[8]{},c[8]{};
            std::memcpy(a,input.xy1+i,(count-i)*4);std::memcpy(b,input.px+i,(count-i)*4);std::memcpy(c,input.yp+i,(count-i)*4);
            xy=_mm256_load_si256((const __m256i*)a);px=_mm256_load_si256((const __m256i*)b);yp=_mm256_load_si256((const __m256i*)c);
        }
        const auto sc=_mm256_and_si256(px,mask),tc=_mm256_srli_epi32(yp,16);
        const auto target_xy=_mm256_or_si256(_mm256_srli_epi32(px,16),_mm256_slli_epi32(yp,16));
        const auto sm=gather(source,sc),tm=gather(target,tc);
        const auto sp=_mm256_srli_epi32(sm,23),tp=_mm256_srli_epi32(tm,23);
        auto bad=_mm256_or_si256(_mm256_cmpgt_epi32(sp,k(207)),_mm256_cmpgt_epi32(tp,k(287)));
        const auto ax=_mm256_and_si256(xy,mask),ay=_mm256_srli_epi32(xy,16);
        const auto bx=_mm256_srli_epi32(px,16),by=_mm256_and_si256(yp,mask);
        const auto sv=_mm256_srai_epi32(_mm256_slli_epi32(sm,9),31),tv=_mm256_srai_epi32(_mm256_slli_epi32(tm,9),31);
        auto endpoint=[&](__m256i desc,__m256i vertical,__m256i x,__m256i y) {
            const auto base=_mm256_blendv_epi8(add(gather(yc,y),x),add(gather(xc,x),y),vertical);
            return gather(axis,add(base,_mm256_and_si256(desc,k((1<<22)-1))));
        };
        const auto sa=endpoint(sm,sv,ax,ay),ta=endpoint(tm,tv,bx,by);
        bad=_mm256_or_si256(bad,_mm256_cmpeq_epi32(_mm256_or_si256(sa,ta),k(-1)));
        const auto delay=add(_mm256_srli_epi32(sa,10),_mm256_srli_epi32(ta,10));
        const auto sx=_mm256_blendv_epi8(_mm256_and_si256(sa,k(1023)),ax,sv),sy=_mm256_blendv_epi8(ay,_mm256_and_si256(sa,k(1023)),sv);
        const auto tx=_mm256_blendv_epi8(_mm256_and_si256(ta,k(1023)),bx,tv),ty=_mm256_blendv_epi8(by,_mm256_and_si256(ta,k(1023)),tv);
        auto source_xy=_mm256_or_si256(sx,_mm256_slli_epi32(sy,16));
        const auto arrived=_mm256_cmpeq_epi32(source_xy,target_xy);
        const auto candidates=_mm256_or_si256(bad,_mm256_or_si256(_mm256_cmpeq_epi32(xy,target_xy),arrived));
        if(!_mm256_testz_si256(candidates,candidates)) {
            unsigned bits=_mm256_movemask_ps(_mm256_castsi256_ps(candidates));
            const unsigned invalid=_mm256_movemask_ps(_mm256_castsi256_ps(bad));
            alignas(32) int exact[8]{};
            while(bits) {
                const unsigned lane=__builtin_ctz(bits);bits&=bits-1;
                if(i+lane>=count)continue;
                const auto q=input.query(i+lane);
                const int terminal=routing::terminal_delay({q.x1,q.y1,q.portid1},{q.x2,q.y2,q.portid2});
                if(terminal>=0 || (invalid&(1u<<lane))) {
                    const size_t j=output.exact_count++;
                    output.exact_index[j]=unsigned(i+lane);output.exact_value[j]=terminal>=0?terminal:0;
                    exact[lane]=-1;
                }
            }
            bad=_mm256_or_si256(bad,_mm256_load_si256((const __m256i*)exact));
        }
        // Safe dummy model lanes are overwritten individually after restoring
        // input order. A special row never sends unrelated rows to a slow path.
        auto source_target=_mm256_or_si256(sp,_mm256_slli_epi32(tx,16));
        auto target_yp=_mm256_or_si256(ty,_mm256_slli_epi32(tp,16));
        auto fee=delay;
        if(!_mm256_testz_si256(bad,bad)) {
            source_xy=_mm256_andnot_si256(bad,source_xy);
            source_target=_mm256_andnot_si256(bad,source_target);
            target_yp=_mm256_andnot_si256(bad,target_yp);
            fee=_mm256_andnot_si256(bad,fee);
        }
        auto store=[](uint32_t* p,__m256i v){_mm256_store_si256((__m256i*)p,v);};
        store(output.xy1+i,source_xy);store(output.px+i,source_target);
        store(output.yp+i,target_yp);store(output.hop_delay+i,fee);
    }
    output.hop_adjusted=true;
    return true;
}
}
