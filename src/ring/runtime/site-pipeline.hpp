// 八题全流水融合：保持base、median、details和ML16全部整数规则。
// 输入批次/地址及预取仍按256题生成；只缩短中间状态的生命周期。
#pragma once
#include <immintrin.h>
#ifdef RING_CORE_SPARSE_H
#include <array>
#include <cstring>
#include <stdexcept>
#if !defined(RING_CORE_GEOMETRY_ONLY)
#error "Sparse horizontal evaluation requires the core+geometry model"
#endif
#endif
#ifdef RING_PREFETCH_LEAD32
#include "prefetch_lead32.hpp"
#endif
#if defined(RING_FOREST_LUT) || defined(RING_FOREST_LUT_DIRECT)
#include "forest_lut_fast.hpp"
#endif
namespace fused_pipeline {
struct Evaluation { __m256i value,slope,margin,lift,branch; };
// 直接复用冻结求值器的指令语义，五项向量作为同一八题结果返回。
template<bool IncludeHorizontal = true, bool SimpleFar = false, class Batch>
__attribute__((always_inline)) inline Evaluation evaluate8(const Batch& d,size_t i,const char* arena,const int* direct) {
    auto splat = [](int x) { return _mm256_set1_epi32(x); };
    auto add = [](__m256i a, __m256i b) { return _mm256_add_epi32(a, b); };
    auto sub = [](__m256i a, __m256i b) { return _mm256_sub_epi32(a, b); };
    auto mul = [](__m256i a, __m256i b) { return _mm256_mullo_epi32(a, b); };
    auto load = [](const uint32_t *p) { return _mm256_load_si256((const __m256i *)p); };
    auto bit = [&](__m256i flags, int b) {
        return _mm256_cmpeq_epi32(_mm256_and_si256(flags, splat(b)), splat(b));
    };
        auto m0 = load(d.m0 + i), m1 = load(d.m1 + i), vo = load(d.v + i);
        auto flags = _mm256_srli_epi32(m1, 24), ky = _mm256_and_si256(m1, splat(255)),
             kx = _mm256_and_si256(_mm256_srli_epi32(m1, 8), splat(255));
        auto extra = _mm256_and_si256(_mm256_srli_epi32(m1, 16), splat(255));
        auto ys = bit(flags, 16), zero = SimpleFar?splat(0):bit(flags, 2);
#ifdef RING_CORE_V_ONLY
        const auto corner = splat(0);
#else
        const auto corner = SimpleFar?splat(0):bit(flags, 1);
#endif
        auto active = _mm256_andnot_si256(zero, splat(-1));
#ifdef RING_SCALAR_MAIN
        auto e = load(d.fetched_v + i);
#else
        auto e = _mm256_mask_i32gather_epi32(splat(0), (const int *)arena, vo, active, 1);
#endif
        auto hmask = splat(0), h = splat(0);
        if constexpr (IncludeHorizontal) {
            const auto ho = load(d.h + i);
            hmask = _mm256_and_si256(active, _mm256_cmpgt_epi32(ho, splat(0)));
#ifdef RING_SCALAR_MAIN
            h = load(d.fetched_h + i);
#else
            h = _mm256_mask_i32gather_epi32(splat(0), (const int *)arena, ho, hmask, 1);
#endif
        }
        auto far_mask = _mm256_andnot_si256(corner, active);
        auto pair = _mm256_srli_epi32(e, 28);
        auto index = add(pair, _mm256_and_si256(ys, splat(16)));
#ifdef RING_PAIR_COST_REGISTER
        auto costs = family_direct::pair_costs8(index,far_mask);
#else
        auto costs = _mm256_mask_i32gather_epi32(splat(0),
            (const int *)family_direct::pair_costs.data(), index, far_mask, 4);
#endif
        auto d1 = _mm256_and_si256(_mm256_srli_epi32(e, 10), splat(511));
        auto d2 = _mm256_and_si256(_mm256_srli_epi32(e, 19), splat(511));
        auto c1=_mm256_and_si256(costs,splat(255)),c2=_mm256_srli_epi32(costs,8);
        auto fs=_mm256_blendv_epi8(splat(127),splat(125),ys);
        // Quotients are <=45 and coefficients <=135. Each independent
        // low 16-bit product therefore equals its unsigned 32-bit product.
        auto fast=_mm256_mullo_epi16(ky,fs);
        auto slow1=sub(_mm256_mullo_epi16(ky,c1),d1),slow2=sub(_mm256_mullo_epi16(ky,c2),d2);
        auto low=_mm256_min_epi32(slow1,slow2),hi=_mm256_max_epi32(slow1,slow2);
        auto best=_mm256_min_epi32(fast,low);
        auto residual_margin=sub(_mm256_min_epi32(hi,_mm256_max_epi32(fast,low)),best);
        auto slow_code=_mm256_blendv_epi8(c1,c2,_mm256_cmpgt_epi32(slow1,slow2));
        auto residual_slope=_mm256_blendv_epi8(fs,slow_code,_mm256_cmpgt_epi32(fast,low));
        auto kxbase=_mm256_mullo_epi16(kx,splat(125));
        auto vrel=add(best,add(_mm256_and_si256(e,splat(1023)),splat(39)));
        auto ans=add(vrel,kxbase);
        auto residual_lift=splat(0);
        if constexpr(IncludeHorizontal) {
            auto hb=_mm256_and_si256(h,splat(4095));
            auto hc=_mm256_and_si256(_mm256_srli_epi32(h,12),splat(15));
            auto hd=_mm256_and_si256(_mm256_srli_epi32(h,16),splat(255));
            auto hr=add(hb,_mm256_min_epi32(splat(0),sub(_mm256_mullo_epi16(kx,hc),add(hd,hd))));
            residual_lift=_mm256_and_si256(hmask,_mm256_max_epi32(splat(0),sub(hr,vrel)));
            ans=add(ans,residual_lift);
        }
        auto residual_branch=_mm256_and_si256(_mm256_cmpgt_epi32(residual_lift,splat(0)),splat(1));
#ifndef RING_CORE_V_ONLY
        residual_branch=_mm256_blendv_epi8(residual_branch,splat(2),corner);
        ans = _mm256_blendv_epi8(ans, _mm256_and_si256(_mm256_srlv_epi32(e, load(d.s + i)), splat(4095)), corner);
#endif
        auto dm = SimpleFar?splat(0):_mm256_and_si256(active, bit(flags, 4));
        if (!_mm256_testz_si256(dm, dm)) {
            auto di = add(mul(extra, splat(288)), _mm256_srli_epi32(m0, 16));
            auto dv = _mm256_mask_i32gather_epi32(splat(0), direct, di, dm, 4);
            residual_branch=_mm256_blendv_epi8(residual_branch,splat(3),_mm256_and_si256(dm,_mm256_cmpgt_epi32(ans,dv)));
            ans = _mm256_blendv_epi8(ans, _mm256_min_epi32(ans, dv), dm);
        }
        ans = _mm256_max_epi32(splat(0), add(ans, _mm256_and_si256(m0, splat(65535))));
        ans = _mm256_andnot_si256(zero, ans);
        auto residual_na=_mm256_or_si256(corner,zero);
        residual_slope=_mm256_blendv_epi8(residual_slope,splat(-1),residual_na);
        residual_margin=_mm256_andnot_si256(residual_na,residual_margin);
        residual_lift=_mm256_andnot_si256(residual_na,residual_lift);
        residual_branch=_mm256_blendv_epi8(residual_branch,splat(4),zero);
        return {ans,residual_slope,residual_margin,residual_lift,residual_branch};
}

// Selecting only value lets the optimizer remove residual slope/margin/lift
// calculations while retaining the independently established core evaluator.
template<bool IncludeHorizontal = true, class Offsets>
inline size_t core_batch(const Offsets& offsets,size_t count,const char* arena,
                         const int* direct,int* values,uint64_t& sum) {
    auto total=_mm256_setzero_si256();
    size_t first=0;
    for(;first+8<=count;first+=8) {
        auto value=evaluate8<IncludeHorizontal>(offsets,first,arena,direct).value;
        _mm256_storeu_si256((__m256i*)(values+first),value);
        total=_mm256_add_epi32(total,value);
    }
    alignas(32) uint32_t totals[8];
    _mm256_store_si256((__m256i*)totals,total);
    for(uint32_t value:totals)sum+=value;
    return first;
}

#ifdef RING_CORE_SPARSE_H
// H offsets are present only outside the core/ring, so none can select DIRECT
// (dx=dy=0). Only vector rows are queued: the scalar tail evaluates its own H.
template<size_t Capacity>
class SparseHorizontalRows {
    static_assert(Capacity <= 512 && Capacity % 8 == 0, "Invalid query batch capacity");
    std::array<uint16_t, Capacity> rows_;
    size_t size_ = 0;

public:
    template<class Offsets>
    void prepare(const Offsets& offsets, size_t vector_rows, const char* arena) {
        if (vector_rows > Capacity || vector_rows % 8 != 0)
            throw std::logic_error("Invalid vector row count for sparse H");
        size_ = 0;
        const auto zero = _mm256_setzero_si256();
        const auto zero_flag = _mm256_set1_epi32(2 << 24);
        for (size_t first = 0; first < vector_rows; first += 8) {
            const auto ho = _mm256_load_si256(reinterpret_cast<const __m256i*>(offsets.h + first));
            const auto meta = _mm256_load_si256(reinterpret_cast<const __m256i*>(offsets.m1 + first));
            const auto active = _mm256_cmpeq_epi32(_mm256_and_si256(meta, zero_flag), zero);
            const auto eligible = _mm256_and_si256(active, _mm256_cmpgt_epi32(ho, zero));
            unsigned lanes = unsigned(_mm256_movemask_ps(_mm256_castsi256_ps(eligible)));
            while (lanes) {
                const auto row = uint16_t(first + __builtin_ctz(lanes));
                rows_[size_++] = row;
                __builtin_prefetch(arena + offsets.h[row], 0, 3);
                lanes &= lanes - 1;
            }
        }
    }

    template<class Offsets>
    void apply(const Offsets& offsets, const char* arena, int* values, uint64_t& sum) const {
        for (size_t j = 0; j < size_; ++j) {
            const size_t row = rows_[j];
            const auto* entry = reinterpret_cast<const uint8_t*>(arena + offsets.h[row]);
            uint16_t code;
            std::memcpy(&code, entry, sizeof(code));
            const int base = code & 4095, slope = code >> 12, delta = entry[2];
            const int kx = (offsets.m1[row] >> 8) & 255;
            const int horizontal = std::min(base + 125 * kx, base - 2 * delta + (125 + slope) * kx);
            const int geometry = offsets.m0[row] & 65535;
            // max(0,max(V,H)+geo) == max(max(0,V+geo),H+geo).
            const int previous = values[row];
            values[row] = std::max(previous, horizontal + geometry);
            sum += uint32_t(values[row] - previous);
        }
    }
};
#endif

// 融合八题base/median/detail/特征/原森林，返回完成向量化的题数并累计最终checksum。
template<class Model,bool Precomputed,bool SimpleFar,class Normalized,class Offsets>
inline size_t batch_range(const dual150::Context& context,const Normalized& normalized,const Offsets& offsets,
                    size_t count,const char* arena,const int* direct,const int* any,
                    const uint32_t* source,const uint32_t* target,const uint8_t* corrections,
                    const uint32_t* source_words,int* values,uint64_t& sum,size_t begin=0) {
    constexpr size_t LANES=8;
    const auto zero=_mm256_setzero_si256(),ones=_mm256_set1_epi32(-1),u8=_mm256_set1_epi32(255);
    auto total=zero;
#ifndef RING_FOREST_LUT_DIRECT
    alignas(32) int slope[LANES],margin[LANES],lift[LANES],branch[LANES],median[LANES];
    alignas(32) int features[Model::FEATURE_COUNT*LANES];
#endif
    size_t first=begin;
    for(;first+LANES<=count;first+=LANES) {
#ifdef RING_PREFETCH_LEAD32
        ring_prefetch_lead32::ahead(first,count,[&](size_t i) {
            ring_prefetch_lead32::row(offsets,i,arena,corrections,source,target);
        });
#endif
        Evaluation result;
        if constexpr(SimpleFar) result=evaluate8<false,true>(offsets,first,arena,direct);
        else result=evaluate8(offsets,first,arena,direct);
#ifdef RING_MEDIAN_PREP
        auto correction=_mm256_loadu_si256((const __m256i*)(any+first));
#else
        auto correction=zero;
        if constexpr(Precomputed) correction=_mm256_loadu_si256((const __m256i*)(any+first));
        else {
        auto active=_mm256_xor_si256(_mm256_cmpeq_epi32(
            _mm256_loadu_si256((const __m256i*)(any+first)),zero),ones);
        if(!_mm256_testz_si256(active,active)) {
            auto a=_mm256_mask_i32gather_epi32(zero,(const int*)corrections,
                _mm256_loadu_si256((const __m256i*)(source+first)),active,1);
            auto b=_mm256_mask_i32gather_epi32(zero,(const int*)corrections,
                _mm256_loadu_si256((const __m256i*)(target+first)),active,1);
            correction=_mm256_max_epi32(_mm256_and_si256(a,u8),_mm256_and_si256(b,u8));
        }
        }
#endif
        if constexpr(!Precomputed) {} // both paths have initialized correction
        auto old=_mm256_add_epi32(result.value,correction);
        exact_forest::NormalizedSlice slice(normalized,first);
#ifdef RING_FOREST_LUT_DIRECT
#ifdef RING_SPRINT_TERRAIN
        auto adjustment=sprint_terrain::from_base<SimpleFar>(_mm256_load_si256((const __m256i*)(normalized.forest_position+first)),result.slope,correction,result.lift,result.margin);
#else
        auto adjustment=compact_forest4_lut_fast::direct_rounded8<Model>(
            normalized,first,old,correction,result.slope,result.margin,result.lift);
#endif
#else
        _mm256_storeu_si256((__m256i*)(values+first),old);
        _mm256_store_si256((__m256i*)slope,result.slope);
        _mm256_store_si256((__m256i*)margin,result.margin);
        _mm256_store_si256((__m256i*)lift,result.lift);
        _mm256_store_si256((__m256i*)branch,result.branch);
        _mm256_store_si256((__m256i*)median,correction);
        dual150::prepare_features_site<Model>(context,slice,LANES,values+first,median,
            slope,margin,lift,branch,features,LANES,source_words+first);
#ifdef RING_FOREST_LUT
        auto adjustment=compact_forest4_lut_fast::rounded8<Model>(features,LANES,0);
#else
        auto fixed=dual150::fast_symmetric_q8<Model>(features,LANES,0,
            std::make_index_sequence<Model::TREE_COUNT>{});
        auto rounded=_mm256_srli_epi32(_mm256_add_epi32(_mm256_abs_epi32(fixed),
            _mm256_set1_epi32(dual150::LEAF_HALF)),dual150::LEAF_SHIFT);
        auto adjustment=_mm256_sign_epi32(rounded,fixed);
#endif
#endif
        auto next=_mm256_max_epi32(zero,_mm256_add_epi32(old,adjustment));
        if constexpr(!Precomputed) {
        auto valid=_mm256_xor_si256(_mm256_cmpeq_epi32(
            _mm256_loadu_si256((const __m256i*)slice.valid),zero),ones);
        auto identity=_mm256_xor_si256(_mm256_cmpeq_epi32(
            _mm256_loadu_si256((const __m256i*)slice.zero),zero),ones);
        next=_mm256_blendv_epi8(old,next,_mm256_andnot_si256(identity,valid));
        }
        _mm256_storeu_si256((__m256i*)(values+first),next);
        // 固定256题批次、合法120×550坐标及原ML16界内，每lane累计远低于int32上界。
        total=_mm256_add_epi32(total,next);
    }
    alignas(32) uint32_t totals[LANES];_mm256_store_si256((__m256i*)totals,total);
    for(uint32_t value:totals)sum+=value;
    return first;
}
template<class Model,bool Precomputed=false,class Normalized,class Offsets>
inline size_t batch(const dual150::Context& context,const Normalized& normalized,const Offsets& offsets,
                    size_t count,const char* arena,const int* direct,const int* any,
                    const uint32_t* source,const uint32_t* target,const uint8_t* corrections,
                    const uint32_t* source_words,int* values,uint64_t& sum,size_t far_rows=0) {
    if constexpr(Precomputed) {
        batch_range<Model,true,true>(context,normalized,offsets,far_rows,arena,direct,any,source,target,corrections,source_words,values,sum);
        return batch_range<Model,true,false>(context,normalized,offsets,count,arena,direct,any,source,target,corrections,source_words,values,sum,far_rows);
    } else {
        return batch_range<Model,false,false>(context,normalized,offsets,count,arena,direct,any,source,target,corrections,source_words,values,sum);
    }
}
}
