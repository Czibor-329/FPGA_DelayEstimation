#pragma once
#include <array>
#include <immintrin.h>
#include <cstdint>
namespace displacement_dispatch {
inline constexpr int ycodes=121;
struct Descriptor { int v, h, stride, meta; };
class Tables {
    alignas(64) std::array<Descriptor,239*ycodes> rows;
  public:
    Tables(uint32_t v0,uint32_t v1,uint32_t h0,uint32_t h1,uint32_t c,uint32_t r) {
        for(int dx=-119;dx<=119;++dx) for(int y=0;y<ycodes;++y) {
            int dy=y<=96?y-48:y<109?60+y-97:-(60+y-109);
            int ax=std::abs(dx),ay=std::abs(dy),kx=ax/10,extra=std::max(0,kx-6);
            int fold=(dx<0?-1:1)*(ax-10*extra);
            auto& d=rows[(dx+119)*ycodes+y];
            d.v=(dy<0?v1:v0)+((fold+69)*12+ay%12)*288*4;
            d.stride=139*12*288*4;
            const bool corner=ax<=36 && ay<=48, direct=!dx&&!dy;
            if (corner) {
                const bool inner=ay<=36;
                const int len=inner?73:24, row=inner?36+dy:dy<0?dy+48:dy-25;
                d.v=(inner?c:r)+((dx+36)*len+row)*432;
                d.stride=73*len*432;
            }
            d.h=!corner && ay<=48?(dx<0?h1:h0)+((dy+48)*10+(ax%10))*288*3:0;
            const unsigned flags=(dx<0?8:0)|(dy<0?16:0)|(corner?1:0)|(direct?4:0);
            d.meta=int((unsigned(kx)<<8)|(unsigned(extra)<<16)|(flags<<24));
        }
    }
    template<class N,class D> size_t run(const N& n,size_t count,D& out,size_t first=0) const {
        using V=__m256i;
        auto lit=[](int x){return _mm256_set1_epi32(x);};
        auto add=[](V a,V b){return _mm256_add_epi32(a,b);};
        auto mul=[](V a,V b){return _mm256_mullo_epi32(a,b);};
        const int *mem=reinterpret_cast<const int*>(rows.data());
        size_t i=0;
        for(;i+8<=count;i+=8) {
            auto load=[&](const auto* p){return _mm256_load_si256(reinterpret_cast<const V*>(p+i));};
            auto put=[&](auto* p,V value){_mm256_store_si256(reinterpret_cast<V*>(p+first+i),value);};
            const auto dx=load(n.dx),dy=load(n.dy),ay=_mm256_abs_epi32(dy);
            const auto ky=_mm256_srli_epi32(mul(ay,lit(683)),13);
            auto far=add(_mm256_sub_epi32(ay,mul(ky,lit(12))),lit(97));
            far=add(far,_mm256_and_si256(_mm256_srai_epi32(dy,31),lit(12)));
            const auto yc=_mm256_blendv_epi8(far,add(dy,lit(48)),_mm256_cmpgt_epi32(lit(49),ay));
            const auto index=_mm256_slli_epi32(add(mul(add(dx,lit(119)),lit(ycodes)),yc),2);
            auto gather=[&](int j){return _mm256_i32gather_epi32(mem+j,index,4);};
            const auto src=load(n.sp),dst=load(n.tp),flags=gather(3);
            const auto corner=_mm256_cmpeq_epi32(_mm256_and_si256(flags,lit(1<<24)),lit(1<<24));
            const auto direct=_mm256_cmpeq_epi32(_mm256_and_si256(flags,lit(4<<24)),lit(4<<24));
            const auto inactive=_mm256_or_si256(load(n.zero),_mm256_cmpeq_epi32(load(n.valid),lit(0)));
            const auto doff=_mm256_blendv_epi8(_mm256_slli_epi32(dst,2),add(dst,_mm256_srli_epi32(dst,1)),corner);
            auto vp=add(add(gather(0),mul(src,gather(2))),doff);
            const auto hbase=gather(1);
            const auto ho=add(hbase,add(mul(src,lit(97*10*288*3)),mul(dst,lit(3))));
            put(out.h,_mm256_andnot_si256(_mm256_or_si256(inactive,_mm256_cmpeq_epi32(hbase,lit(0))),ho));
            put(out.v,_mm256_andnot_si256(inactive,vp));
            put(out.s,_mm256_and_si256(corner,_mm256_slli_epi32(_mm256_and_si256(dst,lit(1)),2)));
            put(out.m0,_mm256_or_si256(load(n.geo),_mm256_slli_epi32(dst,16)));
            auto ms=_mm256_or_si256(ky,_mm256_or_si256(flags,_mm256_and_si256(inactive,lit(2<<24))));
            put(out.m1,_mm256_or_si256(ms,_mm256_and_si256(direct,_mm256_slli_epi32(src,16))));
        }
        return i;
    }
};
}
