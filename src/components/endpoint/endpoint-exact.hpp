#pragma once
// Research model distilled only from architecture-generated endpoint estimates.
// No golden/validation labels are accepted by this interface.
#include "endpoint_candidates.hpp"
#include "sprint_site_classes.hpp"
#include <map>
#include <vector>
#include <fstream>
#include <random>

namespace endpoint_distill {
class Features {
    static constexpr size_t SITES = arch::W * arch::H;
    std::vector<uint16_t> ids = std::vector<uint16_t>(8 * SITES + 1);
public:
    const uint16_t *class_ids() const { return ids.data(); }
    size_t groups = 0;
    int buckets = 1;
    std::vector<routing::Endpoint> sites;
    Features(bool distance_buckets = false) : buckets(distance_buckets ? 4 : 1) {
        using Key = std::array<int16_t, 48>;
        for (int y = 0; y < arch::H; ++y) for (int x = 0; x < arch::W; ++x)
            if (routing::exists(x, y)) sites.push_back({x, y, 0});
        static_assert(arch::W==120 && arch::H==550,"frozen site classes require current architecture");
        groups=5532;
        for(size_t i=0;i<8*arch::H;++i){
            std::copy_n(sprint_site_classes::data[sprint_site_classes::rows[i]],arch::W,ids.data()+i*arch::W);
        }
    }
    int bucket(int dx, int dy) const {
        return buckets == 1 ? 0 : int(std::abs(dx) < 10) | (int(std::abs(dy) < 12) << 1);
    }
    size_t index(routing::Endpoint e, int port, int q, bool reverse, int bucket = 0) const {
        return site_index(e.y * arch::W + e.x, port, q, reverse, bucket);
    }
    size_t site_index(int site, int port, int q, bool reverse, int bucket = 0) const {
        return (size_t(ids[(int(reverse) * 4 + q) * SITES + site]) * 288 + port) * buckets + bucket;
    }
    static bool eligible(routing::Endpoint s, routing::Endpoint t, const packed_geometry::Result &g, bool extended = false) {
        return (extended || (std::abs(g.dx) >= 10 && std::abs(g.dy) >= 12)) && g.dx == t.x - s.x
            && !(s.x >= 76 && s.x < 90 && t.x >= 76 && t.x < 90);
    }
};
struct Bin {
    uint32_t count = 0, sum = 0;
    std::array<uint32_t, 129> hist{};
    void add(int delta) {
        delta = std::clamp(delta, 0, 128);
        ++count; sum += delta;
        ++hist[delta];
    }
    uint8_t value(bool median) const {
        if (count < 8) return 0;
        if (!median) return uint8_t((sum + count / 2) / count);
        uint32_t total = 0;
        for (int j = 0; j < 129; ++j) { total += hist[j]; if (total * 2 >= count) return uint8_t(j); }
        throw std::runtime_error("histogram count mismatch");
    }
};
template<class Physical, class Uniform>
void train(const std::string &directory, uint64_t samples, const Features &features,
           const std::array<int, 208> &inputs, const std::array<int, 288> &outputs,
           Physical &physical, Uniform &uniform, int depth = 1) {
    std::vector<Bin> bins(features.groups * 288 * features.buckets);
    std::mt19937_64 rng(0x86249ef145ac73ULL);
    packed_geometry::Tables geometry;
    endpoint_candidates::Stats stats;
    auto child = [&](routing::Endpoint s, routing::Endpoint t) {
        int base = physical(s, t);
        return depth == 1 ? base : endpoint_candidates::solve(s, t, 0, base, 4,
            inputs, geometry, physical, uniform, stats, 1);
    };
    uint64_t accepted = 0;
    for (uint64_t i = 0; i < samples; ++i) {
        auto s = features.sites[rng() % features.sites.size()];
        auto t = features.sites[rng() % features.sites.size()];
        int sp = rng() % 208, tp = rng() % 288;
        s.p = inputs[sp]; t.p = outputs[tp];
        auto g = geometry.get(s.x, s.y, t.x, t.y, 0);
        if (!Features::eligible(s, t, g, features.buckets > 1)) continue;
        int base = physical(s, t);
        endpoint_candidates::EndpointValues v;
        endpoint_candidates::solve(s, t, 0, base, 4, inputs, geometry, child, uniform, stats, 1, &v);
        int q = (g.dx < 0) | ((g.dy < 0) << 1);
        int bucket = features.bucket(g.dx, g.dy);
        bins[features.index(s, sp, q, false, bucket)].add(v.first - base);
        bins[features.index(t, tp, q, true, bucket)].add(v.last - base);
        ++accepted;
        if (i % 1000000 == 0) std::cerr << "distill attempted=" << i << " accepted=" << accepted << '\n';
    }
    for (int median = 0; median < 2; ++median) {
        std::ofstream f(directory + (median ? "/endpoint-median.bin" : "/endpoint-mean.bin"), std::ios::binary);
        if (!f) throw std::runtime_error("cannot open distillation output");
        for (const auto &bin : bins) { uint8_t x = bin.value(median); f.write((char *)&x, 1); }
        if (!f) throw std::runtime_error("distillation write error");
    }
    size_t populated = 0, nonzero = 0;
    for (const auto &bin : bins) { populated += bin.count >= 8; nonzero += bin.value(true) > 0; }
    std::cerr << "distill samples=" << samples << " accepted=" << accepted << " groups=" << features.groups
              << " populated=" << populated << " median_nonzero=" << nonzero << '\n';
}
}

namespace v7_endpoint {
inline std::vector<uint8_t> load(const std::string &path, size_t count) {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input || input.tellg() != std::streamoff(count))
        throw std::runtime_error("missing or incorrectly sized endpoint correction: " + path);
    input.seekg(0);
    std::vector<uint8_t> result(count);
    if (!input.read(reinterpret_cast<char *>(result.data()), count))
        throw std::runtime_error("short endpoint correction: " + path);
    return result;
}
}
