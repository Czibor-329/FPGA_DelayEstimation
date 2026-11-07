#pragma once
#include "family_three_lines.hpp"
#include "../../tables/huge_allocator_pool.hpp"
#ifdef RING_EXPAND_NOINIT
#include "../../tables/expanded_noinit_allocator.hpp"
#endif
#include <cstdio>
#include <cstring>
#include <string>
#ifdef RING_PAIR_COST_REGISTER
#include <immintrin.h>
#endif
namespace family_direct {
inline constexpr auto pair_costs=[](){std::array<uint32_t,32> values{};
    for(int s=0;s<2;++s)for(int p=0;p<16;++p){int a=p<10?family_three::pairs[p][0]:0,b=p<10?family_three::pairs[p][1]:0;
        values[s*16+p]=family_envelope::costs[s][a]|(family_envelope::costs[s][b]<<8);}
    return values;}();
#ifdef RING_PAIR_COST_REGISTER
inline constexpr auto packed_pair_costs=[](){std::array<uint32_t,8> words{};
    for(int i=0;i<32;++i){const auto v=pair_costs[i];
        const unsigned a=(v&255)-125,b=(v>>8)-125;
        if(a>15||b>15)throw "pair costs exceed packed nibbles";
        words[i/4]|=(a|(b<<4))<<(8*(i%4));}
    return words;}();
inline __m256i pair_costs8(__m256i index,__m256i active){
    const auto table=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(packed_pair_costs.data()));
    const auto word=_mm256_permutevar8x32_epi32(table,_mm256_srli_epi32(index,2));
    const auto shift=_mm256_slli_epi32(_mm256_and_si256(index,_mm256_set1_epi32(3)),3);
    const auto code=_mm256_srlv_epi32(word,shift);
    const auto a=_mm256_add_epi32(_mm256_and_si256(code,_mm256_set1_epi32(15)),_mm256_set1_epi32(125));
    const auto b=_mm256_add_epi32(_mm256_and_si256(_mm256_srli_epi32(code,4),_mm256_set1_epi32(15)),_mm256_set1_epi32(125));
    return _mm256_and_si256(_mm256_or_si256(a,_mm256_slli_epi32(b,8)),active);
}
#endif
class Tables {
    static void read(void* p,size_t bytes,const std::string& path){FILE*f=fopen(path.c_str(),"rb");if(!f)throw std::runtime_error("missing "+path);
        bool ok=fread(p,1,bytes,f)==bytes && fgetc(f)==EOF;fclose(f);if(!ok)throw std::runtime_error("direct file size/read");}
public:
#ifdef RING_EXPAND_NOINIT
    std::array<expanded_noinit::Vector<uint8_t>,2> desc;
#else
    std::array<HugeVector<uint8_t>,2> desc;
#endif
    std::array<int32_t,576> minimum;
    void load(const std::string& dir){
        for(int s=0;s<2;++s){desc[s].resize(size_t(208)*139*12*288*4);read(desc[s].data(),desc[s].size(),dir+"/family-direct-s"+std::to_string(s)+".bin");}
        int16_t values[576];read(values,sizeof(values),dir+"/family-direct-minimum.bin");
        for(int i=0;i<576;++i)minimum[i]=values[i];
#ifdef FAMILY_GLOBAL_BASE
        for(int sign=0;sign<2;++sign){auto* words=reinterpret_cast<uint32_t*>(desc[sign].data());
            for(size_t i=0;i<desc[sign].size()/4;++i){uint32_t v=words[i];int base=int(v&1023)+minimum[sign*288+i%288]-39;
                if(base<0||base>1023)throw std::runtime_error("global direct base overflow");
                words[i]=(v&~uint32_t(1023))|uint32_t(base);}
        }
#endif
    }
    int evaluate(const void* p,int,int target,int sign,int kx,int ky)const{
        uint32_t v;std::memcpy(&v,p,4);auto costs=pair_costs[sign*16+(v>>28)];
        int value=std::min(ky*family_envelope::costs[sign][0],std::min(ky*int(costs&255)-int((v>>10)&511),ky*int(costs>>8)-int((v>>19)&511)));
#ifdef FAMILY_GLOBAL_BASE
        return value+int(v&1023)+39+125*kx;
#else
        return value+int(v&1023)+minimum[sign*288+target]+125*kx;
#endif
    }
};
}
