#pragma once
// Label-free feature contract shared by offline exports and any future runtime.
// This header is not included by the production estimator.
#include "../../architecture/arch_data.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <limits>

namespace near_correction {
inline constexpr int CONTRACT_VERSION = 1;
inline constexpr int PROFILE_COUNT = 128;
inline constexpr int BLOCK_TABLE_SIZE = 2 * 2 * 8 * 8 * 8 * 16;
inline constexpr int INVALID_OPEN_DISTANCE = 999;

struct ProfileCode {
    uint8_t profile = 0, boundary = 0, fee = 0;
    int min_positive_fee = 0;
};

// Profile.net[type] is {valid, displacement_change, reduced_fee} in the
// original endpoint_distill class's net order. Quadrant is sideq & 3.
template<class Profile>
inline ProfileCode compact_profile(const Profile& p, int quadrant) {
    int tiers[4] = {}, minimum = std::numeric_limits<int>::max();
    for (int type = 0; type < 16; ++type) {
        if (p.net[type][0] && p.net[type][2] > 0)
            minimum = std::min(minimum, int(p.net[type][2]));
        int direction, length;
        if (arch::dx[type]) {
            direction = ((arch::dx[type] > 0) == !(quadrant & 1)) ? 0 : 1;
            length = std::abs(int(arch::dx[type]));
        } else {
            direction = ((arch::dy[type] > 0) == !(quadrant & 2)) ? 2 : 3;
            length = std::abs(int(arch::dy[type]));
        }
        if (!p.net[type][0])
            tiers[direction] = std::max(tiers[direction], length == 1 ? 3 : length <= 4 ? 2 : 1);
    }
    int abnormal = 0, boundary = 0;
    for (int direction = 0; direction < 4; ++direction) {
        if (!tiers[direction]) continue;
        ++abnormal;
        boundary = 1 + 3 * direction + tiers[direction] - 1;
    }
    if (abnormal > 1) boundary = 13;
    if (p.change_mask) boundary = abnormal ? 15 : 14;
    if (minimum == std::numeric_limits<int>::max()) minimum = 0;
    constexpr int fee_values[] = {0, 16, 18, 156, 196, 292, 354};
    int fee = 7;
    for (int i = 0; i < 7; ++i)
        if (minimum == fee_values[i]) fee = i;
    return {uint8_t(boundary * 8 + fee), uint8_t(boundary), uint8_t(fee), minimum};
}

struct OpenDistances { int lower, upper; };
// Exact contract used by train_near_tree.py, including sites already in an
// open band. These are reference-line distances, not a nearest-path distance.
inline OpenDistances open_distances(int y) {
    if (unsigned(y) >= unsigned(arch::H)) return {INVALID_OPEN_DISTANCE, INVALID_OPEN_DISTANCE};
    const int lower = (y / 100) * 100 - 1, upper = (y / 100) * 100 + 50;
    return {lower >= 0 ? std::abs(y - lower) : INVALID_OPEN_DISTANCE,
            upper < arch::H ? std::abs(y - upper) : INVALID_OPEN_DISTANCE};
}

inline bool broad_near_gate(int dx, int dy, bool valid, bool zero) {
    return valid && !zero && std::abs(dx) <= 36 && std::abs(dy) <= 48;
}

inline bool projected_block_cross(int sx, int sy, int tx, int ty, int dx, int dy) {
    if (unsigned(sx) >= unsigned(arch::W) || unsigned(tx) >= unsigned(arch::W) ||
        unsigned(sy) >= unsigned(arch::H) || unsigned(ty) >= unsigned(arch::H)) return false;
    const bool sides = (sx < 76 && tx >= 90) || (tx < 76 && sx >= 90);
    if (!sides || sy / 50 != ty / 50 || (sy / 50) % 2 != 0 || arch::gy[sy] != arch::gy[ty]) return false;
    const int actual_dx = tx - sx;
    return dx == actual_dx - (actual_dx > 0 ? 14 : -14) && dy == ty - sy;
}

inline int distance_bucket(int distance) {
    if (distance <= 3) return std::max(distance, 0);
    return distance <= 5 ? 4 : distance <= 8 ? 5 : distance <= 12 ? 6 : 7;
}

inline int cross_span_bucket(int span) {
    return span <= 16 ? 0 : span <= 18 ? 1 : span <= 20 ? 2 : span <= 24 ? 3 :
           span <= 28 ? 4 : span <= 32 ? 5 : span <= 36 ? 6 : 7;
}

struct BlockDescriptor {
    bool eligible = false;
    uint16_t key = 0;
    int escape_row = -1, escape_side = -1, x_reverse = 0;
    int source_distance = INVALID_OPEN_DISTANCE, target_distance = INVALID_OPEN_DISTANCE;
    int source_bucket = 7, target_bucket = 7, span_bucket = 7, core_bucket = 0;
    int gap_extra = 0;
};

// A finite geometric classification, not a path solver. At most one open row
// can be within 12 rows of both endpoints of the same 50-row closed band.
inline BlockDescriptor block_descriptor(int sx, int sy, int tx, int ty, int dx, int dy,
                                        int core_without_geometry, bool valid, bool zero) {
    BlockDescriptor out;
    if (!valid || zero || !projected_block_cross(sx, sy, tx, ty, dx, dy) ||
        std::abs(tx - sx) > 36 || std::abs(ty - sy) > 12) return out;
    const int lo = (sy / 100) * 100, candidates[] = {lo - 1, lo + 50};
    for (int side = 0; side < 2; ++side) {
        const int escape = candidates[side];
        if (unsigned(escape) >= unsigned(arch::H)) continue;
        const int ds = std::abs(sy - escape), dt = std::abs(ty - escape);
        if (std::max(ds, dt) > 12) continue;
        out.eligible = true;
        out.escape_row = escape;
        out.escape_side = side;
        out.x_reverse = tx < sx;
        out.source_distance = ds;
        out.target_distance = dt;
        out.source_bucket = distance_bucket(ds);
        out.target_bucket = distance_bucket(dt);
        out.span_bucket = cross_span_bucket(std::abs(tx - sx));
        out.core_bucket = std::clamp(core_without_geometry / 64, 0, 15);
        int key = side * 2 + out.x_reverse;
        key = key * 8 + out.source_bucket;
        key = key * 8 + out.target_bucket;
        key = key * 8 + out.span_bucket;
        key = key * 16 + out.core_bucket;
        out.key = uint16_t(key);
        out.gap_extra = std::abs(int(arch::gy[escape]) - int(arch::gy[sy])) +
                        std::abs(int(arch::gy[escape]) - int(arch::gy[ty])) -
                        std::abs(int(arch::gy[ty]) - int(arch::gy[sy]));
        return out;
    }
    return out;
}
}
