#pragma once
#include "../../components/forest/forest-fast.hpp"
#ifndef RING_FOREST_LUT_TABLE_HEADER
#define RING_FOREST_LUT_TABLE_HEADER "../../components/forest/forest_lut_table.hpp"
#endif
#include RING_FOREST_LUT_TABLE_HEADER
#include <immintrin.h>
#include <cstddef>
#if defined(RING_FOREST_LUT_POSITION_CARRY) && !defined(RING_FOREST_LUT_DIRECT)
#error "RING_FOREST_LUT_POSITION_CARRY requires RING_FOREST_LUT_DIRECT"
#endif

namespace compact_forest4_lut_fast {
static_assert(dual150::LEAF_SHIFT == 12 && dual150::LEAF_HALF == 2048,
              "Regenerate the frozen forest LUT after any quantization change");

template<class Model, int Feature>
constexpr int feature_slot() {
    for (int i = 0; i < Model::FEATURE_COUNT; ++i)
        if (Model::FEATURE_IDS[i] == Feature) return i;
    return -1;
}

template<class Model, int Feature>
inline __m256i feature(const int* soa, size_t stride, size_t first) {
    constexpr int slot = feature_slot<Model, Feature>();
    static_assert(slot >= 0, "Missing feature for frozen forest LUT");
    return _mm256_loadu_si256(reinterpret_cast<const __m256i*>(soa + slot * stride + first));
}

// All inputs have the original integer feature semantics. In particular,
// ax=abs(dx), kx=ax/10, ky=ay/12 and min_x<=max_x; the latter two quotient
// features are represented by their equivalent ax/ay threshold partitions.
inline __m256i key8_values(__m256i q1, __m256i median, __m256i dx,
                          __m256i ax, __m256i ay, __m256i min_x, __m256i max_x,
                          __m256i eligible, __m256i slope, __m256i margin, __m256i lift) {
    auto add = [](__m256i a, __m256i b) { return _mm256_add_epi32(a, b); };
    auto gt = [](__m256i a, int border, int weight) {
        return _mm256_and_si256(_mm256_cmpgt_epi32(a, _mm256_set1_epi32(border)),
                                _mm256_set1_epi32(weight));
    };
    // x7,y6,position6,slope6,median2,eligible2,q1_2,lift2,margin3.
    // Use weighted predicates directly instead of materializing each radix.
    auto x = add(add(gt(ax, 37, 10368), gt(ax, 49, 10368)),
                 add(gt(ax, 69, 10368), gt(ax, 79, 20736)));
    x = add(x, _mm256_and_si256(_mm256_cmpgt_epi32(_mm256_set1_epi32(-69), dx),
                                _mm256_set1_epi32(10368))); // dx <= -70, including -70.
    auto y = add(add(gt(ay, 47, 1728), gt(ay, 81, 1728)),
                 add(gt(ay, 83, 1728), gt(ay, 85, 1728)));
    y = add(y, gt(ay, 107, 1728));
    auto position = add(add(gt(max_x, 75, 288), gt(max_x, 84, 288)),
                        add(gt(min_x, 82, 576), gt(min_x, 88, 288)));
    auto slope_bin = add(add(gt(slope, 127, 48), gt(slope, 128, 48)),
                         add(gt(slope, 132, 48), gt(slope, 133, 48)));
    slope_bin = add(slope_bin, gt(slope, 134, 48));
    auto bits = add(add(gt(median, 0, 24), gt(eligible, 0, 12)),
                    add(gt(q1, 2141, 6), gt(lift, 0, 3)));
    auto margin_bin = add(gt(margin, 22, 1), gt(margin, 42, 1));
    return add(add(x, y), add(add(position, slope_bin), add(bits, margin_bin)));
}

template<class Model>
inline __m256i key8(const int* soa, size_t stride, size_t first) {
    static_assert(compact_forest4_lut::model_fingerprint<Model>() ==
                      compact_forest4_lut::MODEL_FINGERPRINT,
                  "Regenerate the frozen forest LUT after any model change");
    return key8_values(feature<Model, 0>(soa, stride, first), feature<Model, 1>(soa, stride, first),
        feature<Model, 10>(soa, stride, first), feature<Model, 12>(soa, stride, first),
        feature<Model, 13>(soa, stride, first), feature<Model, 33>(soa, stride, first),
        feature<Model, 34>(soa, stride, first), feature<Model, 59>(soa, stride, first),
        feature<Model, 60>(soa, stride, first), feature<Model, 61>(soa, stride, first),
        feature<Model, 62>(soa, stride, first));
}

#ifdef RING_FOREST_LUT_POSITION_CARRY
// Keep the original key8_values implementation unchanged as an independent
// key oracle. Only this optional DIRECT path accepts the carried position term.
inline __m256i key8_values_position(__m256i q1, __m256i median, __m256i dx,
                                    __m256i ax, __m256i ay, __m256i position,
                                    __m256i eligible, __m256i slope, __m256i margin, __m256i lift) {
    auto add = [](__m256i a, __m256i b) { return _mm256_add_epi32(a, b); };
    auto gt = [](__m256i a, int border, int weight) {
        return _mm256_and_si256(_mm256_cmpgt_epi32(a, _mm256_set1_epi32(border)),
                                _mm256_set1_epi32(weight));
    };
#ifdef RING_LUT_AXES
    static const auto xweights=[] {
        std::array<int,239> result{};
        for(int i=-119;i<=119;++i){int a=std::abs(i);result[i+119]=10368*((a>37)+(a>=50)+(a>=70)+2*(a>=80)+(i<=-70));}
        return result;
    }();
    static const auto yweights=[] {
        std::array<int,550> result{};
        for(int a=0;a<550;++a)result[a]=1728*((a>47)+(a>81)+(a>83)+(a>85)+(a>107));
        return result;
    }();
    const auto x=_mm256_i32gather_epi32(xweights.data()+119,dx,4);
    const auto y=_mm256_i32gather_epi32(yweights.data(),ay,4);
    auto codes=_mm256_broadcastsi128_si256(_mm_setr_epi8(48,96,96,96,96,-112,-64,-16,0,0,0,0,0,0,0,0));
    auto slope_bin=_mm256_and_si256(_mm256_shuffle_epi8(codes,_mm256_and_si256(slope,_mm256_set1_epi32(15))),_mm256_set1_epi32(255));
#else
    auto x = add(add(gt(ax, 37, 10368), gt(ax, 49, 10368)),
                 add(gt(ax, 69, 10368), gt(ax, 79, 20736)));
    x = add(x, _mm256_and_si256(_mm256_cmpgt_epi32(_mm256_set1_epi32(-69), dx),
                               _mm256_set1_epi32(10368)));
    auto y = add(add(gt(ay, 47, 1728), gt(ay, 81, 1728)),
                 add(gt(ay, 83, 1728), gt(ay, 85, 1728)));
    y = add(y, gt(ay, 107, 1728));
    auto slope_bin = add(add(gt(slope, 127, 48), gt(slope, 128, 48)),
                         add(gt(slope, 132, 48), gt(slope, 133, 48)));
    slope_bin = add(slope_bin, gt(slope, 134, 48));
#endif
    auto bits = add(add(gt(median, 0, 24), gt(eligible, 0, 12)),
                    add(gt(q1, 2141, 6), gt(lift, 0, 3)));
    auto margin_bin = add(gt(margin, 22, 1), gt(margin, 42, 1));
    return add(add(x, y), add(add(position, slope_bin), add(bits, margin_bin)));
}
#endif

inline __m256i lookup8(__m256i index) {
    static_assert(sizeof(compact_forest4_lut::TABLE) == compact_forest4_lut::TABLE_SIZE + 3,
                  "Byte-offset 32-bit gather requires three readable guard bytes");
    auto words = _mm256_i32gather_epi32(reinterpret_cast<const int*>(compact_forest4_lut::TABLE), index, 1);
    // Sign-extend the low byte; adjacent values are deliberately ignored.
    return _mm256_srai_epi32(_mm256_slli_epi32(words, 24), 24);
}

template<class Model>
inline __m256i rounded8(const int* soa, size_t stride, size_t first) {
    return lookup8(key8<Model>(soa, stride, first));
}

// Same feature values as prepare_features_site, without a feature/median/
// detail array round-trip. Features 0 and 1 are intentionally NOT masked;
// feature 60 is -1 when inactive, and the remaining selected features are 0.
template<class Model, class Normalized>
inline __m256i direct_key8(const Normalized& n, size_t first, __m256i q1, __m256i median,
                          __m256i slope, __m256i margin, __m256i lift) {
    static_assert(compact_forest4_lut::model_fingerprint<Model>() ==
                      compact_forest4_lut::MODEL_FINGERPRINT,
                  "Regenerate the frozen forest LUT after any model change");
    static_assert(arch::W == 120, "Direct LUT x coordinate requires the original width");
    const auto zero = _mm256_setzero_si256(), ones = _mm256_set1_epi32(-1);
    auto load = [&](const int* p) { return _mm256_loadu_si256(reinterpret_cast<const __m256i*>(p + first)); };
    auto active = _mm256_and_si256(
        _mm256_xor_si256(_mm256_cmpeq_epi32(load(n.valid), zero), ones),
        _mm256_cmpeq_epi32(load(n.zero), zero));
    auto mask = [&](auto value) { return _mm256_and_si256(value, active); };
#ifdef RING_FOREST_LUT_POSITION_CARRY
    // The raw carry may be nonzero for zero/invalid scalar rows; mask it here,
    // matching position(0,0)=0 after the old site-ID active mask.
    auto position = mask(load(n.forest_position));
#else
    auto source_site = mask(load(n.source_site)), target_site = mask(load(n.target_site));
    auto sx = _mm256_sub_epi32(source_site, _mm256_mullo_epi32(dual150::fast_div120(source_site), _mm256_set1_epi32(120)));
    auto tx = _mm256_sub_epi32(target_site, _mm256_mullo_epi32(dual150::fast_div120(target_site), _mm256_set1_epi32(120)));
#endif
    auto dx = mask(load(n.dx)), ay = mask(_mm256_abs_epi32(load(n.dy)));
    auto eligible = mask(_mm256_and_si256(
        _mm256_xor_si256(_mm256_cmpeq_epi32(load(n.correction_valid), zero), ones),
        _mm256_set1_epi32(1)));
#ifdef RING_FOREST_LUT_POSITION_CARRY
    return key8_values_position(q1, median, dx, _mm256_abs_epi32(dx), ay, position, eligible,
        _mm256_blendv_epi8(ones, slope, active), mask(margin), mask(lift));
#else
    return key8_values(q1, median, dx, _mm256_abs_epi32(dx), ay,
        _mm256_min_epi32(sx, tx), _mm256_max_epi32(sx, tx), eligible,
        _mm256_blendv_epi8(ones, slope, active), mask(margin), mask(lift));
#endif
}

template<class Model, class Normalized>
inline __m256i direct_rounded8(const Normalized& n, size_t first, __m256i q1, __m256i median,
                              __m256i slope, __m256i margin, __m256i lift) {
    return lookup8(direct_key8<Model>(n, first, q1, median, slope, margin, lift));
}

template<class Model>
inline int rounded_scalar(const int* soa, size_t stride, size_t first) {
    static_assert(compact_forest4_lut::model_fingerprint<Model>() ==
                      compact_forest4_lut::MODEL_FINGERPRINT,
                  "Regenerate the frozen forest LUT after any model change");
    auto get = [&](int id) {
        for (int slot = 0; slot < Model::FEATURE_COUNT; ++slot)
            if (Model::FEATURE_IDS[slot] == id) return soa[size_t(slot) * stride + first];
        return 0; // Fingerprint above fixes the complete required feature set.
    };
    const int dx = get(10), ax = get(12), ay = get(13), minimum = get(33), maximum = get(34);
    const int slope = get(60), margin = get(61);
    int key = (ax > 37) + (ax >= 50) + (ax >= 70) + 2 * (ax >= 80) + (dx <= -70);
    key = key * 6 + (ay > 47) + (ay > 81) + (ay > 83) + (ay > 85) + (ay > 107);
    key = key * 6 + (maximum > 75) + (maximum > 84) + 2 * (minimum > 82) + (minimum > 88);
    key = key * 6 + (slope > 127) + (slope > 128) + (slope > 132) + (slope > 133) + (slope > 134);
    key = key * 2 + (get(1) > 0);
    key = key * 2 + (get(59) > 0);
    key = key * 2 + (get(0) > 2141);
    key = key * 2 + (get(62) > 0);
    key = key * 3 + (margin > 22) + (margin > 42);
    return int(compact_forest4_lut::TABLE[key]);
}
}
