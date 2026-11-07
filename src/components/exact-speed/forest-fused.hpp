// 冻结ML16的逐八题特征/森林融合：保持全部特征、权重及Q4096取整。
// 此头只缩小SoA临时区的生命周期；normalized和模型资产均由调用方拥有。
#pragma once
#include "../forest/learned-a-fast.hpp"

namespace exact_forest {
struct NormalizedSlice {
    const int *sp,*tp,*valid,*dx,*dy,*geo,*zero,*source_site,*target_site,*correction_valid;
    // 提供一个八题窗口给既有特征提取器，所有字段均引用原批次，不复制状态。
    template<class Normalized>
    NormalizedSlice(const Normalized& batch,size_t first)
        :sp(batch.sp+first),tp(batch.tp+first),valid(batch.valid+first),dx(batch.dx+first),
         dy(batch.dy+first),geo(batch.geo+first),zero(batch.zero+first),
         source_site(batch.source_site+first),target_site(batch.target_site+first),
         correction_valid(batch.correction_valid+first) {}
};

// 每8题提取冻结25项特征后立即评估全部16树；参数含义与原prepare/apply相同。
// 只更新values及总checksum，vector总差在批末累计，标量尾部沿用原求值器。
template<class Model,class Normalized>
inline void apply(const dual150::Context& context,const Normalized& normalized,size_t count,
                  int* values,const int* median,const int* slope,const int* margin,
                  const int* lift,const int* branch,uint64_t& sum) {
    constexpr size_t LANES=8;
    alignas(32) int features[Model::FEATURE_COUNT*LANES];
    const auto zero=_mm256_setzero_si256(),ones=_mm256_set1_epi32(-1);
    auto total=zero;
    size_t first=0;
    for(;first+LANES<=count;first+=LANES) {
        NormalizedSlice slice(normalized,first);
        dual150::prepare_features_fast<Model>(context,slice,LANES,values+first,median+first,
            slope+first,margin+first,lift+first,branch+first,features,LANES);
        auto fixed=dual150::fast_symmetric_q8<Model>(features,LANES,0,
            std::make_index_sequence<Model::TREE_COUNT>{});
        auto rounded=_mm256_srli_epi32(_mm256_add_epi32(_mm256_abs_epi32(fixed),
            _mm256_set1_epi32(dual150::LEAF_HALF)),dual150::LEAF_SHIFT);
        auto old=_mm256_loadu_si256((const __m256i*)(values+first));
        auto next=_mm256_max_epi32(zero,_mm256_add_epi32(old,_mm256_sign_epi32(rounded,fixed)));
        auto valid=_mm256_xor_si256(_mm256_cmpeq_epi32(
            _mm256_loadu_si256((const __m256i*)slice.valid),zero),ones);
        auto identity=_mm256_xor_si256(_mm256_cmpeq_epi32(
            _mm256_loadu_si256((const __m256i*)slice.zero),zero),ones);
        next=_mm256_blendv_epi8(old,next,_mm256_andnot_si256(identity,valid));
        _mm256_storeu_si256((__m256i*)(values+first),next);
        total=_mm256_add_epi32(total,_mm256_sub_epi32(next,old));
    }
    alignas(32) int differences[LANES];
    _mm256_store_si256((__m256i*)differences,total);
    for(int difference:differences)sum+=uint64_t(difference);
    if(first<count) {
        NormalizedSlice slice(normalized,first);
        dual150::prepare_features_fast<Model>(context,slice,count-first,values+first,median+first,
            slope+first,margin+first,lift+first,branch+first,features,LANES);
        dual150::apply_forest_fast<Model>(features,LANES,count-first,slice,values+first,sum);
    }
}
}
