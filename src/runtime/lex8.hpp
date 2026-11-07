#include "affine_ports.hpp"
#include "site_fragments.hpp"
// Decode four consecutive two-column rows. Each vector lane describes a pin.
// The general reader resumes at the first group with another CSV layout.
inline __m256i nibble_pack(__m256i bytes) {
    const auto nib=_mm256_and_si256(bytes,_mm256_set1_epi8(15));
    const auto pairs=_mm256_maddubs_epi16(nib,_mm256_set1_epi16(0x1001));
    return _mm256_madd_epi16(pairs,_mm256_set1_epi32(0x01000001));
}
inline __m128i take_four(__m256i v,int parity) {
    const auto order=_mm256_setr_epi32(0,2,4,6,1,3,5,7);
    const auto two=_mm256_permutevar8x32_epi32(v,order);
    return parity?_mm256_extracti128_si256(two,1):_mm256_castsi256_si128(two);
}
__attribute__((target("bmi2"))) inline size_t four_rows(const char* base,const uint16_t* positions,size_t n,
                                       Row* rows,NormalizeLayout& layout,const char*& next) {
    using V=__m256i;
    auto k=[](int v){return _mm256_set1_epi32(v);};
    auto add=[](V a,V b){return _mm256_add_epi32(a,b);};
    auto sub=[](V a,V b){return _mm256_sub_epi32(a,b);};
    auto get=[&](V i,int off){return _mm256_i32gather_epi32(reinterpret_cast<const int*>(base+off),i,1);};
    auto put=[](auto* at,__m128i v){_mm_storeu_si128(reinterpret_cast<__m128i*>(at),v);};
    size_t i=0;
    if (n<4 || positions[0]<7 || *base!='S')return 0;
    for(;i+4<=n;i+=4){
        const V pos=_mm256_cvtepu16_epi32(_mm_loadu_si128((const __m128i*)(positions+2*i)));
        V front=get(pos,-7),back=get(pos,-3);
        // Bit 6 is clear in decimal digits and set in the underscore.
        // A one-digit field also contains the prior prefix byte; ignore it.
        auto width_short=[&](V raw){
            return _mm256_min_epi32(k(2),_mm256_srli_epi32(_mm256_maddubs_epi16(_mm256_and_si256(raw,k(0x4040)),k(0x0201)),6));
        };
        const V short_y=width_short(back),shift_y=_mm256_slli_epi32(short_y,3);
        V xbytes=_mm256_or_si256(_mm256_srlv_epi32(front,shift_y),_mm256_sllv_epi32(back,sub(k(32),shift_y)));
        const V short_x=width_short(xbytes),shift_x=_mm256_slli_epi32(short_x,3);
        auto decimal=[&](V raw,V shift){
            V digits=_mm256_and_si256(raw,_mm256_sllv_epi32(k(0x000f0f0f),shift));

            return _mm256_madd_epi16(_mm256_maddubs_epi16(digits,k(0x00010a64)),_mm256_set1_epi16(1));
        };
        V xy=_mm256_or_si256(decimal(xbytes,shift_x),_mm256_slli_epi32(decimal(back,shift_y),16));
        V starts=sub(pos,sub(k(11),add(short_x,short_y)));
        V prefix=get(pos,1),suffix=get(pos,5);
        const V families=_mm256_or_si256(_mm256_srli_epi32(_mm256_mullo_epi32(prefix,k(460097415)),23),_mm256_set1_epi64x(uint64_t(512)<<32));
        const V descriptor=_mm256_i32gather_epi32((const int*)affine_ports.descriptors.data(),families,4);
        const V increment=_mm256_maddubs_epi16(_mm256_and_si256(suffix,k(0x707)),_mm256_srli_epi32(descriptor,16));
        const V desc=add(_mm256_and_si256(descriptor,k(1023)),increment);
        const V lengths=_mm256_and_si256(_mm256_srli_epi32(descriptor,10),k(7));
        V ends=add(add(pos,k(1)),lengths);
        // Every pin starts immediately after the preceding delimiter.
        V prev=_mm256_permutevar8x32_epi32(ends,_mm256_setr_epi32(7,0,1,2,3,4,5,6));
        prev=_mm256_blend_epi32(add(prev,k(1)),k(int(next-base)),1);
        V shift=_mm256_slli_epi32(sub(lengths,k(4)),3);
        V syntax=_mm256_and_si256(_mm256_srlv_epi32(suffix,shift),k(255));
        V delimiters=_mm256_set1_epi64x((uint64_t(10)<<32)|44);
        V spacing=_mm256_xor_si256(prev,starts);
        if(!_mm256_testz_si256(spacing,spacing)) {
            // The documented CSV example has one space after the comma.
            // Only target pins may move by one byte, and that byte must be
            // whitespace. Source starts and LF boundaries remain unchanged.
            const V distance=sub(starts,prev);
            const V allowed=_mm256_set1_epi64x(uint64_t(1)<<32);
            V invalid=_mm256_or_si256(_mm256_cmpgt_epi32(distance,allowed),_mm256_cmpgt_epi32(k(0),distance));
            const V leading=_mm256_and_si256(get(prev,0),k(255));
            const V whitespace=_mm256_or_si256(_mm256_cmpeq_epi32(leading,k(' ')),_mm256_cmpeq_epi32(leading,k('\t')));
            invalid=_mm256_or_si256(invalid,_mm256_andnot_si256(whitespace,_mm256_cmpgt_epi32(distance,k(0))));
            spacing=invalid;
        }
        V bad=_mm256_or_si256(spacing,_mm256_xor_si256(syntax,delimiters));
        if(!_mm256_testz_si256(bad,bad))break;
        const __m128i target=take_four(xy,1);
        put(layout.xy1+i,take_four(xy,0));
        put(layout.px+i,_mm_or_si128(_mm_slli_epi32(target,16),take_four(_mm256_and_si256(desc,k(1023)),0)));
        put(layout.yp+i,_mm_or_si128(_mm_srli_epi32(target,16),take_four(_mm256_slli_epi32(desc,16),1)));
        const __m128i end_positions=_mm_add_epi32(take_four(ends,1),_mm_set1_epi32(1));
        const __m128i packed=_mm_packus_epi32(end_positions,end_positions);
        _mm_storel_epi64((__m128i*)(layout.boundaries+i+1),packed);
        next=base+_mm_extract_epi32(end_positions,3);
    }
    return i;
}
