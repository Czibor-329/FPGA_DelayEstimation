#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <immintrin.h>

// Architecture-only endpoint tables, initialized by Topology before CSV input.
// Four input pairs already form eight interleaved endpoint lanes in the parser.
namespace net_query_parser {
inline bool enabled=false;
inline std::array<uint32_t,2048> roles{};
inline std::array<uint32_t,4*9*120+3*9*550> axes{};
inline std::array<uint32_t,670> classes{};

template<class Source,class Target,class Axis,class X,class Y>
void configure(const Source& s,const Target& t,const Axis& a,const X& x,const Y& y) {
    for(unsigned i=0;i<1008;++i){roles[i]=s[i];roles[1024+i]=t[i];}
    std::copy(a.begin(),a.end(),axes.begin());
    for(unsigned i=0;i<120;++i)classes[i]=x[i];
    for(unsigned i=0;i<550;++i)classes[120+i]=y[i];
    enabled=true;
}

inline __m256i separate(__m256i v) {
    return _mm256_permutevar8x32_epi32(v,_mm256_setr_epi32(0,2,4,6,1,3,5,7));
}

template<class Layout>
inline void append(Layout& input,size_t row,__m256i xy,__m256i codes) {
    if(!enabled || !input.projection)return;
    auto k=[](int v){return _mm256_set1_epi32(v);};
    auto add=[](__m256i a,__m256i b){return _mm256_add_epi32(a,b);};
    auto gather=[](const auto& a,__m256i i){return _mm256_i32gather_epi32(reinterpret_cast<const int*>(a.data()),i,4);};
    auto delay=k(0),ports=codes,mapped_xy=xy;
    if(!_mm256_testz_si256(codes,k(512))) {
        const auto paired=_mm256_shuffle_epi32(xy,0xb1);
        if(!_mm256_testz_si256(_mm256_cmpeq_epi32(xy,paired),k(-1))) {
            alignas(32) uint32_t coordinates[8],original[8];
            _mm256_store_si256((__m256i*)coordinates,xy);
            _mm256_store_si256((__m256i*)original,codes);
            for(unsigned j=0;j<8;j+=2)if(coordinates[j]==coordinates[j+1] &&
                csv_io::role_ids::source_raw[original[j]]==csv_io::role_ids::target_raw[original[j+1]])return;
        }
        const auto desc=gather(roles,_mm256_or_si256(codes,_mm256_setr_epi32(0,1024,0,1024,0,1024,0,1024)));
        ports=_mm256_srli_epi32(desc,23);
        auto bad=_mm256_cmpgt_epi32(ports,_mm256_setr_epi32(207,287,207,287,207,287,207,287));
        const auto x=_mm256_and_si256(xy,k(65535)),y=_mm256_srli_epi32(xy,16);
        const auto vertical=_mm256_srai_epi32(_mm256_slli_epi32(desc,9),31);
        const auto cls=gather(classes,_mm256_blendv_epi8(add(y,k(120)),x,vertical));
        const auto base=add(cls,_mm256_blendv_epi8(x,y,vertical));
        const auto mapped=gather(axes,add(base,_mm256_and_si256(desc,k((1<<22)-1))));
        bad=_mm256_or_si256(bad,_mm256_cmpeq_epi32(mapped,k(-1)));
        if(!_mm256_testz_si256(bad,bad))return;
        delay=_mm256_srli_epi32(mapped,10);
        const auto mx=_mm256_blendv_epi8(_mm256_and_si256(mapped,k(1023)),x,vertical);
        const auto my=_mm256_blendv_epi8(y,_mm256_and_si256(mapped,k(1023)),vertical);
        mapped_xy=_mm256_or_si256(mx,_mm256_slli_epi32(my,16));
        input.projected_any_net=true;
    }
    auto& out=*input.projection;
    const auto coord=separate(mapped_xy),pid=separate(ports),fee=separate(delay);
    const auto dest=_mm256_extracti128_si256(coord,1);
    _mm_storeu_si128((__m128i*)(out.xy1+row),_mm256_castsi256_si128(coord));
    _mm_storeu_si128((__m128i*)(out.px+row),_mm_or_si128(_mm256_castsi256_si128(pid),_mm_slli_epi32(dest,16)));
    _mm_storeu_si128((__m128i*)(out.yp+row),_mm_or_si128(_mm_srli_epi32(dest,16),_mm_slli_epi32(_mm256_extracti128_si256(pid,1),16)));
    _mm_storeu_si128((__m128i*)(out.hop_delay+row),_mm_add_epi32(_mm256_castsi256_si128(fee),_mm256_extracti128_si256(fee,1)));
    input.projected_rows+=4;
}
}
