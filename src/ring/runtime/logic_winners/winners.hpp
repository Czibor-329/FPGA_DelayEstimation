#include "../../../tables/sprint_core_words.hpp"
#pragma once
#include "../../../components/source-derived/decoder.hpp"
namespace source_derived {
inline void generate_logic_source_winners(int sign,sprint_storage::CoreWords& output,std::vector<uint32_t>&winner_masks,uint64_t&certified_minima) {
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
                require(hop_count>0 && hop_count<=32,"winner hop count exceeds mask width");
                for(int category=0;category<6;++category)for(int target=0;target<TARGETS;++target)
                    if(minimum[category][target]<100000000){
                        unsigned winner=first_winner[category][target];
                        require(winner<hop_count,"finite minimum missing first winner");
                        union_mask|=uint32_t(1)<<winner;
                    }
                require(union_mask!=0,"empty logic winner union");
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
                    require(proof_minimum[category][target]==minimum[category][target],"winner union changes a minimum");
                    ++certified_minima;
                }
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
                }
            }
        }
}
inline void predict_logic_sources_winners(int sign,sprint_storage::CoreWords& output,const std::vector<uint32_t>&winner_masks) {
    require(sign>=0 && sign<2 && output.size()==FULL_RECORDS,"shared prediction shape/sign");
    require(winner_masks.size()==size_t(48)*COORDINATES*REMAINDERS,"winner mask shape");
    const auto &hops=logic_hops();
    std::array<SourceHop,CANONICAL_SOURCES> identity{};
    std::array<bool,CANONICAL_SOURCES> present{};
    std::vector<int> used;
    for (const auto &source:hops) for (auto hop:source) {
        if (!present[hop.source]) {
            present[hop.source]=true;identity[hop.source]=hop;used.push_back(hop.source);
        } else require(identity[hop.source].dx==hop.dx && identity[hop.source].dy==hop.dy,"canonical net displacement ambiguity");
    }
    struct alignas(32) Narrow { int16_t value[7][TARGETS]; uint8_t active[TARGETS/16]; };
    const auto pack=[](__m256i a,__m256i b){return _mm256_permute4x64_epi64(_mm256_packs_epi32(a,b),0xd8);};
    std::vector<Narrow> prepared(CANONICAL_SOURCES);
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
                for(int target=0;target<TARGETS;target+=16){
                    auto lo=_mm256_loadu_si256((const __m256i*)(input+target)),hi=_mm256_loadu_si256((const __m256i*)(input+target+8));
                    auto lit=[](int a){return _mm256_set1_epi16(short(a));};
                    auto fast=pack(_mm256_and_si256(lo,_mm256_set1_epi32(4095)),_mm256_and_si256(hi,_mm256_set1_epi32(4095)));
                    auto category=_mm256_and_si256(pack(_mm256_srli_epi32(_mm256_slli_epi32(lo,17),29),_mm256_srli_epi32(_mm256_slli_epi32(hi,17),29)),lit(7));
                    auto delta=pack(_mm256_srli_epi32(lo,16),_mm256_srli_epi32(hi,16));
                    
                    const auto slow=_mm256_sub_epi16(fast,_mm256_slli_epi16(delta,1));
                    _mm256_store_si256((__m256i*)(entry.value[0]+target),_mm256_add_epi16(fast,lit(extrapolation+shift*V_COSTS[sign][0])));
                    unsigned active=0;
                    #pragma GCC unroll 6
                    for(int c=1;c<6;++c){
                        auto matching=_mm256_cmpeq_epi16(category,lit(c));
                        if(_mm256_testz_si256(matching,matching))continue;
                        active|=1u<<c;
                        auto candidate=_mm256_add_epi16(slow,lit(extrapolation+shift*V_COSTS[sign][c]));
                        _mm256_store_si256((__m256i*)(entry.value[c]+target),_mm256_blendv_epi8(lit(16000),candidate,matching));
                    }
                    entry.active[target/16]=uint8_t(active);
                }
            }
            for (int source=CANONICAL_SOURCES;source<TOTAL_SOURCES;++source) {
                alignas(32) int16_t minimum[6][TARGETS];
                for (auto &category:minimum) std::fill(std::begin(category),std::end(category),16000);
                unsigned selected=winner_masks[(size_t(source-CANONICAL_SOURCES)*COORDINATES+coordinate)*REMAINDERS+remainder];
                while(selected) {
                    unsigned hop_index=unsigned(__builtin_ctz(selected));selected&=selected-1;
                    auto hop=hops[source-CANONICAL_SOURCES][hop_index];
                    const auto &entry=prepared[hop.source];
                    auto cost=_mm256_set1_epi16(hop.cost);
                    for (int target=0;target<TARGETS;target+=16) {
                        auto fast=_mm256_load_si256(reinterpret_cast<const __m256i *>(entry.value[0]+target));
                        auto old=_mm256_load_si256(reinterpret_cast<const __m256i *>(minimum[0]+target));
                        _mm256_store_si256(reinterpret_cast<__m256i *>(minimum[0]+target),_mm256_min_epi16(old,_mm256_add_epi16(fast,cost)));
                        unsigned active=entry.active[target/16];
                        while (active) {
                            int code=__builtin_ctz(active);active&=active-1;
                            auto value=_mm256_load_si256(reinterpret_cast<const __m256i *>(entry.value[code]+target));
                            auto previous=_mm256_load_si256(reinterpret_cast<const __m256i *>(minimum[code]+target));
                            _mm256_store_si256(reinterpret_cast<__m256i *>(minimum[code]+target),
                                _mm256_min_epi16(previous,_mm256_add_epi16(value,cost)));
                        }
                    }
                }
                // 选择规则与逐源直接算法完全一致，严格比较保留相同首个最大gain。
                uint32_t *destination=output.data()+runtime_index(source,coordinate,remainder);
                for (int target=0;target<TARGETS;target+=8) {
                    auto fast=_mm256_cvtepi16_epi32(_mm_load_si128(reinterpret_cast<const __m128i *>(minimum[0]+target)));
                    auto best_gain=_mm256_setzero_si256(),best_category=best_gain,best_delta=best_gain;
                    #pragma GCC unroll 5
                    for (int category=1;category<6;++category) {
                        auto slow=_mm256_cvtepi16_epi32(_mm_load_si128(reinterpret_cast<const __m128i *>(minimum[category]+target)));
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
                }
            }
        }
}
}
