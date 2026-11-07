#pragma once
// Generic integer residual runtime. Exported Model::KIND is 0 for symmetric
// CatBoost forests and 1 for ordinary numeric decision trees. Feature values
// are integers; comparisons use feature > floor(training_border). Leaves and
// bias are Q4096, rounded half away from zero exactly once after accumulation.
#if defined(DUAL150_FEATURE_VERSION) && DUAL150_FEATURE_VERSION == 2
#include "features2.hpp"
#else
#include "features.hpp"
#endif
#include <immintrin.h>
#include <utility>
#include <cstddef>
#include <cstdint>
#include <algorithm>

namespace dual150 {
struct ForestSplit { int feature, border; };
struct SymmetricTree { int split_begin, leaf_begin, depth; };
constexpr int LEAF_SHIFT = 12;
constexpr int LEAF_HALF = 1 << (LEAF_SHIFT - 1);

inline int round_q4096(int q) {
    return q >= 0 ? (q + LEAF_HALF) >> LEAF_SHIFT : -((-q + LEAF_HALF) >> LEAF_SHIFT);
}

template<int Feature, class Normalized>
inline void fill_feature_column(const Context &ctx, const Normalized &n, size_t count,
                                const int *base, const int *median, const CoreDetails *detail,
                                int *out) {
    for (size_t i = 0; i < count; ++i) {
        if constexpr (Feature >= 60 && Feature <= 63)
            out[i] = int(ctx.value(Feature, n, i, base[i], median[i], detail[i]));
        else
            out[i] = int(ctx.value(Feature, n, i, base[i], median[i]));
    }
}

template<class Model, class Normalized, size_t... I>
inline void prepare_features_impl(const Context &ctx, const Normalized &n, size_t count,
                                  const int *base, const int *median, const CoreDetails *detail,
                                  int *soa, size_t stride, std::index_sequence<I...>) {
    (fill_feature_column<Model::FEATURE_IDS[I]>(ctx,n,count,base,median,detail,soa+I*stride), ...);
}

template<class Model, class Normalized>
inline void prepare_features(const Context &ctx, const Normalized &n, size_t count,
                             const int *base, const int *median, const CoreDetails *detail,
                             int *soa, size_t stride) {
    prepare_features_impl<Model>(ctx,n,count,base,median,detail,soa,stride,
                                 std::make_index_sequence<Model::FEATURE_COUNT>{});
}

template<class Model>
inline __m256i symmetric_q8(const int *soa, size_t stride, size_t first) {
    auto splat=[](int x){return _mm256_set1_epi32(x);};
    auto total=splat(Model::BIAS_Q);
    for (int t=0;t<Model::TREE_COUNT;++t) {
        const auto tree=Model::TREES[t];
        auto index=_mm256_setzero_si256();
        for (int d=0;d<tree.depth;++d) {
            const auto split=Model::SPLITS[tree.split_begin+d];
            auto x=_mm256_loadu_si256((const __m256i*)(soa+size_t(split.feature)*stride+first));
            auto take=_mm256_cmpgt_epi32(x,splat(split.border));
            index=_mm256_or_si256(index,_mm256_and_si256(take,splat(1<<d)));
        }
        total=_mm256_add_epi32(total,_mm256_i32gather_epi32(Model::LEAVES+tree.leaf_begin,index,4));
    }
    return total;
}

template<class Model>
inline __m256i ordinary_q8(const int *soa, size_t stride, size_t first) {
    auto splat=[](int x){return _mm256_set1_epi32(x);};
    const auto lanes=_mm256_setr_epi32(int(first),int(first+1),int(first+2),int(first+3),
                                      int(first+4),int(first+5),int(first+6),int(first+7));
    auto total=splat(Model::BIAS_Q);
    for (int t=0;t<Model::TREE_COUNT;++t) {
        auto node=splat(Model::ROOTS[t]);
        for (int depth=0;depth<=Model::MAX_DEPTH;++depth) {
            auto fid=_mm256_i32gather_epi32(Model::NODE_FEATURE,node,4);
            auto active=_mm256_cmpgt_epi32(fid,splat(-1));
            if (_mm256_testz_si256(active,active)) break;
            auto addr=_mm256_add_epi32(_mm256_mullo_epi32(fid,splat(int(stride))),lanes);
            auto x=_mm256_mask_i32gather_epi32(splat(0),soa,addr,active,4);
            auto threshold=_mm256_i32gather_epi32(Model::NODE_BORDER,node,4);
            auto left=_mm256_i32gather_epi32(Model::NODE_LEFT,node,4);
            auto right=_mm256_i32gather_epi32(Model::NODE_RIGHT,node,4);
            auto take_right=_mm256_cmpgt_epi32(x,threshold);
            if constexpr (Model::HAS_CATS) {
                auto start=_mm256_i32gather_epi32(Model::NODE_CAT_START,node,4);
                auto words=_mm256_i32gather_epi32(Model::NODE_CAT_WORDS,node,4);
                auto is_cat=_mm256_and_si256(active,_mm256_cmpgt_epi32(start,splat(-1)));
                if (!_mm256_testz_si256(is_cat,is_cat)) {
                    auto word=_mm256_srli_epi32(x,5);
                    auto available=_mm256_and_si256(is_cat,_mm256_and_si256(
                        _mm256_cmpgt_epi32(x,splat(-1)),_mm256_cmpgt_epi32(words,word)));
                    auto bits=_mm256_mask_i32gather_epi32(splat(0),(const int*)Model::CAT_BITS,
                        _mm256_add_epi32(start,word),available,4);
                    auto bit=_mm256_sllv_epi32(splat(1),_mm256_and_si256(x,splat(31)));
                    auto absent=_mm256_cmpeq_epi32(_mm256_and_si256(bits,bit),splat(0));
                    auto default_left=_mm256_i32gather_epi32(Model::NODE_CAT_DEFAULT_LEFT,node,4);
                    auto negative=_mm256_cmpgt_epi32(splat(0),x);
                    absent=_mm256_blendv_epi8(absent,_mm256_cmpeq_epi32(default_left,splat(0)),negative);
                    take_right=_mm256_blendv_epi8(take_right,absent,is_cat);
                }
            }
            auto child=_mm256_blendv_epi8(left,right,take_right);
            node=_mm256_blendv_epi8(node,child,active);
        }
        total=_mm256_add_epi32(total,_mm256_i32gather_epi32(Model::NODE_VALUE,node,4));
    }
    return total;
}

template<class Model>
inline int scalar_q(const int *soa, size_t stride, size_t row) {
    int total=Model::BIAS_Q;
    if constexpr (Model::KIND==0) {
        for (int t=0;t<Model::TREE_COUNT;++t) {
            auto tree=Model::TREES[t];int index=0;
            for (int d=0;d<tree.depth;++d) {
                auto split=Model::SPLITS[tree.split_begin+d];
                index|=int(soa[size_t(split.feature)*stride+row]>split.border)<<d;
            }
            total+=Model::LEAVES[tree.leaf_begin+index];
        }
    } else {
        for (int t=0;t<Model::TREE_COUNT;++t) {
            int node=Model::ROOTS[t];
            while (Model::NODE_FEATURE[node]>=0) {
                int f=Model::NODE_FEATURE[node];
                int x=soa[size_t(f)*stride+row];
                bool right=x>Model::NODE_BORDER[node];
                if constexpr (Model::HAS_CATS) {
                    int start=Model::NODE_CAT_START[node];
                    if (start>=0) {
                        if (x<0)right=!Model::NODE_CAT_DEFAULT_LEFT[node];
                        else right=unsigned(x/32)>=unsigned(Model::NODE_CAT_WORDS[node])
                            ||!(Model::CAT_BITS[start+x/32]&(uint32_t(1)<<(x&31)));
                    }
                }
                node=right?Model::NODE_RIGHT[node]:Model::NODE_LEFT[node];
            }
            total+=Model::NODE_VALUE[node];
        }
    }
    return total;
}

template<class Model, class Normalized>
inline void apply_forest(const int *soa, size_t stride, size_t count, const Normalized &n,
                         int *values, uint64_t &sum) {
    auto splat=[](int x){return _mm256_set1_epi32(x);};
    const auto zero=splat(0),ones=splat(-1);
    auto diff_total=zero;
    size_t i=0;
    for (;i+8<=count;i+=8) {
        __m256i fixed;
        if constexpr (Model::KIND==0) fixed=symmetric_q8<Model>(soa,stride,i);
        else fixed=ordinary_q8<Model>(soa,stride,i);
        auto rounded=_mm256_srli_epi32(_mm256_add_epi32(_mm256_abs_epi32(fixed),splat(LEAF_HALF)),LEAF_SHIFT);
        auto delta=_mm256_sign_epi32(rounded,fixed);
        auto old=_mm256_loadu_si256((const __m256i*)(values+i));
        auto next=_mm256_max_epi32(zero,_mm256_add_epi32(old,delta));
        auto valid=_mm256_xor_si256(_mm256_cmpeq_epi32(_mm256_loadu_si256((const __m256i*)(n.valid+i)),zero),ones);
        auto identity=_mm256_xor_si256(_mm256_cmpeq_epi32(_mm256_loadu_si256((const __m256i*)(n.zero+i)),zero),ones);
        next=_mm256_blendv_epi8(old,next,_mm256_andnot_si256(identity,valid));
        _mm256_storeu_si256((__m256i*)(values+i),next);
        diff_total=_mm256_add_epi32(diff_total,_mm256_sub_epi32(next,old));
    }
    alignas(32) int differences[8];
    _mm256_store_si256((__m256i*)differences,diff_total);
    for (int d:differences) sum+=uint64_t(d);
    for (;i<count;++i) {
        if (!n.valid[i]||n.zero[i]) continue;
        int next=std::max(0,values[i]+round_q4096(scalar_q<Model>(soa,stride,i)));
        sum+=uint64_t(next-values[i]);values[i]=next;
    }
}
}
