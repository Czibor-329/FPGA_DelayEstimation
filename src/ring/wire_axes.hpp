#pragma once
#include <array>
#include <immintrin.h>
namespace wire_axes {
// Each signed axis fits L1. Common far rows load one word per axis, even
// when their Y quotient and direction differ across the eight lanes.
struct Tables {
    std::array<int,239> x{};
    std::array<int,1099> y{};
    std::array<int,97> near_y{};
    uint32_t v0,v1,h0,h1,corner,ring;
    Tables(uint32_t a,uint32_t b,uint32_t c,uint32_t d,uint32_t e,uint32_t f):v0(a),v1(b),h0(c),h1(d),corner(e),ring(f){
        for(int dx=-119;dx<=119;++dx){
            const int ax=std::abs(dx),kx=ax/10,extra=std::max(0,kx-6);
            const int col=69+dx-(dx<0?-10:10)*extra;
            x[dx+119]=(col*54)|(kx<<13)|(extra<<17)|((dx<0?8:0)<<24);
        }
        for(int dy=-549;dy<=549;++dy){
            const int ay=std::abs(dy);
            y[dy+549]=(ay/12)|((ay%12)*1152)|(72*((ay>42)+(ay>48)+(ay>59)+(ay>71)+(ay>94))<<16)|((dy<0?16:0)<<24);
        }
    }
    template<bool Far = false,class D> __attribute__((always_inline)) __m256i run8(__m256i dx,__m256i dy,__m256i src,__m256i dst,__m256i geo,D& o,size_t first) const {
        using V=__m256i;
        auto k=[](int a){return _mm256_set1_epi32(a);};
        auto plus=[](V a,V b){return _mm256_add_epi32(a,b);};
        auto times=[&](V a,int b){return _mm256_mullo_epi32(a,k(b));};
        auto load=[](const int* p){return _mm256_load_si256((const V*)p);};
        auto put=[&](uint32_t* p,V v){_mm256_store_si256((V*)(p+first),v);};

        V a=_mm256_i32gather_epi32(x.data()+119,dx,4);
        V b=_mm256_i32gather_epi32(y.data()+549,dy,4);
        V ax=_mm256_abs_epi32(dx),ay=_mm256_abs_epi32(dy);
        V va=plus(times(src,139*12*1152),_mm256_slli_epi32(dst,2));
        V vb=plus(_mm256_slli_epi32(_mm256_and_si256(a,k(8191)),8),_mm256_and_si256(b,k(0x3f80)));
        V vp=plus(plus(va,vb),_mm256_blendv_epi8(k(v0),k(v1),_mm256_srai_epi32(dy,31)));
        V hp=k(0),shift=k(0);
        V meta=_mm256_or_si256(_mm256_or_si256(_mm256_and_si256(_mm256_srli_epi32(a,5),k(15<<8)),
                    _mm256_and_si256(_mm256_srli_epi32(a,1),k(7<<16))),
                    _mm256_or_si256(_mm256_and_si256(a,k(8<<24)),_mm256_and_si256(b,k((16<<24)|63))));
        V near=_mm256_cmpgt_epi32(k(49),ay);
        if(!Far && !_mm256_testz_si256(near,near)) {
            V nc=_mm256_and_si256(_mm256_cmpgt_epi32(k(37),ax),near);
            V inner=_mm256_cmpgt_epi32(k(37),ay);
            V rrow=_mm256_blendv_epi8(_mm256_sub_epi32(dy,k(25)),plus(dy,k(48)),_mm256_srai_epi32(dy,31));
            V span=plus(times(src,73),plus(dx,k(36)));
            V row=_mm256_blendv_epi8(plus(times(span,24),rrow),plus(times(span,73),plus(dy,k(36))),inner);
            V addr=plus(_mm256_blendv_epi8(k(ring),k(corner),inner),plus(times(row,432),plus(dst,_mm256_srli_epi32(dst,1))));
            vp=_mm256_blendv_epi8(vp,addr,nc);
            V rem=_mm256_sub_epi32(ax,times(_mm256_and_si256(_mm256_srli_epi32(a,13),k(15)),10));
            V hpoint=plus(times(plus(times(src,97),plus(dy,k(48))),10),rem);
            V habs=plus(_mm256_blendv_epi8(k(h0),k(h1),_mm256_srai_epi32(dx,31)),plus(times(hpoint,864),times(dst,3)));
            hp=_mm256_and_si256(_mm256_andnot_si256(nc,near),habs);
            shift=_mm256_and_si256(nc,_mm256_slli_epi32(_mm256_and_si256(dst,k(1)),2));
            V direct=_mm256_cmpeq_epi32(_mm256_or_si256(dx,dy),k(0));
            meta=_mm256_or_si256(meta,_mm256_or_si256(_mm256_and_si256(nc,k(1<<24)),_mm256_and_si256(direct,_mm256_or_si256(k(4<<24),_mm256_slli_epi32(src,16)))));
        }
        put(o.v,vp);put(o.h,hp);put(o.s,shift);put(o.m1,meta);
        put(o.m0,_mm256_or_si256(geo,_mm256_slli_epi32(dst,16)));
        return _mm256_and_si256(_mm256_srli_epi32(b,16),k(511));
    }
};
}
