#pragma once
// Research-only ranking probe. Uniform candidate selection never reads labels.
#include "../../architecture/topology.hpp"
#include "../../architecture/core_data.hpp"
#include "../../model/fast_geometry.hpp"
#include <array>
#include <algorithm>
#include <cstdint>
#include <iostream>
#include <stdexcept>

namespace endpoint_candidates {
constexpr int INF = 1000000;
struct Choice { int score = INF, port = -1, arc = 0, type = -1; };
struct EndpointValues { int first = 0, last = 0; };
struct Stats {
    uint64_t queries = 0, geometric_fallbacks = 0, empty_rank_fallbacks = 0;
    void print() const {
        std::cerr << "endpoint_rank queries=" << queries << " geometric_fallbacks="
                  << geometric_fallbacks << " empty_rank_fallbacks=" << empty_rank_fallbacks << '\n';
    }
};

template<class Physical, class Uniform>
int solve(routing::Endpoint s, routing::Endpoint t, int extra, int base, int count,
          const std::array<int, 208> &input_ports, const packed_geometry::Tables &geometry,
          Physical &physical, Uniform &uniform, Stats &stats, int fallback_mode = 0,
          EndpointValues *endpoint_values = nullptr) {
    ++stats.queries;
    auto g = geometry.get(s.x, s.y, t.x, t.y, 0);
    bool block = g.dx != t.x - s.x;
    std::array<Choice, 16> first{}, last{};
    int direct_first = INF, direct_last = INF;
    int target = coredata::dstmap[t.p];
    if (target < 0) throw std::runtime_error("rank target port");
    for (int z = arch::offset[s.p]; z < arch::offset[s.p + 1]; ++z) {
        auto edge = arch::edges[z];
        if (s.x == t.x && s.y == t.y && edge.to == t.p)
            direct_first = std::min(direct_first, int(edge.delay));
        if (arch::net_to[edge.to] < 0) continue;
        int type = arch::net_type[edge.to], port = arch::net_to[edge.to];
        int value = int(edge.delay) + uniform(g.dx - arch::dx[type], g.dy - arch::dy[type], port, t.p);
        if (value < first[type].score) first[type] = {value, port, int(edge.delay), type};
    }
    if (s.x == t.x && s.y == t.y)
        direct_last = int(coredata::direct[coredata::srcmap[s.p] * 288 + target]);
    for (int z = 0; z < coredata::counts[target]; ++z) {
        int k = target * coredata::FAN_PAD + z;
        int p = input_ports[coredata::indices[k]], port = arch::net_from[p];
        if (port < 0) continue;
        int type = arch::net_type[p];
        int value = coredata::costs[k] + uniform(g.dx - arch::dx[type], g.dy - arch::dy[type], s.p, port);
        if (value < last[type].score) last[type] = {value, port, coredata::costs[k], type};
    }
    auto select = [&](std::array<Choice, 16> choices, bool reverse, int direct) {
        auto origin = reverse ? t : s;
        bool fallback = fallback_mode == 1 ? false : block;
        for (auto entry : choices) if (entry.port >= 0) {
            auto hop = routing::hop(origin.x, origin.y, entry.type, reverse);
            if (!hop.valid()) continue;
            auto child = reverse ? geometry.get(s.x, s.y, hop.x, hop.y, 0)
                                 : geometry.get(hop.x, hop.y, t.x, t.y, 0);
            if (fallback_mode != 1 && (child.dx != g.dx - arch::dx[entry.type] || child.dy != g.dy - arch::dy[entry.type]))
                fallback = true;
        }
        std::sort(choices.begin(), choices.end(), [](Choice a, Choice b) {
            return a.score != b.score ? a.score < b.score : a.type < b.type;
        });
        int best = direct;
        if (!fallback) {
            for (int j = 0; j < count; ++j) {
                auto entry = choices[j];
                if (entry.port < 0) continue;
                auto hop = routing::hop(origin.x, origin.y, entry.type, reverse);
                if (!hop.valid()) continue;
                if (fallback_mode == 2) {
                    auto child = reverse ? geometry.get(s.x, s.y, hop.x, hop.y, 0)
                                         : geometry.get(hop.x, hop.y, t.x, t.y, 0);
                    best = std::min(best, entry.score + int(hop.delay) + child.geo);
                } else {
                    int middle = reverse ? physical(s, {hop.x, hop.y, entry.port})
                                         : physical({hop.x, hop.y, entry.port}, t);
                    best = std::min(best, entry.arc + int(hop.delay) + middle);
                }
            }
            if (best == INF) { ++stats.empty_rank_fallbacks; fallback = true; }
        } else ++stats.geometric_fallbacks;
        if (fallback) {
            if (fallback_mode != 0) return base - extra;
            // Exact teacher fallback where the uniform displacement ranking is not transferable.
            if (!reverse) for (int z = arch::offset[s.p]; z < arch::offset[s.p + 1]; ++z) {
                auto edge = arch::edges[z];
                if (arch::net_to[edge.to] < 0) continue;
                auto hop = routing::hop(s.x, s.y, arch::net_type[edge.to]);
                if (hop.valid()) best = std::min(best, int(edge.delay) + int(hop.delay) +
                    physical({hop.x, hop.y, arch::net_to[edge.to]}, t));
            }
            if (reverse) for (int z = 0; z < coredata::counts[target]; ++z) {
                int k = target * coredata::FAN_PAD + z, p = input_ports[coredata::indices[k]];
                if (arch::net_from[p] < 0) continue;
                auto hop = routing::hop(t.x, t.y, arch::net_type[p], true);
                if (hop.valid()) best = std::min(best, coredata::costs[k] + int(hop.delay) +
                    physical(s, {hop.x, hop.y, arch::net_from[p]}));
            }
        }
        if (best == INF) throw std::runtime_error("no ranked endpoint transition");
        return best;
    };
    int a = select(first, false, direct_first), b = select(last, true, direct_last);
    if (endpoint_values) *endpoint_values = {a + extra, b + extra};
    return block ? std::min(a, b) + extra : std::max({base, a + extra, b + extra});
}
}
