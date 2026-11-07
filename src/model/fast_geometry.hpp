#pragma once
#include "../architecture/arch_data.hpp"
#include <array>
#include <algorithm>
#include <cstdlib>
#include <cstdint>
namespace packed_geometry {
struct Result {
    int dx, dy, geo;
};
class Tables {
    std::array<uint32_t, arch::W> x_{};
    std::array<uint16_t, arch::H> y_{};

  public:
    Tables() {
        for (int x = 0; x < arch::W; x++)
            x_[x] = uint32_t(arch::gx[x]) | uint32_t(x < 76 ? 1 : x >= 90 ? 2 : 4) << 16;
        for (int y = 0; y < arch::H; y++)
            y_[y] = uint16_t(arch::gy[y]) | uint16_t(y / 50) << 8;
    }
    inline Result get(int ax, int ay, int bx, int by, int extra) const {
        uint32_t xa = x_[ax], xb = x_[bx];
        uint16_t ya = y_[ay], yb = y_[by];
        int dx = bx - ax, dy = by - ay;
        int geo = extra + std::abs(int(int16_t(xb - xa))) + std::abs(int(int8_t(yb - ya)));
        if (((xa ^ xb) >> 16) == 3 && ya == yb && !(ya & 256)) {
            dx += dx < 0 ? 14 : -14;
            geo += 292;
        }
        if ((xa & xb & (4u << 16)) && ((ya ^ yb) & 0xfe00)) {
            int det = std::max(0, std::min(ax + bx - 150, 180 - ax - bx) - std::abs(bx - ax));
            geo += det * 25 / 2;
        }
        return {dx, dy, geo};
    }
};
}
