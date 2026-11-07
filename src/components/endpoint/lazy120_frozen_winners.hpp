#pragma once
#include "../../architecture/arch_data.hpp"
#include "../../architecture/core_data.hpp"
#include "lazy120_frozen_winners_data.hpp"
#include <lzma.h>
#include <stdexcept>
#include <vector>

namespace endpoint_lazy120_frozen {
constexpr uint64_t model_fingerprint() {
    uint64_t h=14695981039346656037ULL;
    auto add=[&](int v){h=(h^uint32_t(v))*1099511628211ULL;};
    for(int v:{arch::NP,arch::NT,arch::W,arch::H,coredata::FAN_PAD,208,288,120,26,24})add(v);
    for(auto v:arch::offset)add(v);
    for(auto a:arch::edges){add(a.to);add(a.delay);}
    for(auto v:arch::net_to)add(v);
    for(auto v:arch::net_from)add(v);
    for(auto v:arch::net_type)add(v);
    for(auto v:arch::dx)add(v);
    for(auto v:arch::dy)add(v);
    for(auto v:arch::gx)add(v);
    for(auto v:arch::gy)add(v);
    for(auto b:arch::blocks){add(b.lo);add(b.hi);add(b.left);add(b.right);add(b.hcost);add(b.vcost);add(b.hc);add(b.vc);}
    for(auto v:arch::exists)add(v);
    for(auto v:coredata::srcmap)add(v);
    for(auto v:coredata::dstmap)add(v);
    for(auto v:coredata::counts)add(v);
    for(auto v:coredata::blocks)add(v);
    for(auto v:coredata::indices)add(v);
    for(auto v:coredata::costs)add(v);
    for(auto v:coredata::linecount)add(v);
    for(auto v:coredata::lines)add(v);
    for(auto v:coredata::direct)add(v);
    return h;
}
static_assert(model_fingerprint()==MODEL_FINGERPRINT,"frozen L120 architecture/core identity changed");
template<class ShapeArray> constexpr bool same_shapes(const ShapeArray& a) {
    if(a.size()!=120)return false;
    for(size_t h=0;h<120;++h)for(size_t k=0;k<2;++k)if(a[h][k]!=SHAPES[h][k])return false;
    return true;
}

// Fully decode before touching output. The XZ CRC64, exact consumption and
// exact output length reject damaged, truncated, concatenated or trailing data.
// One temporary decoded buffer plus an <=8MiB dictionary; no persistent copy.
inline void decode_bytes(const uint8_t* input,size_t input_size,uint8_t* output,size_t size) {
    if(!input||!output||size!=DECODED_BYTES)throw std::runtime_error("frozen L120 output contract");
    std::vector<uint8_t> transposed(DECODED_BYTES);
    uint64_t memory_limit=32ULL*1024*1024;
    size_t inpos=0,outpos=0;
    auto status=lzma_stream_buffer_decode(&memory_limit,0,nullptr,input,&inpos,input_size,
                                           transposed.data(),&outpos,transposed.size());
    if(status!=LZMA_OK||inpos!=input_size||outpos!=DECODED_BYTES)
        throw std::runtime_error("frozen L120 XZ corruption/length");
    if(lzma_crc64(transposed.data(),transposed.size(),0)!=TRANSPOSED_CRC64)
        throw std::runtime_error("frozen L120 decoded identity mismatch");
    constexpr size_t PAIRS=208*288;
    for(size_t h=0;h<120;++h)for(size_t pair=0;pair<PAIRS;++pair)
        output[h*PAIRS+pair]=transposed[pair*120+h];
}
inline void decode(uint8_t* output,size_t size) {
    decode_bytes(reinterpret_cast<const uint8_t*>(DATA),ENCODED_BYTES,output,size);
}
}
