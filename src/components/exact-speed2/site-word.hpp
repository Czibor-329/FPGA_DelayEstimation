// median地址与原ML16共用源site word；低16=gated class，高16=change mask。
#pragma once
namespace fused_site {
template<int Sites, class Normalized>
inline size_t addresses(const Normalized &n, size_t count, const uint16_t *ids,const uint32_t* site_words,
                        uint32_t sentinel, uint32_t *source, uint32_t *target, int *any,uint32_t* source_features) {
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
        // 特征合法掩码宽于median eligible掩码，二者必须保持独立。
        auto feature_active=_mm256_and_si256(_mm256_xor_si256(_mm256_cmpeq_epi32(load(n.valid+i),zero),ones),
                                           _mm256_cmpeq_epi32(load(n.zero+i),zero));
        auto word=_mm256_mask_i32gather_epi32(zero,(const int*)site_words,first,feature_active,4);
        _mm256_storeu_si256((__m256i*)(source_features+i),word);
        auto a=_mm256_and_si256(_mm256_and_si256(word,u16),active);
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
    }
    return i;
}

}
