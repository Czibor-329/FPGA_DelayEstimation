#pragma once
#include "fast_oracle.hpp"
#include <cstdint>
#include <utility>

// Exact physical-graph A*.  The torus is only an admissible lower bound;
// a label is returned after the complete finite-graph optimality test.
struct FastExact {
    static constexpr int INF = 1000000000;
    static constexpr int INPUT_STATES = 208;

    struct NetEdge {
        uint16_t next_input;
        uint16_t type;
        int cost;
    };
    struct Move {
        int base = -1;
        int16_t x = -1, y = -1;
        uint16_t cost = 0;
    };
    struct Node {
        int f, g, id;
        bool operator<(const Node& other) const {
            return f != other.f ? f > other.f : g < other.g;
        }
    };

    // A shared instance must be completely prewarmed by its owner before any
    // concurrent solves start.  All mutable search storage stays per solver.
    std::shared_ptr<PhysicalTorus> torus_owner;
    PhysicalTorus& torus;
    uint64_t expanded = 0;
    std::array<int, arch::NP> input{};
    std::array<bool, arch::NP> transit_target{};
    std::vector<int> ports;
    std::vector<int> edge_offset;
    std::vector<NetEdge> edges;
    std::vector<int> terminal;
    std::vector<Move> hops;
    // High 32 bits identify the query; low 32 bits hold its best accepted g.
    // Every stored g is nonnegative and < INF.  This is a lossless layout,
    // with no smaller distance cap or change to the search/pruning rules.
    std::vector<uint64_t> visits;
    std::vector<Node> queue;
    std::vector<int> target_terminal;
    std::vector<int> transit_state;
    uint32_t stamp = 0;
    int ns = 0, tx = 0, ty = 0;
    std::array<int, arch::W> x_residue{}, x_linear{}, x_gap{};
    std::array<int, arch::H> y_residue{}, y_linear{}, y_gap{};
    const std::array<int, 4>* lower_packed = nullptr;

    explicit FastExact(std::shared_ptr<PhysicalTorus> shared_torus = {})
        : torus_owner(shared_torus ? std::move(shared_torus) : std::make_shared<PhysicalTorus>()),
          torus(*torus_owner) {
        input.fill(-1);
        for (int p = 0; p < arch::NP; ++p) {
            if (arch::offset[p + 1] > arch::offset[p]) {
                input[p] = int(ports.size());
                ports.push_back(p);
            }
        }
        ns = int(ports.size());
        if (ns != INPUT_STATES) throw std::runtime_error("unexpected input state count for the frozen architecture");
        terminal.assign(size_t(ns) * arch::NP, INF);
        edge_offset.resize(ns + 1);
        target_terminal.resize(ns);
        transit_state.resize(ns);
        for (int ip = 0; ip < ns; ++ip) {
            const int p = ports[ip];
            transit_state[ip] = torus.transit[p];
            edge_offset[ip] = int(edges.size());
            for (int i = arch::offset[p]; i < arch::offset[p + 1]; ++i) {
                const auto a = arch::edges[i];
                int& local = terminal[size_t(ip) * arch::NP + a.to];
                local = std::min(local, int(a.delay));
                if (torus.transit[p] >= 0) transit_target[a.to] = true;
                const int type = arch::net_type[a.to];
                if (type < 0) continue;
                const int next = input[arch::net_to[a.to]];
                if (next < 0) throw std::runtime_error("net arrives at a state without outgoing arcs");
                // Same input, same net type and same arrival port have exactly
                // the same physical hop.  Parallel arcs may keep their minimum.
                bool duplicate = false;
                for (int j = edge_offset[ip]; j < int(edges.size()); ++j) {
                    if (edges[j].next_input == next && edges[j].type == type) {
                        edges[j].cost = std::min(edges[j].cost, int(a.delay));
                        duplicate = true;
                        break;
                    }
                }
                if (!duplicate) edges.push_back({uint16_t(next), uint16_t(type), int(a.delay)});
            }
        }
        edge_offset[ns] = int(edges.size());

        const size_t states = size_t(arch::W) * arch::H * ns;
        visits.resize(states);
        hops.resize(size_t(arch::W) * arch::H * arch::NT);
        queue.reserve(8192);
        uint64_t audited = 0, jumps = 0;
        for (int y = 0; y < arch::H; ++y) {
            for (int x = 0; x < arch::W; ++x) {
                if (!exists(x, y)) continue;
                for (int type = 0; type < arch::NT; ++type) {
                    const auto h = hop(x, y, type);
                    if (!h.valid()) continue;
                    const int ex = h.x - x - arch::dx[type];
                    const int ey = h.y - y - arch::dy[type];
                    if (ey != 0 || (ex != 0 && (std::abs(ex) != 14 || arch::dy[type] != 0 || ex * arch::dx[type] <= 0)))
                        throw std::runtime_error("physical hop is absent from relaxed graph");
                    const int gaps = std::abs(arch::gx[h.x] - arch::gx[x]) + std::abs(arch::gy[h.y] - arch::gy[y]);
                    if (h.delay != gaps + (ex != 0 ? 292 : 0))
                        throw std::runtime_error("physical hop toll is not decomposed exactly");
                    auto& m = hops[(size_t(y) * arch::W + x) * arch::NT + type];
                    m.base = (h.y * arch::W + h.x) * ns;
                    m.x = h.x;
                    m.y = h.y;
                    m.cost = h.delay;
                    ++audited;
                    jumps += ex != 0;
                }
            }
        }
        std::cerr << "fast physical hop audit valid=" << audited << " block_jumps=" << jumps
                  << " all_displacements_and_tolls_match=1 states=" << states << " net_edges=" << edges.size() << '\n';
    }

    // Allocated per-solver storage only; the shared torus and allocator
    // overhead are excluded.  The heap capacity can grow during a solve.
    uint64_t scratch_bytes() const noexcept {
        return uint64_t(sizeof(*this))
            + uint64_t(ports.capacity()) * sizeof(int)
            + uint64_t(edge_offset.capacity()) * sizeof(int)
            + uint64_t(edges.capacity()) * sizeof(NetEdge)
            + uint64_t(terminal.capacity()) * sizeof(int)
            + uint64_t(hops.capacity()) * sizeof(Move)
            + uint64_t(visits.capacity()) * sizeof(uint64_t)
            + uint64_t(queue.capacity()) * sizeof(Node)
            + uint64_t(target_terminal.capacity()) * sizeof(int)
            + uint64_t(transit_state.capacity()) * sizeof(int);
    }

    int heuristic(int /*id*/, int x, int y, int ip) const {
        int bound = 0;
        const int state = transit_state[ip];
        if (state >= 0) {
            const int k = x_residue[x] + y_residue[y] + state;
            const int a = x_linear[x], b = y_linear[y];
            const auto& values = lower_packed[k];
            bound = std::max(bound, -a - b + values[0] - torus.potential[0][state]);
            bound = std::max(bound,  a - b + values[1] - torus.potential[1][state]);
            bound = std::max(bound, -a + b + values[2] - torus.potential[2][state]);
            bound = std::max(bound,  a + b + values[3] - torus.potential[3][state]);
        }
        return (bound + 59) / 60 + x_gap[x] + y_gap[y];
    }

    void push(Node n) {
        queue.push_back(n);
        std::push_heap(queue.begin(), queue.end());
    }

    int solve(Endpoint s, Endpoint t) {
        expanded = 0;
        if (unsigned(s.p) >= arch::NP || unsigned(t.p) >= arch::NP || !exists(s.x, s.y) || !exists(t.x, t.y)) return -1;
        if (const int direct = terminal_delay(s, t); direct >= 0) return direct;
        int extra = 0;
        if (!normalize(s, t, extra) || input[s.p] < 0) return -1;
        const int source_input = input[s.p];
        // Non-transit states have no incoming physical net, so if the target
        // has no incoming transit arc only the source's local arc can reach it.
        if (!transit_target[t.p]) {
            const int direct = terminal[size_t(source_input) * arch::NP + t.p];
            return s.x == t.x && s.y == t.y && direct < INF ? direct + extra : -1;
        }

        if (++stamp == 0) {
            std::fill(visits.begin(), visits.end(), uint64_t(0));
            stamp = 1;
        }
        const uint64_t epoch = uint64_t(stamp) << 32;
        tx = t.x;
        ty = t.y;
        const auto& table = torus.lower_for(t.p);
        lower_packed = table.packed.data();
        for (int x = 0; x < arch::W; ++x) {
            x_residue[x] = PhysicalTorus::mod(x - tx, PhysicalTorus::TX) * PhysicalTorus::NS;
            x_linear[x] = 750 * (tx - x);
            x_gap[x] = std::abs(arch::gx[x] - arch::gx[tx]);
        }
        for (int y = 0; y < arch::H; ++y) {
            y_residue[y] = PhysicalTorus::mod(y - ty, PhysicalTorus::TY) * PhysicalTorus::TX * PhysicalTorus::NS;
            y_linear[y] = 625 * (ty - y);
            y_gap[y] = std::abs(arch::gy[y] - arch::gy[ty]);
        }
        for (int ip = 0; ip < ns; ++ip) target_terminal[ip] = terminal[size_t(ip) * arch::NP + t.p];
        queue.clear();
        const int sid = (s.y * arch::W + s.x) * ns + source_input;
        visits[sid] = epoch;
        push({heuristic(sid, s.x, s.y, source_input), 0, sid});
        int answer = INF;
        const int target_site = ty * arch::W + tx;
        while (!queue.empty()) {
            std::pop_heap(queue.begin(), queue.end());
            const Node n = queue.back();
            queue.pop_back();
            if (n.f >= answer) break;
            const uint64_t visit = visits[n.id];
            if (uint32_t(visit >> 32) != stamp || uint32_t(visit) != uint32_t(n.g)) continue;
            const int site = n.id / INPUT_STATES;
            const int ip = n.id - site * INPUT_STATES;
            ++expanded;
            if (site == target_site && target_terminal[ip] < INF) answer = std::min(answer, n.g + target_terminal[ip]);
            for (int i = edge_offset[ip]; i < edge_offset[ip + 1]; ++i) {
                const auto e = edges[i];
                const auto& m = hops[size_t(site) * arch::NT + e.type];
                if (m.base < 0) continue;
                const int g = n.g + e.cost + m.cost;
                if (g >= answer) continue;
                const int id = m.base + e.next_input;
                // Most repeated arrivals lose on g, before any lower-bound
                // table access.  Reopen improved states without assuming the
                // source-only zero-uniform heuristic is consistent.
                const uint64_t previous = visits[id];
                if (uint32_t(previous >> 32) == stamp && uint32_t(g) >= uint32_t(previous)) continue;
                const int f = g + heuristic(id, m.x, m.y, e.next_input);
                if (f >= answer) continue;
                // Preserve the original write point: a candidate rejected on
                // f must not suppress another arrival to this same state.
                visits[id] = epoch | uint32_t(g);
                push({f, g, id});
            }
        }
        return answer < INF ? answer + extra : -1;
    }
};
