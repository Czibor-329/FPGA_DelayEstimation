#pragma once
#include "arch_data.hpp"
#include <vector>
#include <cstdlib>
#include <cstdint>
namespace routing {
struct Hop {
    int16_t x = -1, y = -1;
    uint16_t delay = 0;
    bool valid() const {
        return x >= 0;
    }
};
inline bool exists(int x, int y) {
    return unsigned(x) < arch::W && unsigned(y) < arch::H && arch::exists[y * arch::W + x];
}
// Exact net semantics: crossable blocks do not count toward the wire span.
inline Hop hop(int x, int y, int type, bool reverse = false) {
    int dx = arch::dx[type], dy = arch::dy[type];
    if (reverse) {
        dx = -dx;
        dy = -dy;
    }
    int tx = x + dx, ty = y + dy, cost = 0;
    for (const auto &b : arch::blocks) {
        if (dx && y >= b.lo && y <= b.hi && b.hc) {
            if (dx > 0 && x < b.left && tx >= b.left) {
                tx += b.right - b.left + 1;
                cost += b.hcost;
            }
            if (dx < 0 && x > b.right && tx <= b.right) {
                tx -= b.right - b.left + 1;
                cost += b.hcost;
            }
        }
        if (dy && x >= b.left && x <= b.right && b.vc) {
            if (dy > 0 && y < b.lo && ty >= b.lo) {
                ty += b.hi - b.lo + 1;
                cost += b.vcost;
            }
            if (dy < 0 && y > b.hi && ty <= b.hi) {
                ty -= b.hi - b.lo + 1;
                cost += b.vcost;
            }
        }
    }
    if (!exists(tx, ty))
        return {};
    cost += std::abs(arch::gx[tx] - arch::gx[x]) + std::abs(arch::gy[ty] - arch::gy[y]);
    return {(int16_t)tx, (int16_t)ty, (uint16_t)cost};
}
struct Endpoint {
    int x, y, p;
};
// A zero-length path or the source's sole outgoing Net already reaches the
// target. Test BEFORE independently projecting the two endpoints: projecting
// both ends of that Net would incorrectly introduce an I -> Z cycle.
inline int terminal_delay(const Endpoint& s, const Endpoint& t) {
    if (unsigned(s.p) >= arch::NP || unsigned(t.p) >= arch::NP ||
        !exists(s.x, s.y) || !exists(t.x, t.y)) return -1;
    if (s.x == t.x && s.y == t.y && s.p == t.p) return 0;
    if (arch::net_to[s.p] == t.p) {
        const auto h = hop(s.x, s.y, arch::net_type[s.p]);
        if (h.valid() && h.x == t.x && h.y == t.y) return h.delay;
    }
    return -1;
}
inline bool normalize(Endpoint &s, Endpoint &t, int &delay) {
    delay = 0;
    if (arch::net_to[s.p] >= 0) {
        auto h = hop(s.x, s.y, arch::net_type[s.p]);
        if (!h.valid())
            return false;
        s = {h.x, h.y, arch::net_to[s.p]};
        delay += h.delay;
    }
    if (arch::net_from[t.p] >= 0) {
        auto h = hop(t.x, t.y, arch::net_type[t.p], true);
        if (!h.valid())
            return false;
        t = {h.x, h.y, arch::net_from[t.p]};
        delay += h.delay;
    }
    return true;
}
}
