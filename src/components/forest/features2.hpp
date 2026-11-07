#pragma once
// dual150 feature contract v2: each row is160 native little-endian float32,
// row-major, no header or labels. All values are exact integers in float32.
// Model training uses these columns in NAME order. Predictions/labels are
// separate; column 0 is the unmodified score130/full-q1 prediction.
// Runtime can call extract() with the same normalized query and prediction.
// Context builds label-free port metadata and endpoint-class profile summaries
// once. It never owns/copies the large q1/V/H model assets.
#include <array>
#include <vector>
#include <string>
#include <map>
#include <algorithm>
#include <cstring>
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include "../../architecture/topology.hpp"
#include "../../architecture/core_data.hpp"
#include "../endpoint/family_direct_runtime.hpp"

namespace dual150 {
constexpr size_t BASE_NF = 64;
constexpr size_t NF = 160;
inline constexpr const char *NAMES[NF] = {
    "q1", "median", "core_plus_geo", "sp", "tp", "port_pair",
    "source_family", "target_family", "source_channel", "target_channel",
    "dx", "dy", "abs_dx", "abs_dy", "rx10", "ry12", "kx10", "ky12",
    "quadrant", "geo", "geo_excess", "actual_minus_projected_dx", "actual_dx",
    "sx", "sy", "tx", "ty", "sx_mod10", "sy_mod12", "tx_mod10", "ty_mod12",
    "source_edge", "target_edge", "min_x", "max_x", "min_y", "max_y",
    "sy_mod100", "ty_mod100", "source_region", "target_region",
    "source_gx", "target_gx", "source_gy", "target_gy",
    "source_class", "target_class", "source_gated_class", "target_gated_class",
    "source_valid_mask", "target_valid_mask", "source_change_mask", "target_change_mask",
    "source_max_fee", "target_max_fee", "source_min_fee", "target_min_fee",
    "sy_mod50", "ty_mod50", "correction_eligible", "V_slope", "V_margin", "H_lift", "branch",
    "source_valid_0", "source_displacement_change_0", "source_reduced_fee_0",
    "source_valid_1", "source_displacement_change_1", "source_reduced_fee_1",
    "source_valid_2", "source_displacement_change_2", "source_reduced_fee_2",
    "source_valid_3", "source_displacement_change_3", "source_reduced_fee_3",
    "source_valid_4", "source_displacement_change_4", "source_reduced_fee_4",
    "source_valid_5", "source_displacement_change_5", "source_reduced_fee_5",
    "source_valid_6", "source_displacement_change_6", "source_reduced_fee_6",
    "source_valid_7", "source_displacement_change_7", "source_reduced_fee_7",
    "source_valid_8", "source_displacement_change_8", "source_reduced_fee_8",
    "source_valid_9", "source_displacement_change_9", "source_reduced_fee_9",
    "source_valid_10", "source_displacement_change_10", "source_reduced_fee_10",
    "source_valid_11", "source_displacement_change_11", "source_reduced_fee_11",
    "source_valid_12", "source_displacement_change_12", "source_reduced_fee_12",
    "source_valid_13", "source_displacement_change_13", "source_reduced_fee_13",
    "source_valid_14", "source_displacement_change_14", "source_reduced_fee_14",
    "source_valid_15", "source_displacement_change_15", "source_reduced_fee_15",
    "target_valid_0", "target_displacement_change_0", "target_reduced_fee_0",
    "target_valid_1", "target_displacement_change_1", "target_reduced_fee_1",
    "target_valid_2", "target_displacement_change_2", "target_reduced_fee_2",
    "target_valid_3", "target_displacement_change_3", "target_reduced_fee_3",
    "target_valid_4", "target_displacement_change_4", "target_reduced_fee_4",
    "target_valid_5", "target_displacement_change_5", "target_reduced_fee_5",
    "target_valid_6", "target_displacement_change_6", "target_reduced_fee_6",
    "target_valid_7", "target_displacement_change_7", "target_reduced_fee_7",
    "target_valid_8", "target_displacement_change_8", "target_reduced_fee_8",
    "target_valid_9", "target_displacement_change_9", "target_reduced_fee_9",
    "target_valid_10", "target_displacement_change_10", "target_reduced_fee_10",
    "target_valid_11", "target_displacement_change_11", "target_reduced_fee_11",
    "target_valid_12", "target_displacement_change_12", "target_reduced_fee_12",
    "target_valid_13", "target_displacement_change_13", "target_reduced_fee_13",
    "target_valid_14", "target_displacement_change_14", "target_reduced_fee_14",
    "target_valid_15", "target_displacement_change_15", "target_reduced_fee_15"
};

struct CoreDetails {
    int slope = -1, margin = 0, lift = 0, branch = 4;
    int core_plus_geo = 0;
};

// Reconstructs four diagnostic features from already-derived table addresses.
// This scalar helper is for extraction and the runtime scalar tail. The main
// runtime should capture equivalent values during evaluate_cost::batch().
template<class Batch>
inline CoreDetails core_details(const Batch &d, size_t i, const char *arena,
                                const int *direct) {
    CoreDetails r;
    const uint32_t m0 = d.m0[i], m1 = d.m1[i];
    const unsigned flags = m1 >> 24, ky = m1 & 255, kx = (m1 >> 8) & 255;
    if (flags & 2) return r;
    uint32_t e = 0;
    std::memcpy(&e, arena + d.v[i], sizeof(e));
    int ans;
    if (flags & 1) {
        ans = e & 65535;
        r.branch = 2;
    } else {
        const bool ys = flags & 16;
        const auto pc = family_direct::pair_costs[(e >> 28) + (ys ? 16 : 0)];
        int slopes[3] = {ys ? 125 : 127, int(pc & 255), int(pc >> 8)};
        int vv[3] = {int(ky) * slopes[0], int(ky) * slopes[1] - int((e >> 10) & 511),
                     int(ky) * slopes[2] - int((e >> 19) & 511)};
        int w = 0;
        for (int j = 1; j < 3; ++j) if (vv[j] < vv[w]) w = j;
        r.slope = slopes[w];
        int ordered[3] = {vv[0], vv[1], vv[2]};
        if (ordered[1] < ordered[0]) std::swap(ordered[0], ordered[1]);
        if (ordered[2] < ordered[1]) std::swap(ordered[1], ordered[2]);
        if (ordered[1] < ordered[0]) std::swap(ordered[0], ordered[1]);
        r.margin = ordered[1] - ordered[0];
        ans = vv[w] + int(e & 1023) + 39 + 125 * int(kx);
        r.branch = 0;
        if (d.h[i]) {
            uint32_t h = 0;
            std::memcpy(&h, arena + d.h[i], sizeof(h));
            int b = h & 4095, ci = (h >> 12) & 15, hd = (h >> 16) & 255;
            int hp = std::min(b + 125 * int(kx), b - 2 * hd + (125 + ci) * int(kx));
            r.lift = std::max(0, hp - ans);
            if (r.lift) r.branch = 1;
            ans = std::max(ans, hp);
        }
    }
    if (flags & 4) {
        int v = direct[((m1 >> 16) & 255) * 288 + (m0 >> 16)];
        if (v < ans) r.branch = 3;
        ans = std::min(ans, v);
    }
    r.core_plus_geo = std::max(0, ans + int(m0 & 65535));
    return r;
}

struct ClassProfile {
    int valid_mask = 0, change_mask = 0, max_fee = 0, min_fee = 0;
    // D6 order: Net0[valid, displacement_change, reduced_fee], then Net1...
    // Invalid hops have three zeros. Classes are defined by the original full
    //16-Net displacement/fee key, so one physical representative is sufficient.
    std::array<std::array<int16_t,3>,16> net{};
};

struct Context {
    const uint16_t *class_ids;
    const uint16_t *gated_ids;
    std::vector<ClassProfile> profile;
    std::array<int, 208> source_family{}, source_channel{};
    std::array<int, 288> target_family{}, target_channel{};

    static std::pair<std::string,int> name_parts(const std::string &s) {
        size_t last = s.size();
        bool bracket = last && s[last - 1] == ']';
        if (bracket) --last;
        size_t begin = last;
        while (begin && s[begin - 1] >= '0' && s[begin - 1] <= '9') --begin;
        if (begin == last || (bracket && (!begin || s[begin - 1] != '['))) return {s, -1};
        return {s.substr(0, bracket ? begin - 1 : begin), std::stoi(s.substr(begin, last - begin))};
    }

    Context(const uint16_t *ids, size_t groups, const uint16_t *gated)
        : class_ids(ids), gated_ids(gated), profile(groups) {
        std::map<std::string,int> families;
        for (int p = 0; p < arch::NP; ++p) families.emplace(name_parts(arch::names[p]).first, 0);
        int next = 0;
        for (auto &kv : families) kv.second = next++;
        source_family.fill(-1); target_family.fill(-1);
        source_channel.fill(-1); target_channel.fill(-1);
        for (int p = 0; p < arch::NP; ++p) {
            auto parts = name_parts(arch::names[p]);
            if (coredata::srcmap[p] >= 0) {
                source_family[coredata::srcmap[p]] = families.at(parts.first);
                source_channel[coredata::srcmap[p]] = parts.second;
            }
            if (coredata::dstmap[p] >= 0) {
                target_family[coredata::dstmap[p]] = families.at(parts.first);
                target_channel[coredata::dstmap[p]] = parts.second;
            }
        }
        std::vector<unsigned char> done(groups, 0);
        for (int sideq = 0; sideq < 8; ++sideq) {
            const bool reverse = sideq >= 4;
            int q = sideq & 3;
            int xs = ((q & 1) ? -1 : 1) * (reverse ? -1 : 1);
            int ys = ((q & 2) ? -1 : 1) * (reverse ? -1 : 1);
            for (int site = 0; site < arch::W * arch::H; ++site) {
                int x = site % arch::W, y = site / arch::W;
                if (!routing::exists(x, y)) continue;
                size_t c = ids[sideq * arch::W * arch::H + site];
                if (c >= groups) throw std::runtime_error("dual150 profile class overflow");
                if (done[c]) continue;
                done[c] = 1;
                ClassProfile f;
                f.min_fee = 1000000;
                f.max_fee = -1000000;
                for (int t = 0; t < 16; ++t) {
                    auto h = routing::hop(x, y, t, reverse);
                    if (!h.valid()) continue;
                    f.valid_mask |= 1 << t;
                    const int sign = reverse ? -1 : 1;
                    const bool changed = h.x - x != sign * arch::dx[t] || h.y - y != sign * arch::dy[t];
                    if (changed)
                        f.change_mask |= 1 << t;
                    int fee = int(h.delay) - xs * (arch::gx[h.x] - arch::gx[x])
                              - ys * (arch::gy[h.y] - arch::gy[y]);
                    if (fee < -32768 || fee > 32767) throw std::runtime_error("dual150 v2 profile fee overflow");
                    f.net[t] = {{1, int16_t(changed), int16_t(fee)}};
                    f.min_fee = std::min(f.min_fee, fee);
                    f.max_fee = std::max(f.max_fee, fee);
                }
                if (!f.valid_mask) f.min_fee = f.max_fee = 0;
                profile[c] = f;
            }
        }
    }

    static int edge(int x, int y) { return std::min({x, arch::W - 1 - x, y, arch::H - 1 - y}); }
    static int region(int x) { return x < 76 ? 0 : x >= 90 ? 2 : 1; }

    // Optional runtime path: evaluate only the feature IDs used by the frozen
    // forest. Output is compact in the same order as feature_ids. In particular,
    // callers can omit core_details() entirely when no ID 60..63 is used.
    template<class Normalized>
    inline float value(int f, const Normalized &n, size_t i, int q1, int median,
                       const CoreDetails &d = CoreDetails{}) const {
        if (f == 0) return float(q1);
        if (f == 1) return float(median);
        if (f == 2) return float(q1 - median);
        if (!n.valid[i] || n.zero[i]) return f == 60 ? -1.0f : f == 63 ? 4.0f : 0.0f;
        int sp = n.sp[i], tp = n.tp[i];
        int sx = n.source_site[i] % arch::W, sy = n.source_site[i] / arch::W;
        int tx = n.target_site[i] % arch::W, ty = n.target_site[i] / arch::W;
        int dx = n.dx[i], dy = n.dy[i];
        if (f >= int(BASE_NF)) {
            if (f >= int(NF)) throw std::runtime_error("dual150 v2 feature ID");
            const int q = (dx<0)|((dy<0)<<1), offset = f-int(BASE_NF);
            const bool target = offset >= 48;
            const int local = offset % 48;
            const size_t index = (q+(target?4:0))*arch::W*arch::H
                                +(target?n.target_site[i]:n.source_site[i]);
            return float(profile[class_ids[index]].net[local/3][local%3]);
        }
        switch (f) {
            case 3: return float(sp); case 4: return float(tp); case 5: return float(sp*288+tp);
            case 6: return float(source_family[sp]); case 7: return float(target_family[tp]);
            case 8: return float(source_channel[sp]); case 9: return float(target_channel[tp]);
            case 10: return float(dx); case 11: return float(dy);
            case 12: return float(std::abs(dx)); case 13: return float(std::abs(dy));
            case 14: return float(std::abs(dx)%10); case 15: return float(std::abs(dy)%12);
            case 16: return float(std::abs(dx)/10); case 17: return float(std::abs(dy)/12);
            case 18: return float((dx<0)|((dy<0)<<1)); case 19: return float(n.geo[i]);
            case 20: return float(n.geo[i]-std::abs(arch::gx[tx]-arch::gx[sx])-std::abs(arch::gy[ty]-arch::gy[sy]));
            case 21: return float(tx-sx-dx); case 22: return float(tx-sx);
            case 23: return float(sx); case 24: return float(sy); case 25: return float(tx); case 26: return float(ty);
            case 27: return float(sx%10); case 28: return float(sy%12);
            case 29: return float(tx%10); case 30: return float(ty%12);
            case 31: return float(edge(sx,sy)); case 32: return float(edge(tx,ty));
            case 33: return float(std::min(sx,tx)); case 34: return float(std::max(sx,tx));
            case 35: return float(std::min(sy,ty)); case 36: return float(std::max(sy,ty));
            case 37: return float(sy%100); case 38: return float(ty%100);
            case 39: return float(region(sx)); case 40: return float(region(tx));
            case 41: return float(arch::gx[sx]); case 42: return float(arch::gx[tx]);
            case 43: return float(arch::gy[sy]); case 44: return float(arch::gy[ty]);
            case 57: return float(sy%50); case 58: return float(ty%50);
            case 59: return float(n.correction_valid[i] != 0);
            case 60: return float(d.slope); case 61: return float(d.margin);
            case 62: return float(d.lift); case 63: return float(d.branch);
            default: break;
        }
        if (f < 45 || f > 56) throw std::runtime_error("dual150 feature ID");
        int q = (dx<0)|((dy<0)<<1);
        size_t si = q*arch::W*arch::H+n.source_site[i], ti = (q+4)*arch::W*arch::H+n.target_site[i];
        if (f == 45) return float(class_ids[si]); if (f == 46) return float(class_ids[ti]);
        if (f == 47) return float(gated_ids[si]); if (f == 48) return float(gated_ids[ti]);
        const auto &p = profile[class_ids[(f&1) ? si : ti]];
        switch ((f-49)/2) {
            case 0: return float(p.valid_mask); case 1: return float(p.change_mask);
            case 2: return float(p.max_fee); default: return float(p.min_fee);
        }
    }

    template<class Normalized>
    inline void extract_selected(float *out, const int *feature_ids, size_t count,
                                 const Normalized &n, size_t i, int q1, int median,
                                 const CoreDetails &d = CoreDetails{}) const {
        for (size_t j = 0; j < count; ++j) out[j] = value(feature_ids[j], n, i, q1, median, d);
    }

    template<class Normalized>
    inline void extract(float *out, const Normalized &n, size_t i, int q1, int median,
                        const CoreDetails &d = CoreDetails{}) const {
        std::fill(out, out + NF, 0.0f);
        out[0] = float(q1); out[1] = float(median); out[2] = float(q1 - median);
        out[60] = -1; out[63] = 4;
        if (!n.valid[i] || n.zero[i]) return;
        int sp = n.sp[i], tp = n.tp[i];
        if (unsigned(sp) >= 208 || unsigned(tp) >= 288) throw std::runtime_error("dual150 port range");
        int sx = n.source_site[i] % arch::W, sy = n.source_site[i] / arch::W;
        int tx = n.target_site[i] % arch::W, ty = n.target_site[i] / arch::W;
        int dx = n.dx[i], dy = n.dy[i], ax = std::abs(dx), ay = std::abs(dy);
        int q = (dx < 0) | ((dy < 0) << 1);
        size_t si = q * arch::W * arch::H + n.source_site[i];
        size_t ti = (q + 4) * arch::W * arch::H + n.target_site[i];
        size_t sc = class_ids[si], tc = class_ids[ti];
        const auto &a = profile[sc]; const auto &b = profile[tc];
        const int v[BASE_NF - 3] = {
            sp, tp, sp * 288 + tp, source_family[sp], target_family[tp], source_channel[sp], target_channel[tp],
            dx, dy, ax, ay, ax % 10, ay % 12, ax / 10, ay / 12, q, n.geo[i],
            n.geo[i] - std::abs(arch::gx[tx] - arch::gx[sx]) - std::abs(arch::gy[ty] - arch::gy[sy]),
            tx - sx - dx, tx - sx, sx, sy, tx, ty, sx % 10, sy % 12, tx % 10, ty % 12,
            edge(sx,sy), edge(tx,ty), std::min(sx,tx), std::max(sx,tx), std::min(sy,ty), std::max(sy,ty),
            sy % 100, ty % 100, region(sx), region(tx), arch::gx[sx], arch::gx[tx], arch::gy[sy], arch::gy[ty],
            int(sc), int(tc), int(gated_ids[si]), int(gated_ids[ti]),
            a.valid_mask, b.valid_mask, a.change_mask, b.change_mask,
            a.max_fee, b.max_fee, a.min_fee, b.min_fee, sy % 50, ty % 50, int(n.correction_valid[i] != 0),
            d.slope, d.margin, d.lift, d.branch
        };
        for (size_t j = 3; j < BASE_NF; ++j) out[j] = float(v[j - 3]);
        for (int t = 0; t < 16; ++t) for (int k = 0; k < 3; ++k) {
            out[BASE_NF+t*3+k] = float(a.net[t][k]);
            out[BASE_NF+48+t*3+k] = float(b.net[t][k]);
        }
    }

    // Explicit diagnostic path, never called by normal extraction or runtime.
    // Checks selected-feature compatibility and recomputes each D6 profile hop.
    template<class Normalized>
    inline void audit(const float *out, const Normalized &n, size_t i, int q1, int median,
                      const CoreDetails &d = CoreDetails{}) const {
        for (size_t f=0; f<NF; ++f)
            if (out[f] != value(int(f), n, i, q1, median, d))
                throw std::runtime_error("dual150 v2 selected/extract mismatch");
        if (!n.valid[i] || n.zero[i]) return;
        const int q=(n.dx[i]<0)|((n.dy[i]<0)<<1);
        for (int side=0; side<2; ++side) {
            const int site=side?n.target_site[i]:n.source_site[i];
            const int x=site%arch::W,y=site/arch::W,sign=side?-1:1;
            const int xs=(q&1?-1:1)*sign,ys=(q&2?-1:1)*sign;
            for (int t=0; t<16; ++t) {
                const auto h=routing::hop(x,y,t,bool(side));
                int expected[3]={0,0,0};
                if (h.valid()) {
                    expected[0]=1;
                    expected[1]=(h.x-x!=sign*arch::dx[t]||h.y-y!=sign*arch::dy[t]);
                    expected[2]=int(h.delay)-xs*(arch::gx[h.x]-arch::gx[x])-ys*(arch::gy[h.y]-arch::gy[y]);
                }
                for (int k=0; k<3; ++k)
                    if (out[BASE_NF+side*48+t*3+k]!=float(expected[k]))
                        throw std::runtime_error("dual150 v2 cached/physical profile mismatch");
            }
        }
    }
};
}
