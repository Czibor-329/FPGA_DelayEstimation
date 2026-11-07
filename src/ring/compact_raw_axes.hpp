#pragma once

#include "../model/fast_geometry.hpp"
#include <array>
#include <cstdint>
#include <immintrin.h>

namespace compact_raw_axes {
struct Parts {
    __m256i x, y, ygap;
};

class Tables {
    static constexpr int width = arch::W, height = arch::H;
    static constexpr int half_band = 50, bands = height / half_band;
    static constexpr int plane_words = width * width;
    enum Plane { ordinary, same_even_band, different_blocks };
    alignas(64) std::array<uint32_t, 3 * plane_words> xpack_;
    alignas(64) std::array<uint32_t, bands * height> yclass_;
    alignas(64) std::array<uint32_t, 2 * height - 1> ydiff_;

    static_assert(width == 120 && height == 550, "Raw axis tables require the K3 grid");
    static_assert([] {
        for (int y = 0; y < height; ++y) {
            if (arch::gy[y] != arch::gy[(y / half_band) * half_band] ||
                arch::gy[y] < 0 || arch::gy[y] >= 64 || ((41*y) >> 11) != y / half_band)
                return false;
        }
        return true;
    }(), "Source half-band must determine Y geometry exactly");
    static_assert([] {
        for (auto gx : arch::gx) if (gx < 0 || gx >= 1024) return false;
        return true;
    }() && 1023 + 292 + 15*25/2 + 125*((width-1)/10) < 4096, "X cost exceeds 12 bits");
    static_assert(127*((height-1)/12) < 8192 && 64*46+(height-1)/12 < 4096,
                  "Y cost or VQ curve index exceeds its field");

  public:
    Tables() {
        packed_geometry::Tables geometry;
        // Representatives satisfy, respectively, neither rule, crossing
        // eligibility, and detour eligibility. Reuse W's exact geometry.
        constexpr int sy[] = {50, 0, 50}, ty[] = {50, 0, 100};
        for (int plane = ordinary; plane <= different_blocks; ++plane) {
            const int ygap = std::abs(arch::gy[ty[plane]] - arch::gy[sy[plane]]);
            for (int ax = 0; ax < width; ++ax) {
                for (int bx = 0; bx < width; ++bx) {
                    const auto g = geometry.get(ax, sy[plane], bx, ty[plane], 0);
                    const int adx = std::abs(g.dx), kx = adx / 10;
                    const int magnitude = 10*std::min(3,kx) + adx%10;
                    const int folded = g.dx < 0 ? -magnitude : magnitude;
                    const unsigned cost = g.geo - ygap + 125*kx;
                    xpack_[plane*plane_words + ax*width + bx] =
                        (uint32_t((folded+39)*12) << 12) | cost;
                }
            }
        }
        for (int band = 0; band < bands; ++band) {
            for (int by = 0; by < height; ++by) {
                const int target_band = by/half_band;
                const int plane = band == target_band && !(band & 1) ? same_even_band :
                                  band/2 != target_band/2 ? different_blocks : ordinary;
                const int gap = std::abs(arch::gy[by] - arch::gy[band*half_band]);
                yclass_[band*height+by] = (uint32_t(plane*plane_words) << 6) | uint32_t(gap);
            }
        }
        for (int dy = 1-height; dy < height; ++dy) {
            const int ay = std::abs(dy), ky = ay/12;
            const unsigned negative = dy < 0;
            ydiff_[dy+height-1] = uint32_t(ky * (negative ? 125 : 127)) |
                                  (uint32_t(ky + negative*64*46) << 13) |
                                  (uint32_t(ay%12) << 25) | (negative << 31);
        }
    }

    // All coordinates are validated raw no-hop positions. x[11:0] is
    // X geometry + 125*kx; x>>12 is (folded_dx+39)*12. y encodes base_y,
    // signed-half curve tag, ry, and sign at offsets 0, 13, 25, and 31.
    inline Parts parts(__m256i ax, __m256i ay, __m256i bx, __m256i by) const {
        const auto band = _mm256_srli_epi16(_mm256_mullo_epi16(ay, _mm256_set1_epi16(41)), 11);
        const auto yi = _mm256_add_epi32(_mm256_mullo_epi16(band, _mm256_set1_epi16(height)), by);
        const auto cls = _mm256_i32gather_epi32(reinterpret_cast<const int*>(yclass_.data()), yi, 4);
        const auto pair = _mm256_add_epi32(_mm256_mullo_epi16(ax, _mm256_set1_epi16(width)), bx);
        const auto xi = _mm256_add_epi32(_mm256_srli_epi32(cls,6), pair);
        const auto di = _mm256_add_epi32(_mm256_sub_epi32(by,ay), _mm256_set1_epi32(height-1));
        return {_mm256_i32gather_epi32(reinterpret_cast<const int*>(xpack_.data()), xi, 4),
                _mm256_i32gather_epi32(reinterpret_cast<const int*>(ydiff_.data()), di, 4),
                _mm256_and_si256(cls, _mm256_set1_epi32(63))};
    }
};
}
