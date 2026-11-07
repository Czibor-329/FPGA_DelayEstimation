#pragma once
// Optional fixed16-lane startup kernel. Query layout and values are unchanged.
// The registered static plan preserves every original Arc coefficient once.
#include "terminal_pair_cse_plan.hpp"
#include "../architecture/core_data.hpp"
#include <array>
#include <cstdint>
#include <immintrin.h>
#include <stdexcept>

namespace terminal_pair_cse16 {
inline constexpr int B=64,LANES=16,NP=160,NT=288,MAX_CATEGORIES=7,INF=16000;
static_assert(terminal_pair_cse_plan::GROUPS==412 && terminal_pair_cse_plan::INPUTS==NP &&
              terminal_pair_cse_plan::TARGETS==NT && terminal_pair_cse_plan::INF==INF);
inline constexpr size_t SCRATCH_BYTES=terminal_pair_cse_plan::GROUPS*LANES*sizeof(int16_t);
static_assert(SCRATCH_BYTES==13184);
constexpr bool plan_matches_original_arcs(){
    for(int t=0;t<NT;++t){
        std::array<int,NP> coefficient{};for(auto& value:coefficient)value=-1;
        int count=0;
        for(int j=terminal_pair_cse_plan::direct_offsets[t];j<terminal_pair_cse_plan::direct_offsets[t+1];++j){
            auto a=terminal_pair_cse_plan::direct_terms[j];
            if(a.index>=NP||a.cost>135||coefficient[a.index]>=0)return false;
            coefficient[a.index]=a.cost;++count;
        }
        for(int j=terminal_pair_cse_plan::reference_offsets[t];j<terminal_pair_cse_plan::reference_offsets[t+1];++j){
            auto a=terminal_pair_cse_plan::reference_terms[j];
            if(a.index>=terminal_pair_cse_plan::GROUPS||a.cost>135)return false;
            auto p=terminal_pair_cse_plan::pairs[a.index];
            if(p.p>=NP||p.q>=NP||p.p==p.q||p.offset_p>18||p.offset_q>18)return false;
            if(coefficient[p.p]>=0||coefficient[p.q]>=0)return false;
            coefficient[p.p]=a.cost+p.offset_p;coefficient[p.q]=a.cost+p.offset_q;count+=2;
        }
        if(count!=coredata::counts[t])return false;
        for(int j=0;j<coredata::counts[t];++j){
            int at=t*coredata::FAN_PAD+j;
            if(coefficient[coredata::indices[at]]!=coredata::costs[at])return false;
        }
    }
    return true;
}
static_assert(plan_matches_original_arcs(),"CSE no longer reconstructs the complete frozen Arc matrix");

// Layout remains [category][port or target][64]. All 64 input lanes must be
// readable; partial input tiles have their unused lanes initialized to INF.
// A category-inactive port is never read, even if its input bytes are finite.
inline void propagate(const int16_t* input,const uint8_t* active,int nc,int16_t* output) {
    if(nc<0||nc>MAX_CATEGORIES)throw std::runtime_error("CSE category range");
    alignas(32) std::array<int16_t,terminal_pair_cse_plan::GROUPS*LANES> groups;
    std::array<uint8_t,terminal_pair_cse_plan::GROUPS> live;
    const auto infinity=_mm256_set1_epi16(INF);
    for(int c=0;c<nc;++c){
        const unsigned bit=1u<<c;
        for(int g=0;g<terminal_pair_cse_plan::GROUPS;++g){
            const auto p=terminal_pair_cse_plan::pairs[g];
            live[g]=uint8_t((active[p.p]|active[p.q])&bit);
        }
        for(int b=0;b<B;b+=LANES){
            for(int g=0;g<terminal_pair_cse_plan::GROUPS;++g){
                if(!live[g])continue; // no later read of this scratch row
                const auto p=terminal_pair_cse_plan::pairs[g];
                auto value=infinity;
                if(active[p.p]&bit)
                    value=_mm256_min_epi16(value,_mm256_add_epi16(
                        _mm256_loadu_si256(reinterpret_cast<const __m256i*>(input+(c*NP+p.p)*B+b)),
                        _mm256_set1_epi16(p.offset_p)));
                if(active[p.q]&bit)
                    value=_mm256_min_epi16(value,_mm256_add_epi16(
                        _mm256_loadu_si256(reinterpret_cast<const __m256i*>(input+(c*NP+p.q)*B+b)),
                        _mm256_set1_epi16(p.offset_q)));
                // Min with INF is necessary before applying an outer offset.
                _mm256_store_si256(reinterpret_cast<__m256i*>(groups.data()+g*LANES),value);
            }
            for(int t=0;t<NT;++t){
                auto value=infinity;
                for(int j=terminal_pair_cse_plan::direct_offsets[t];j<terminal_pair_cse_plan::direct_offsets[t+1];++j){
                    const auto term=terminal_pair_cse_plan::direct_terms[j];
                    if(!(active[term.index]&bit))continue;
                    auto candidate=_mm256_add_epi16(
                        _mm256_loadu_si256(reinterpret_cast<const __m256i*>(input+(c*NP+term.index)*B+b)),
                        _mm256_set1_epi16(term.cost));
                    value=_mm256_min_epi16(value,candidate);
                }
                for(int j=terminal_pair_cse_plan::reference_offsets[t];j<terminal_pair_cse_plan::reference_offsets[t+1];++j){
                    const auto term=terminal_pair_cse_plan::reference_terms[j];
                    if(!live[term.index])continue;
                    auto candidate=_mm256_add_epi16(
                        _mm256_load_si256(reinterpret_cast<const __m256i*>(groups.data()+term.index*LANES)),
                        _mm256_set1_epi16(term.cost));
                    value=_mm256_min_epi16(value,candidate);
                }
                _mm256_storeu_si256(reinterpret_cast<__m256i*>(output+(c*NT+t)*B+b),value);
            }
        }
    }
}
}
