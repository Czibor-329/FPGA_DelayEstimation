#include "../../../tables/sprint_core_words.hpp"
#pragma once
#include "../logic_winners/asset.hpp"
namespace source_derived {
inline void generate_logic_source_selected_winners(int sign,sprint_storage::CoreWords& output,std::vector<uint32_t>&winner_masks,uint64_t&monotone_minima,uint64_t&selected_minima) {
    require(sign>=0 && sign<2 && output.size()==FULL_RECORDS,"shared prediction shape/sign");
    winner_masks.assign(size_t(48)*COORDINATES*REMAINDERS,0);
    const auto &hops=logic_hops();
    std::array<SourceHop,CANONICAL_SOURCES> identity{};
    std::array<bool,CANONICAL_SOURCES> present{};
    std::vector<int> used;
    for (const auto &source:hops) for (auto hop:source) {
        if (!present[hop.source]) {
            present[hop.source]=true;identity[hop.source]=hop;used.push_back(hop.source);
        } else require(identity[hop.source].dx==hop.dx && identity[hop.source].dy==hop.dy,"canonical net displacement ambiguity");
    }
    std::vector<PreparedCanonical> prepared(CANONICAL_SOURCES);
    std::array<std::array<int,1024>,6> gain{};
    for (int category=1;category<6;++category)
        for (int delta=1;delta<1024;++delta)
            for (int ky=4;ky<=45;++ky)
                gain[category][delta]+=(46-ky)*std::max(0,delta-ky*(V_COSTS[sign][category]-V_COSTS[sign][0]));
    for (int coordinate=0;coordinate<COORDINATES;++coordinate)
        for (int remainder=0;remainder<REMAINDERS;++remainder) {
            // canonical代价已含投影周期与125外推，logic源只需再加各自Arc delay。
            for (int source:used) {
                auto hop=identity[source];
                int shifted_x=coordinate-X_RADIUS-hop.dx,extrapolation=0;
                while (shifted_x>X_RADIUS) { shifted_x-=PERIOD;extrapolation+=125; }
                while (shifted_x<-X_RADIUS) { shifted_x+=PERIOD;extrapolation+=125; }
                auto [shifted_r,shift]=split_remainder(remainder-hop.dy*(sign ? -1 : 1));
                const uint32_t *input=output.data()+runtime_index(source,shifted_x+X_RADIUS,shifted_r);
                auto &entry=prepared[source];
                for (int target=0;target<TARGETS;target+=8) {
                    auto word=_mm256_loadu_si256(reinterpret_cast<const __m256i *>(input+target));
                    auto fast=_mm256_and_si256(word,_mm256_set1_epi32(4095));
                    auto category=_mm256_and_si256(_mm256_srli_epi32(word,12),_mm256_set1_epi32(7));
                    auto delta=_mm256_and_si256(_mm256_srli_epi32(word,16),_mm256_set1_epi32(255));
                    auto base=_mm256_add_epi32(fast,_mm256_set1_epi32(extrapolation+shift*V_COSTS[sign][0]));
                    _mm256_store_si256(reinterpret_cast<__m256i *>(entry.value[0]+target),base);
                    auto slow=_mm256_sub_epi32(fast,_mm256_slli_epi32(delta,1));
                    uint8_t active=0;
                    #pragma GCC unroll 5
                    for (int code=1;code<6;++code) {
                        auto matching=_mm256_cmpeq_epi32(category,_mm256_set1_epi32(code));
                        if (!_mm256_movemask_epi8(matching)) continue;
                        active|=uint8_t(1u<<code);
                        auto candidate=_mm256_add_epi32(slow,_mm256_set1_epi32(extrapolation+shift*V_COSTS[sign][code]));
                        auto selected=_mm256_blendv_epi8(_mm256_set1_epi32(100000000),candidate,matching);
                        _mm256_store_si256(reinterpret_cast<__m256i *>(entry.value[code]+target),selected);
                    }
                    entry.active[target/8]=active;
                }
            }
            for (int source=CANONICAL_SOURCES;source<TOTAL_SOURCES;++source) {
                alignas(32) uint8_t first_winner[6][TARGETS];
                std::memset(first_winner,255,sizeof(first_winner));
                unsigned hop_index=0;
                alignas(32) int minimum[6][TARGETS];
                for (auto &category:minimum) std::fill(std::begin(category),std::end(category),100000000);
                for (auto hop:hops[source-CANONICAL_SOURCES]) {
                    const auto &entry=prepared[hop.source];
                    auto cost=_mm256_set1_epi32(hop.cost);
                    for (int target=0;target<TARGETS;target+=8) {
                        auto fast=_mm256_load_si256(reinterpret_cast<const __m256i *>(entry.value[0]+target));
                        auto old=_mm256_load_si256(reinterpret_cast<const __m256i *>(minimum[0]+target));
                        auto candidate_fast=_mm256_add_epi32(fast,cost);
                        unsigned fast_improved=unsigned(_mm256_movemask_ps(_mm256_castsi256_ps(_mm256_cmpgt_epi32(old,candidate_fast))));
                        while(fast_improved){unsigned lane=unsigned(__builtin_ctz(fast_improved));fast_improved&=fast_improved-1;first_winner[0][target+lane]=uint8_t(hop_index);}
                        _mm256_store_si256(reinterpret_cast<__m256i *>(minimum[0]+target),_mm256_min_epi32(old,candidate_fast));
                        unsigned active=entry.active[target/8];
                        while (active) {
                            int code=__builtin_ctz(active);active&=active-1;
                            auto value=_mm256_load_si256(reinterpret_cast<const __m256i *>(entry.value[code]+target));
                            auto previous=_mm256_load_si256(reinterpret_cast<const __m256i *>(minimum[code]+target));
                            auto candidate_slow=_mm256_add_epi32(value,cost);
                            unsigned slow_improved=unsigned(_mm256_movemask_ps(_mm256_castsi256_ps(_mm256_cmpgt_epi32(previous,candidate_slow))));
                            while(slow_improved){unsigned lane=unsigned(__builtin_ctz(slow_improved));slow_improved&=slow_improved-1;first_winner[code][target+lane]=uint8_t(hop_index);}
                            _mm256_store_si256(reinterpret_cast<__m256i *>(minimum[code]+target),_mm256_min_epi32(previous,candidate_slow));
                        }
                    }
                    ++hop_index;
                }
                uint32_t union_mask=0;
                const size_t hop_count=hops[source-CANONICAL_SOURCES].size();
                require(hop_count>0 && hop_count<=32,"selected winner hop count exceeds mask width");
                alignas(32) uint8_t selected_category[TARGETS];
                // 选择规则与逐源直接算法完全一致，严格比较保留相同首个最大gain。
                uint32_t *destination=output.data()+runtime_index(source,coordinate,remainder);
                for (int target=0;target<TARGETS;target+=8) {
                    auto fast=_mm256_load_si256(reinterpret_cast<const __m256i *>(minimum[0]+target));
                    auto best_gain=_mm256_setzero_si256(),best_category=best_gain,best_delta=best_gain;
                    #pragma GCC unroll 5
                    for (int category=1;category<6;++category) {
                        auto slow=_mm256_load_si256(reinterpret_cast<const __m256i *>(minimum[category]+target));
                        auto delta=_mm256_sub_epi32(fast,slow);
                        auto index=_mm256_min_epi32(_mm256_max_epi32(delta,_mm256_setzero_si256()),_mm256_set1_epi32(1023));
                        auto benefit=_mm256_i32gather_epi32(gain[category].data(),index,4);
                        auto wins=_mm256_cmpgt_epi32(benefit,best_gain);
                        best_gain=_mm256_max_epi32(best_gain,benefit);
                        best_category=_mm256_blendv_epi8(best_category,_mm256_set1_epi32(category),wins);
                        best_delta=_mm256_blendv_epi8(best_delta,delta,wins);
                    }
                    auto odd=_mm256_and_si256(_mm256_cmpeq_epi32(_mm256_and_si256(best_delta,_mm256_set1_epi32(3)),
                        _mm256_set1_epi32(3)),_mm256_set1_epi32(1));
                    auto quantized=_mm256_add_epi32(_mm256_srli_epi32(best_delta,1),odd);
                    auto bad=_mm256_or_si256(_mm256_cmpgt_epi32(_mm256_setzero_si256(),fast),
                        _mm256_or_si256(_mm256_cmpgt_epi32(fast,_mm256_set1_epi32(4095)),
                                         _mm256_cmpgt_epi32(quantized,_mm256_set1_epi32(255))));
                    require(!_mm256_movemask_epi8(bad),"shared prediction field overflow");
                    auto word=_mm256_or_si256(fast,_mm256_or_si256(_mm256_slli_epi32(best_category,12),_mm256_slli_epi32(quantized,16)));
                    _mm256_storeu_si256(reinterpret_cast<__m256i *>(destination+target),word);
                    alignas(32) int categories[8];
                    _mm256_store_si256(reinterpret_cast<__m256i*>(categories),best_category);
                    for(int lane=0;lane<8;++lane){
                        const int t=target+lane;
                        unsigned fast_winner=first_winner[0][t];
                        require(minimum[0][t]<100000000 && fast_winner<hop_count,"missing finite selected fast winner");
                        union_mask|=uint32_t(1)<<fast_winner;
                        unsigned category=unsigned(categories[lane]);
                        require(category<6,"selected category out of range");
                        selected_category[t]=uint8_t(category);
                        if(category){
                            unsigned winner=first_winner[category][t];
                            require(minimum[category][t]<100000000 && winner<hop_count,"missing finite selected slow winner");
                            union_mask|=uint32_t(1)<<winner;
                        }
                    }

                }
                require(union_mask!=0,"empty selected winner union");
                winner_masks[(size_t(source-CANONICAL_SOURCES)*COORDINATES+coordinate)*REMAINDERS+remainder]=union_mask;
                alignas(32) int proof_minimum[6][TARGETS];
                for(auto& category:proof_minimum)std::fill(std::begin(category),std::end(category),100000000);
                unsigned selected=union_mask;
                while(selected) {
                    unsigned hop_index=unsigned(__builtin_ctz(selected));selected&=selected-1;
                    auto hop=hops[source-CANONICAL_SOURCES][hop_index];
                    const auto &entry=prepared[hop.source];
                    auto cost=_mm256_set1_epi32(hop.cost);
                    for (int target=0;target<TARGETS;target+=8) {
                        auto fast=_mm256_load_si256(reinterpret_cast<const __m256i *>(entry.value[0]+target));
                        auto old=_mm256_load_si256(reinterpret_cast<const __m256i *>(proof_minimum[0]+target));
                        _mm256_store_si256(reinterpret_cast<__m256i *>(proof_minimum[0]+target),_mm256_min_epi32(old,_mm256_add_epi32(fast,cost)));
                        unsigned active=entry.active[target/8];
                        while (active) {
                            int code=__builtin_ctz(active);active&=active-1;
                            auto value=_mm256_load_si256(reinterpret_cast<const __m256i *>(entry.value[code]+target));
                            auto previous=_mm256_load_si256(reinterpret_cast<const __m256i *>(proof_minimum[code]+target));
                            _mm256_store_si256(reinterpret_cast<__m256i *>(proof_minimum[code]+target),
                                _mm256_min_epi32(previous,_mm256_add_epi32(value,cost)));
                        }
                    }
                }
                for(int category=0;category<6;++category)for(int target=0;target<TARGETS;++target){
                    require(proof_minimum[category][target]>=minimum[category][target],"selected subset lowered a minimum");
                    ++monotone_minima;
                    if(category==0 || (selected_category[target] && category==selected_category[target])){
                        require(proof_minimum[category][target]==minimum[category][target],"selected subset changed required minimum");
                        ++selected_minima;
                    }
                }
            }
        }
}
inline void predict_logic_sources_selected(int sign,sprint_storage::CoreWords& output,
                                           const std::vector<uint32_t>&winner_masks) {
    // The frozen replay validates shape and iterates selected original hop bits
    // in ascending order; selection semantics differ only in offline mask proof.
    predict_logic_sources_winners(sign,output,winner_masks);
}
}
