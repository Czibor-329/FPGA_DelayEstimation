#pragma once
#include <immintrin.h>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace endpoint_gated {
struct Classes {
    std::vector<uint16_t> ids;
    std::vector<uint8_t> nonzero;
    size_t zero_classes = 0, zero_site_ids = 0;
    Classes(const uint16_t *original, size_t count, const uint8_t *corrections, size_t groups)
        : ids(count+1), nonzero(groups) {
        if (!groups || groups > 65535) throw std::runtime_error("gated class count overflow");
        for (size_t c = 0; c < groups; ++c) {
            unsigned any = 0;
            for (size_t p = 0; p < 288; ++p) any |= corrections[c*288+p];
            nonzero[c] = any != 0;
            zero_classes += !any;
        }
        for (size_t i = 0; i < count; ++i) {
            unsigned c = original[i];
            if (c >= groups) throw std::runtime_error("gated class index out of range");
            ids[i] = nonzero[c] ? uint16_t(c+1) : 0;
            zero_site_ids += ids[i] == 0;
        }
        // One extra uint16 makes the final 32-bit class gather readable.
        ids[count] = 0;
    }
};

template<int Sites, class Normalized>
inline size_t addresses(const Normalized &n, size_t count,
#ifdef RING_MEDIAN_PREP
                        const int *ids, const uint8_t* costs,
#else
                        const uint16_t *ids,
#endif
                        uint32_t sentinel, uint32_t *source, uint32_t *target, int *any) {
    const auto zero = _mm256_setzero_si256(), ones = _mm256_set1_epi32(-1);
    const auto sites = _mm256_set1_epi32(Sites), ports = _mm256_set1_epi32(288);
    const auto u16 = _mm256_set1_epi32(65535), fallback = _mm256_set1_epi32(sentinel);
    auto load = [](const int *p) { return _mm256_loadu_si256((const __m256i *)p); };
    size_t i = 0;
    for (; i + 8 <= count; i += 8) {
        auto active = _mm256_xor_si256(_mm256_cmpeq_epi32(load(n.correction_valid+i), zero), ones);
        auto q = _mm256_or_si256(
            _mm256_and_si256(_mm256_srai_epi32(load(n.dx+i), 31), _mm256_set1_epi32(1)),
            _mm256_and_si256(_mm256_srai_epi32(load(n.dy+i), 31), _mm256_set1_epi32(2)));
        auto first = _mm256_add_epi32(_mm256_mullo_epi32(q, sites), load(n.source_site+i));
        auto last = _mm256_add_epi32(
            _mm256_mullo_epi32(_mm256_add_epi32(q, _mm256_set1_epi32(4)), sites),
            load(n.target_site+i));
#ifdef RING_MEDIAN_PREP
        auto a = _mm256_add_epi32(_mm256_i32gather_epi32(ids, first, 4), load(n.sp+i));
        auto b = _mm256_add_epi32(_mm256_i32gather_epi32(ids, last, 4), load(n.tp+i));
        a = _mm256_mask_i32gather_epi32(zero,(const int*)costs,a,active,1);
        b = _mm256_mask_i32gather_epi32(zero,(const int*)costs,b,active,1);
        auto result = _mm256_max_epi32(_mm256_and_si256(a,_mm256_set1_epi32(255)),
                                       _mm256_and_si256(b,_mm256_set1_epi32(255)));
        _mm256_storeu_si256((__m256i *)(any+i), result);
#else
        auto a = _mm256_and_si256(_mm256_mask_i32gather_epi32(
            zero, (const int *)ids, first, active, 2), u16);
        auto b = _mm256_and_si256(_mm256_mask_i32gather_epi32(
            zero, (const int *)ids, last, active, 2), u16);
        auto am = _mm256_cmpgt_epi32(a, zero), bm = _mm256_cmpgt_epi32(b, zero);
        auto mask = _mm256_and_si256(active, _mm256_or_si256(am, bm));
        a = _mm256_add_epi32(_mm256_mullo_epi32(_mm256_add_epi32(a, ones), ports), load(n.sp+i));
        b = _mm256_add_epi32(_mm256_mullo_epi32(_mm256_add_epi32(b, ones), ports), load(n.tp+i));
        a = _mm256_blendv_epi8(fallback, a, am);
        b = _mm256_blendv_epi8(fallback, b, bm);
        _mm256_storeu_si256((__m256i *)(source+i), a);
        _mm256_storeu_si256((__m256i *)(target+i), b);
        _mm256_storeu_si256((__m256i *)(any+i), mask);
#endif
    }
    return i;
}

inline size_t apply(size_t count, const int *any, const uint32_t *source,
                    const uint32_t *target, const uint8_t *corrections, int *values,
                    uint64_t &sum) {
    const auto zero = _mm256_setzero_si256(), ones = _mm256_set1_epi32(-1);
    const auto u8 = _mm256_set1_epi32(255);
    auto total = zero;
    size_t i = 0;
    for (; i + 8 <= count; i += 8) {
        auto active = _mm256_xor_si256(_mm256_cmpeq_epi32(
            _mm256_loadu_si256((const __m256i *)(any+i)), zero), ones);
        if (_mm256_testz_si256(active, active)) continue;
        auto a = _mm256_mask_i32gather_epi32(zero, (const int *)corrections,
            _mm256_loadu_si256((const __m256i *)(source+i)), active, 1);
        auto b = _mm256_mask_i32gather_epi32(zero, (const int *)corrections,
            _mm256_loadu_si256((const __m256i *)(target+i)), active, 1);
        auto correction = _mm256_max_epi32(_mm256_and_si256(a, u8), _mm256_and_si256(b, u8));
        auto value = _mm256_loadu_si256((const __m256i *)(values+i));
        _mm256_storeu_si256((__m256i *)(values+i), _mm256_add_epi32(value, correction));
        total = _mm256_add_epi32(total, correction);
    }
    auto half = _mm_add_epi32(_mm256_castsi256_si128(total), _mm256_extracti128_si256(total, 1));
    half = _mm_hadd_epi32(half, half);
    half = _mm_hadd_epi32(half, half);
    sum += uint32_t(_mm_cvtsi128_si32(half));
    return i;
}
}
