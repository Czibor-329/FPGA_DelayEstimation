#pragma once
#include <immintrin.h>
#include <cstdint>
#include <cstddef>
#ifdef RING_CORE_V_KX
#include "v_transverse_fold.hpp"
#endif

namespace ring_v48 {
inline constexpr size_t ELEMENTS = size_t(208) * 73 * 24 * 288;
inline bool active(int dx, int dy) noexcept {
    return dx >= -36 && dx <= 36 && ((dy >= -48 && dy <= -37) || (dy >= 37 && dy <= 48));
}
inline size_t index(int source, int dx, int dy, int target) noexcept {
    int row = dy < 0 ? dy + 48 : dy - 25;
    return ((size_t(source) * 73 + size_t(dx + 36)) * 24 + size_t(row)) * 288 + size_t(target);
}
}

namespace derive_offsets {
#ifdef RING_CORE_H_RADIUS
static_assert(RING_CORE_H_RADIUS >= 0 && RING_CORE_H_RADIUS <= 48,
              "Requested H radius must fit the architecture asset");
inline constexpr int horizontal_radius = RING_CORE_H_RADIUS;
#else
inline constexpr int horizontal_radius = 48;
#endif
// Compute addresses as 32-bit offsets inside one architecture-only model arena.
// All model values and formulas are unchanged; only address arithmetic is SIMD.
struct PackedBatch {
#ifdef RING_SCALAR_MAIN
    alignas(32) uint32_t fetched_v[512], fetched_h[512];
#endif
    alignas(32) uint32_t v[512], h[512], s[512], m0[512], m1[512];
};
template <class Normalized>
#ifdef RING_CORE_FUSED_DERIVE
__attribute__((always_inline))
#endif
inline size_t batch(const Normalized &n, size_t count, PackedBatch &out, uint32_t v0, uint32_t v1,
                    uint32_t s0, uint32_t s1, uint32_t h0, uint32_t h1, uint32_t corner, uint32_t ring,
                    size_t output_first = 0) {
    auto splat = [](int a) { return _mm256_set1_epi32(a); };
    auto add = [](__m256i a, __m256i b) { return _mm256_add_epi32(a, b); };
    auto sub = [](__m256i a, __m256i b) { return _mm256_sub_epi32(a, b); };
    auto mul = [&](__m256i a, int b) { return _mm256_mullo_epi32(a, splat(b)); };
    auto load = [](const int *p) { return _mm256_load_si256((const __m256i *)p); };
    auto base = [](uint32_t p) { return _mm256_set1_epi32(p); };
    auto vb0 = base(v0), vb1 = base(v1);
#ifndef RING_CORE_NO_HORIZONTAL
    auto hb0 = base(h0), hb1 = base(h1);
#endif
#ifndef RING_CORE_V_ONLY
    auto cb = base(corner), rb = base(ring);
#endif
    size_t i = 0;
    for (; i + 8 <= count; i += 8) {
        auto dx = load(n.dx + i), dy = load(n.dy + i), src = load(n.sp + i), dst = load(n.tp + i);
        auto ax = _mm256_abs_epi32(dx), ay = _mm256_abs_epi32(dy);
        auto xs = _mm256_srai_epi32(dx, 31), ys = _mm256_srai_epi32(dy, 31);
        // Exact quotient identities on this architecture's coordinate range.
        auto kx = _mm256_srli_epi32(mul(ax, 205), 11), ky = _mm256_srli_epi32(mul(ay, 683), 13);
        auto rx = sub(ax, mul(kx, 10)), ry = sub(ay, mul(ky, 12));
        auto extra = _mm256_max_epi32(splat(0), sub(kx, splat(6)));
#ifdef RING_CORE_V_KX
        // Change only the V lookup address. meta1 and H retain the real kx.
        const auto selected_kx = _mm256_min_epi32(kx, splat(v_transverse_fold::max_quotient));
        const auto x = _mm256_sign_epi32(add(mul(selected_kx, 10), rx), dx);
        const auto column = add(x, splat(v_transverse_fold::radius));
        const auto vi = add(mul(add(mul(add(mul(src, v_transverse_fold::columns), column), 12), ry), 288), dst);
#else
        auto x = _mm256_sign_epi32(sub(ax, mul(extra, 10)), dx);
        auto vi = add(mul(add(mul(add(mul(src, 139), add(x, splat(69))), 12), ry), 288), dst);
#endif
#ifndef RING_CORE_NO_HORIZONTAL
        auto hi = add(mul(add(mul(add(mul(src, 2 * horizontal_radius + 1),
                                     add(dy, splat(horizontal_radius))), 10), rx), 288), dst);
#endif
#ifndef RING_CORE_V_ONLY
        auto ci = add(
            mul(add(mul(add(mul(src, 73), add(dx, splat(36))), 73), add(dy, splat(36))), 288), dst);
        auto iscore36 =
            _mm256_and_si256(_mm256_cmpgt_epi32(splat(37), ax), _mm256_cmpgt_epi32(splat(37), ay));
        auto isring = _mm256_and_si256(_mm256_cmpgt_epi32(splat(37), ax),
            _mm256_and_si256(_mm256_cmpgt_epi32(ay, splat(36)), _mm256_cmpgt_epi32(splat(49), ay)));
        auto ringrow = _mm256_blendv_epi8(sub(dy, splat(25)), add(dy, splat(48)), ys);
        auto ri = add(mul(add(mul(add(mul(src, 73), add(dx, splat(36))), 24), ringrow), 288), dst);
        auto iscorner = _mm256_or_si256(iscore36, isring);
#else
        const auto iscorner = splat(0);
#endif
#ifndef RING_CORE_NO_HORIZONTAL
        auto hashorizontal = _mm256_andnot_si256(iscorner,
            _mm256_cmpgt_epi32(splat(horizontal_radius + 1), ay));
#endif
        auto direct = _mm256_cmpeq_epi32(_mm256_or_si256(dx, dy), splat(0));
        auto iszero =
            _mm256_or_si256(load(n.zero + i), _mm256_cmpeq_epi32(load(n.valid + i), splat(0)));
        auto flags = _mm256_or_si256(
            _mm256_or_si256(_mm256_and_si256(xs, splat(8)), _mm256_and_si256(ys, splat(16))),
            _mm256_or_si256(_mm256_and_si256(iscorner, splat(1)),
                            _mm256_or_si256(_mm256_and_si256(direct, splat(4)),
                                            _mm256_and_si256(iszero, splat(2)))));
        auto meta0 = _mm256_or_si256(load(n.geo + i), _mm256_slli_epi32(dst, 16));
        auto meta1 = _mm256_or_si256(
            ky, _mm256_or_si256(
                    _mm256_slli_epi32(kx, 8),
                    _mm256_or_si256(_mm256_slli_epi32(_mm256_blendv_epi8(extra, src, direct), 16),
                                    _mm256_slli_epi32(flags, 24))));
        auto vp = add(_mm256_blendv_epi8(vb0, vb1, ys), mul(vi, 4));
#ifndef RING_CORE_V_ONLY
        vp = _mm256_blendv_epi8(vp, add(cb, add(ci, _mm256_srli_epi32(ci, 1))), iscore36);
        vp = _mm256_blendv_epi8(vp, add(rb, add(ri, _mm256_srli_epi32(ri, 1))), isring);
#endif
        // Inactive rows can have sentinel port IDs. Prefetch the arena guard for them.
#if defined(RING_CORE_NO_HORIZONTAL) || defined(RING_SCALAR_MAIN)
        vp = _mm256_andnot_si256(iszero, vp);
#endif
        // Callers start each output slice at an eight-row boundary.
        const size_t row = output_first + i;
#ifndef RING_CORE_NO_HORIZONTAL
        auto hp =
            _mm256_and_si256(hashorizontal, add(_mm256_blendv_epi8(hb0, hb1, xs), mul(hi, 3)));
        #ifdef RING_SCALAR_MAIN
        hp = _mm256_andnot_si256(iszero, hp);
#endif
        _mm256_store_si256((__m256i *)(out.h + row), hp);
#endif
#ifndef RING_CORE_V_ONLY
        auto sp = _mm256_and_si256(iscorner, _mm256_slli_epi32(_mm256_and_si256(dst, splat(1)), 2));
        _mm256_store_si256((__m256i *)(out.s + row), sp);
#endif
        _mm256_store_si256((__m256i *)(out.v + row), vp);
        _mm256_store_si256((__m256i *)(out.m0 + row), meta0);
        _mm256_store_si256((__m256i *)(out.m1 + row), meta1);
    }
    return i;
}
}
