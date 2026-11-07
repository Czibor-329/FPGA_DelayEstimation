#pragma once
#include <array>
#include <map>
#include <vector>
#include <immintrin.h>
namespace sprint_median {
class Quadrants {
    static constexpr int sites=120*550;
    std::vector<uint32_t> packed_[2];
    std::vector<uint8_t> payload_;
    std::vector<int> value_by_port_;
    alignas(32) int rows_[2][550]{};
public:
    Quadrants(const uint16_t* original,const uint8_t* values,size_t classes):payload_(288,0) {
        std::vector<unsigned> map(classes);
        for(size_t c=0;c<classes;c++) {
            const uint8_t* v=values+288*c;
            bool active=false; for(int i=0;i<288;i++)active|=(v[i]!=0);
            if(!active)continue;
            map[c]=payload_.size()/288;
            if(map[c]>255)throw std::runtime_error("more than 255 active median classes");
            payload_.insert(payload_.end(),v,v+288);
        }
        payload_.resize(payload_.size()+4,0);
        for(int side=0;side<2;side++){
            packed_[side].resize(sites);
            for(int site=0;site<sites;site++) {
                unsigned word=0;
                for(int q=0;q<4;q++) word|=map[original[(4*side+q)*sites+site]]<<(8*q);
                packed_[side][site]=word;
            }
            std::vector<uint32_t> unique;
            for(int y=0;y<550;y++){
                const uint32_t* row=packed_[side].data()+120*y;
                size_t first=0;
                for(;first<unique.size();first+=120) if(std::memcmp(unique.data()+first,row,120*sizeof(*row))==0)break;
                if(first==unique.size())unique.insert(unique.end(),row,row+120);
                rows_[side][y]=int(first<<10)|(y/50<<6)|arch::gy[y]|((y%100)/25);
            }
            packed_[side].swap(unique);
        }
        // One row per distinct quartet of endpoint classes, shared between both sides.
        std::map<uint32_t,int> row_base;
        for(auto& side:packed_) for(auto& word:side) {
            const auto [it,fresh]=row_base.emplace(word,int(value_by_port_.size()));
            if(fresh) for(int port=0;port<288;++port) {
                uint32_t packed=0;
                for(unsigned q=0;q<4;++q)
                    packed |= uint32_t(payload_[288*((word>>(8*q))&255)+port])<<(8*q);
                value_by_port_.push_back(int(packed));
            }
            word=it->second;
        }
    }
    const int* fixed_port_values(int side,int index)const {
        return value_by_port_.data()+packed_[side][index];
    }
    template<int Side>
    __attribute__((always_inline)) inline __m256i axis(__m256i y) const {return _mm256_i32gather_epi32(rows_[Side],y,4);}
    __attribute__((always_inline)) inline __m256i resolve8(__m256i dx,__m256i dy,__m256i sp,__m256i tp,__m256i correction_valid,__m256i source_index,__m256i target_index) const {
        auto lit=[](int x){return _mm256_set1_epi32(x);};
        const auto z=lit(0);
        auto shift=_mm256_or_si256(_mm256_and_si256(_mm256_srai_epi32(dx,31),lit(8)),
                                   _mm256_and_si256(_mm256_srai_epi32(dy,31),lit(16)));
        const auto a=_mm256_i32gather_epi32((const int*)packed_[0].data(),source_index,4);
        const auto b=_mm256_i32gather_epi32((const int*)packed_[1].data(),target_index,4);
        const auto av=_mm256_i32gather_epi32(value_by_port_.data(),_mm256_add_epi32(a,sp),4);
        const auto bv=_mm256_i32gather_epi32(value_by_port_.data(),_mm256_add_epi32(b,tp),4);
        const auto value=_mm256_and_si256(correction_valid,_mm256_and_si256(lit(255),
            _mm256_max_epu8(_mm256_srlv_epi32(av,shift),_mm256_srlv_epi32(bv,shift))));
        return value;
    }
};
}
