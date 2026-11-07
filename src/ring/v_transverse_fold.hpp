#pragma once
#include <cstddef>

// Original architecture input layout: [source208][signed_x=-69..69][ry=0..11].
// The optional runtime table keeps every source/target, sign, and phase.
namespace v_transverse_fold {
static_assert(RING_CORE_V_KX >= 0 && RING_CORE_V_KX <= 5,
              "V fold requires K=0..5; omit RING_CORE_V_KX for the original K=6");
inline constexpr int max_quotient = RING_CORE_V_KX;
inline constexpr int radius = 10 * max_quotient + 9;
inline constexpr int columns = 2 * radius + 1;
inline constexpr std::size_t phases = 12;
inline constexpr std::size_t asset_columns = 139;
inline constexpr int asset_radius = 69;
inline constexpr std::size_t source_points = columns * phases;
inline constexpr std::size_t total_points = 208 * source_points;

inline constexpr int signed_x(int dx, int real_kx, int rx) {
    const int value = 10 * (real_kx < max_quotient ? real_kx : max_quotient) + rx;
    return dx < 0 ? -value : value;
}

inline constexpr int x_at(std::size_t packed_point) {
    return int((packed_point / phases) % columns) - radius;
}

// Map per point, including lanes of a 64-point tile that cross a source boundary.
inline constexpr std::size_t asset_point(std::size_t packed_point) {
    return (packed_point / source_points) * asset_columns * phases
         + (asset_radius - radius) * phases + packed_point % source_points;
}

static_assert(total_points % 64 == 0 && columns == 20 * max_quotient + 19);
static_assert(x_at(0) == -radius && x_at(source_points - 1) == radius);
static_assert(asset_point(0) == (asset_radius - radius) * phases);
static_assert(asset_point(source_points - 1) == (asset_radius + radius + 1) * phases - 1);
static_assert(asset_point(source_points) == asset_columns * phases + asset_point(0));
static_assert(asset_point(total_points - 1) < 208 * asset_columns * phases);
static_assert(signed_x(119, 11, 9) == radius && signed_x(-119, 11, 9) == -radius);
}
