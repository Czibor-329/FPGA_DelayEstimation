#pragma once
#include "../architecture/arch_data.hpp"
#include "../architecture/core_data.hpp"
#include <array>
#include <cstdint>
#include <cstring>
#include <stdexcept>

namespace csv_io::role_ids {
inline constexpr unsigned raw_tag=512;
template<bool Source>
constexpr auto make_codes() {
    std::array<uint16_t,arch::NP> codes{};
    std::array<bool,Source?208:288> seen{};
    for(unsigned raw=0;raw<arch::NP;++raw) {
        const int model=Source?coredata::srcmap[raw]:coredata::dstmap[raw];
        const int hop=Source?arch::net_to[raw]:arch::net_from[raw];
        const bool canonical=model>=0 && hop<0;
        codes[raw]=static_cast<uint16_t>(canonical?unsigned(model):raw_tag+raw);
        if(canonical) {
            if(unsigned(model)>=seen.size() || seen[model])throw "canonical identifier must be one-to-one";
            seen[model]=true;
        }
    }
    for(bool used:seen)if(!used)throw "missing canonical port";
    return codes;
}
inline constexpr auto source_code=make_codes<true>(), target_code=make_codes<false>();
static_assert([]{
    for(unsigned i=0;i<arch::NP;++i)
        if((source_code[i]<raw_tag)==(target_code[i]<raw_tag))return false;
    return true;
}(),"canonical source and target spellings must partition the architecture");

constexpr auto inverse(const std::array<uint16_t,arch::NP>& codes) {
    std::array<uint32_t,raw_tag+arch::NP> ids{};
    for(unsigned p=0;p<arch::NP;++p) {
        ids[raw_tag+p]=p;
        ids[codes[p]]=p;
    }
    return ids;
}
inline constexpr auto source_raw=inverse(source_code), target_raw=inverse(target_code);

template<bool Source>
inline uint16_t encode(unsigned p) {
    if(p>=arch::NP)throw std::runtime_error("CSV port outside architecture");
    return (Source?source_code:target_code)[p];
}

// Preserve the existing prefix hash, digit position and token length. The
// encoded ID is affine in the digit in every supported architecture group.
struct Descriptors {
    std::array<uint32_t,512> from{},to{};
    static unsigned key(const char* text) {
        uint32_t v;
        std::memcpy(&v,text,sizeof(v));
        return (v*460097415u)>>23;
    }
    void build(const std::array<uint32_t,512>& raw) {
        std::array<unsigned,512> maxima{};
        for(unsigned p=0;p<arch::NP;++p) {
            const char* name=arch::names[p];
            const auto k=key(name), d=raw[k];
            const unsigned i=(unsigned(name[(d>>16)&7])&15)&(d>>24);
            if((d&4095)+i!=p)throw std::runtime_error("CSV port grammar mismatch");
            if(i>maxima[k])maxima[k]=i;
        }
        for(unsigned k=0;k<raw.size();++k) {
            const unsigned d=raw[k], base=d&4095, last=maxima[k];
            if(base+last>=arch::NP)throw std::runtime_error("CSV port prefix range");
            auto pack=[&](const auto& ids) {
                const int step=last?int(ids[base+1])-int(ids[base]):0;
                bool affine=step>=0 && step<32;
                for(unsigned i=0;i<=last;++i)
                    affine=affine && int(ids[base+i])==int(ids[base])+int(i)*step;
                // For fixed tokens the inspected byte has zero weight, so all
                // its low-nibble values are accepted. Mark any future non-affine
                // group for the existing raw decoder plus the role lookup.
                const unsigned maximum=last?last:15;
                return ids[base] | (d&0x7f000u) | (maximum<<20) |
                       (affine?(unsigned(step)<<24):0x80000000u);
            };
            from[k]=pack(source_code);to[k]=pack(target_code);
        }
    }
};
}
