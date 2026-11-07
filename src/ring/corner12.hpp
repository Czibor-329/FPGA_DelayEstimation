#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>
#include "runtime/corner_simd_fast.hpp"
#include "runtime/ring12.hpp"
#include "sprint_u12.hpp"

namespace corner12 {
inline constexpr size_t SOURCES=208,POINTS=73*73,TARGETS=288;
inline constexpr size_t SOURCE_VALUES=POINTS*TARGETS;
inline constexpr size_t VALUES=SOURCES*SOURCE_VALUES;
inline constexpr size_t PACKED_BYTES=VALUES/2*3;
inline constexpr size_t GUARD_BYTES=3;
inline constexpr size_t SOURCE_U16_BYTES=SOURCE_VALUES*2;
inline uint64_t audited_values=0;
inline unsigned original_max=0;
inline void need(bool b,const char*s){if(!b)throw std::runtime_error(s);}
inline uint16_t read(const uint8_t* data,size_t index){return ring12::read_scalar(data+ring12::byte_offset(index),ring12::shift(index));}

// Reader and terminal expansion are the original unchanged implementations.
// Only one 3.07MB u16 output slice exists, reused for all208 sources.
template<bool Audit=false>
inline void load_expand(const std::string& path,const corepack::Tables& v,
                        const hcorepack::Tables& h,uint8_t* output){
    static_assert(SOURCE_VALUES%2==0,"complete source packed pairs");
    corner_precision_fast::Reader input(path);
    std::vector<uint16_t> middle(corner_precision_fast::S);
    std::vector<uint16_t> expanded(SOURCE_VALUES);
    for(size_t src=0;src<SOURCES;++src){
        input.source(int(src),v,h,middle.data());
        corner_expand_fast::source(middle.data(),expanded.data(),int(src));
        const size_t first=src*SOURCE_VALUES;
        static_assert(SOURCE_VALUES%16==0);
        for(size_t i=0;i<SOURCE_VALUES;i+=16) {
            const auto values=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(expanded.data()+i));
            sprint_u12::put(output+(first+i)/2*3,values);
        }
        // Also makes source-tail four-byte audit reads defined before the next
        // source is written. The next source overwrites these temporary zeros.
        std::memset(output+(first+SOURCE_VALUES)/2*3,0,GUARD_BYTES);
        if constexpr(Audit)for(size_t i=0;i<SOURCE_VALUES;++i){
            need(read(output,first+i)==expanded[i],"streamed packed C differs from original u16 expansion");
            original_max=std::max(original_max,unsigned(expanded[i]));++audited_values;
        }
    }
    input.finish();
    if constexpr(Audit)need(audited_values==VALUES,"streamed C audit count");
}
}
