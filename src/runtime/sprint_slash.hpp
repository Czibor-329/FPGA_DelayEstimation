#pragma once
#include "wire_lex.hpp"
namespace slash_reader {
struct Decimals {
    uint32_t decoded[4096]{};
    constexpr Decimals() {
        for(unsigned i=0;i<4096;++i) {
            unsigned a=i&15,b=(i>>4)&15,c=i>>8;
            // The least significant nibble is the first of the three bytes.
            unsigned n=b==15?1:a==15?2:3;
            unsigned value=n==1?c:n==2?10*b+c:100*a+10*b+c;
            decoded[i]=(3-n)*4*65536+value;
        }
    }
};
inline constexpr Decimals digits;
struct XY { uint32_t xy; int slash_offset; };
__attribute__((target("bmi2"),always_inline)) inline XY site(const char* slash) {
    uint64_t word; std::memcpy(&word,slash-7,8);
    const unsigned d=_pext_u64(word,0x000f0f0f0f0f0f0full);
    const unsigned y=digits.decoded[d>>16];
    const unsigned width=_pext_u64(word,(1ull<<38)|(1ull<<46));
    const unsigned x=digits.decoded[(d>>(4*width))&4095];
    return {(y<<16)|uint16_t(x),int(11-((y>>16)+(x>>16))/4)};
}
struct Shuffles {
    alignas(32) uint8_t data[16][32]{};
    constexpr Shuffles() {
        for(unsigned key=0;key<16;key++) for(unsigned side=0;side<2;side++) {
            int bits=(key>>(2*side))&3, width=(bits&2)?1:(bits&1)?2:3;
            auto* row=data[key]+16*side;
            for(int j=0;j<16;j++)row[j]=128;
            for(int j=0;j<3;j++)row[j]=3-width+j;
            for(int j=3-width;j<3;j++)row[4+j]=4+j;
        }
    }
};
inline constexpr Shuffles shuffles;
#include "lex8.hpp"
#include "repeated_prefix.hpp"
__attribute__((target("bmi2,popcnt"))) inline size_t batch(char*& at,const char* end,Row* rows,size_t capacity,const PortMap& ports,NormalizeLayout& layout) {
    if(const size_t shared=shared_prefix(at,end,capacity,layout))return shared;
    uint16_t pos[2*NormalizeLayout::capacity+68];
    const auto separator=_mm256_set1_epi8('/');
    size_t tokens=0;
    const size_t boundary=std::min<size_t>(end-at-64,capacity*48);
    for(size_t i=0;i+64<=boundary && tokens<2*capacity;i+=64) {
        const auto a=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(at+i));
        const auto b=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(at+i+32));
        uint64_t m=unsigned(_mm256_movemask_epi8(_mm256_cmpeq_epi8(a,separator)))|
                   (uint64_t(unsigned(_mm256_movemask_epi8(_mm256_cmpeq_epi8(b,separator))))<<32);
        const size_t count=__builtin_popcountll(m);
        for(unsigned k=0;k<4;k++) {
            pos[tokens+k]=uint16_t(i+__builtin_ctzll(m|1ull<<63));
            m&=m-1;
        }
        for(unsigned k=4;m;++k,m&=m-1)
            pos[tokens+k]=uint16_t(i+__builtin_ctzll(m));
        tokens+=count;
    }
    const size_t n=std::min(capacity,tokens/2);
    const char* next=at;
    size_t i=four_rows(at,pos,n,rows,layout,next);
    layout.span_base=at;
    layout.span_rows=i;
    layout.boundaries[0]=0;
    for(;i<n;++i) {
        const char* a=at+pos[2*i],*b=at+pos[2*i+1];
        if(a<at+7 || b<a+7)break;
        uint16_t from,to;
#ifdef COMPACT_CSV_ROLE_IDS
        const uint32_t fa=wire_lex::ports.decode(a+1),fb=wire_lex::ports.decode(b+1);
        if(!fa || !fb)break;
        from=fa&1023;to=(fb>>10)&1023;
        const char* first_end=a+1+(fa>>20);
        const char* last_end=b+1+(fb>>20);
#else
        const char* first_end=ports.parse(a+1,from);
        const char* last_end=ports.parse(b+1,to);
#endif
        const char* target_start=first_end+1;
        while(target_start<b && (*target_start==' ' || *target_start=='\t'))++target_start;
        if(size_t(a-next-7)>4 || size_t(b-target_start-7)>4 ||
           *next!='S' || *first_end!=',' || *target_start!='S')break;
        const char* after=last_end;
        if (*after!='\n') {
            if (*after!=',' && *after!='\r') break;
            const char* lf=static_cast<const char*>(std::memchr(after,'\n',std::min<ptrdiff_t>(16,end-after)));
            if (!lf) break;
            after=lf;
        }
        const unsigned x=site(a).xy, y=site(b).xy;
        rows[i].text=next;rows[i].text_size=last_end-next;
        layout.xy1[i]=x;
        layout.px[i]=from|(y<<16);
        layout.yp[i]=(y>>16)|(uint32_t(to)<<16);
        next=after+1;
    }
    if(i)at=const_cast<char*>(next);
    return i;
}
}
