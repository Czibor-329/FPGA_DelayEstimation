#include "../../../components/far/expand.hpp"
#define FAMILY_GLOBAL_BASE
#include "../../../components/endpoint/family_direct_runtime.hpp"
#include "../../../components/far/points_packed.hpp"
#pragma once
#include "../far_expand/transpose32.hpp"
#ifdef RING_CORE_V_KX
#include "../../v_transverse_fold.hpp"
#ifdef RING_V_DESCRIPTOR_AUDIT
#error "The full 139-column V descriptor audit requires the original V representation"
#endif
#endif
#include "../../../architecture/core_data.hpp"
#include "../../../tables/core_packed.hpp"
#include "../../../tables/final_arcs.hpp"
#include "../../../tables/expanded_slopes_pool.hpp"
#include "../../../tables/select_lines.hpp"
#include "../../../tables/huge_allocator_pool.hpp"
#include <immintrin.h>
#include "../sprint_prop.hpp"
#include "../sprint_v16.hpp"
#include <array>
#include <vector>
#include <algorithm>
#include <cstring>
#include <stdexcept>
#ifdef RING_STAGE_PROFILE
#include "../../../runtime/stage_profile.hpp"
#endif
#ifdef RING_TERMINAL_PAIR_CSE16
#include "../../../tables/terminal_pair_cse16.hpp"
#endif
namespace corecost_plane {
#pragma pack(push, 1)
struct Entry {
    uint16_t basecode;
    uint8_t delta;
};
#pragma pack(pop)
class Tables : public family_direct::Tables {
    static constexpr int B = 64, NP = 160, NO = 288, INF = 16000;
    static constexpr int costs[2][6] = {{127, 128, 129, 132, 134, 135},
                                        {125, 130, 132, 133, 134, 135}};

  public:
    void expand_sign(const corepack::Tables &core, int signToExpand, const std::string &slopefile) {
#ifdef RING_CORE_V_KX
        constexpr size_t POINTS = v_transverse_fold::total_points;
        if (core.value[signToExpand].size() != 208 * v_transverse_fold::asset_columns * 12 * NP)
            throw std::runtime_error("unexpected full V source asset size");
#else
        constexpr size_t POINTS = size_t(208) * 139 * 12, SP = size_t(208) * 2 * 10 * 12;
#endif
        static_assert(POINTS % B == 0 && B % 8 == 0, "packed selection requires complete blocks");
        std::vector<int16_t> input(6 * NP * B), output(6 * NO * B);
        std::vector<uint32_t> selected_words(NO * B);
        std::array<uint8_t, NP> active;
        std::array<std::array<int, 1024>, 6> gain{};
        for (int s = signToExpand; s <= signToExpand; s++) {
#ifdef RING_V_DESCRIPTOR_AUDIT
            v_descriptor_audit::begin_sign(s);
#endif
#ifdef RING_STAGE_PROFILE
            ring_stage_profile::Probe allocation_profile(0,0);
#endif
            desc[s].resize(POINTS * NO * 4);
#ifdef RING_STAGE_PROFILE
            allocation_profile.mark(ring_stage_profile::VResize,POINTS*NO*4);
#endif
            const auto encoded_cost = s ? _mm256_setr_epi32(0, 5, 7, 8, 9, 10, 10, 10)
                                        : _mm256_setr_epi32(2, 3, 4, 7, 9, 10, 10, 10);
            for (int c = 1; c < 6; c++)
                for (int d = 1; d < 1024; d++) {
                    int g = 0;
                    for (int k = 4; k <= 45; k++)
                        g += (46 - k) * std::max(0, d - k * (costs[s][c] - costs[s][0]));
                    gain[c][d] = g;
                }
            for (size_t begin = 0; begin < POINTS; begin += B) {
#ifdef RING_STAGE_PROFILE
                ring_stage_profile::Probe profile(uint64_t(begin/B)+uint64_t(s)*100000+0x56000000,63);
#endif
                int nb = int(std::min(size_t(B), POINTS - begin));
                std::fill(input.begin(), input.end(), INF);
                active.fill(1);
#ifdef RING_CORE_V_KX
                const uint32_t* input_rows[B];
                for (int b = 0; b < B; ++b)
                    input_rows[b] = core.value[s].data() + v_transverse_fold::asset_point(begin + b) * NP;
#endif
                for (int p=0;p<NP;p+=8)
                    for (int b=0;b<nb;b+=8) {
                        __m256i rows[8],columns[8];
                        for(int lane=0;lane<8;++lane)
#ifdef RING_CORE_V_KX
                            rows[lane]=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(input_rows[b+lane]+p));
#else
                            rows[lane]=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(core.value[s].data()+(begin+b+lane)*NP+p));
#endif
                        far_expand_tiles::transpose8x8(rows,columns);
                        for(int lane=0;lane<8;++lane) {
                            const int port=p+lane;
                            auto word=columns[lane];
                            auto fast=_mm256_sub_epi32(_mm256_and_si256(word,_mm256_set1_epi32(4095)),_mm256_set1_epi32(64));
                            auto category=_mm256_and_si256(_mm256_srli_epi32(word,12),_mm256_set1_epi32(7));
                            auto delta=_mm256_and_si256(_mm256_srli_epi32(word,16),_mm256_set1_epi32(255));
                            auto packed_fast=_mm_packs_epi32(_mm256_castsi256_si128(fast),_mm256_extracti128_si256(fast,1));
                            _mm_storeu_si128(reinterpret_cast<__m128i*>(input.data()+port*B+b),packed_fast);
                            auto slow=_mm256_sub_epi32(fast,_mm256_slli_epi32(delta,1));
                            #pragma GCC unroll 5
                            for(int category_id=1;category_id<6;++category_id) {
                                auto matching=_mm256_cmpeq_epi32(category,_mm256_set1_epi32(category_id));
                                if(!_mm256_movemask_epi8(matching))continue;
                                active[port]|=uint8_t(1u<<category_id);
                                auto selected=_mm256_blendv_epi8(_mm256_set1_epi32(INF),slow,matching);
                                auto packed=_mm_packs_epi32(_mm256_castsi256_si128(selected),_mm256_extracti128_si256(selected,1));
                                _mm_storeu_si128(reinterpret_cast<__m128i*>(input.data()+(category_id*NP+port)*B+b),packed);
                            }
                        }
                    }
#ifdef RING_STAGE_PROFILE
                profile.mark(ring_stage_profile::VDecode,nb*NO);
#endif
                startup_propagate::prop(input.data(),active.data(),6,output.data());
#ifdef RING_STAGE_PROFILE
                profile.mark(ring_stage_profile::VPropagate,nb*NO);
#endif
                // These geometry constants are shared by all 288 target outputs.
                alignas(32) int32_t normalization[B], d2_geometry[B];
                for (int b = 0; b < B; ++b) {
#ifdef RING_CORE_V_KX
                    const int x = v_transverse_fold::x_at(begin + b);
#else
                    int x = int(((begin + b) / 12) % 139) - 69;
#endif
                    normalization[b] = 125 * (std::abs(x) / 10) + 39;
                    d2_geometry[b] = d2_calibration::geometry(s,x,int((begin+b)%12));
                }
                auto *words = reinterpret_cast<uint32_t *>(desc[s].data());
                for (int t=0;t<NO;++t)
                    for(int b=0;b<nb;b+=16) {
                        if(s)startup_select::sixteen<1>(output.data()+t*B+b,NO*B,normalization+b,selected_words.data()+t*B+b,d2_geometry+b);
                        else startup_select::sixteen<0>(output.data()+t*B+b,NO*B,normalization+b,selected_words.data()+t*B+b,d2_geometry+b);
                    }
#ifdef RING_V_DESCRIPTOR_AUDIT
                v_descriptor_audit::observe_tile(s,begin,nb,selected_words.data(),B);
#endif
#ifdef RING_STAGE_PROFILE
                profile.mark(ring_stage_profile::VSelect,nb*NO);
#endif
                for(int t=0;t<NO;t+=8)
                    for(int b=0;b<nb;b+=8) {
                        __m256i rows[8],columns[8];
                        for(int lane=0;lane<8;++lane)
                            rows[lane]=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(selected_words.data()+(t+lane)*B+b));
                        far_expand_tiles::transpose8x8(rows,columns);
                        for(int lane=0;lane<8;++lane)
                            _mm256_storeu_si256(reinterpret_cast<__m256i*>(words+(begin+b+lane)*NO+t),columns[lane]);
                    }
#ifdef RING_STAGE_PROFILE
                profile.mark(ring_stage_profile::VStore,nb*NO);
#endif

            }
#ifdef RING_V_DESCRIPTOR_AUDIT
            v_descriptor_audit::end_sign(s);
#endif
        }
    }
};
}
