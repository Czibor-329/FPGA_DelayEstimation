#pragma once
#include "../../architecture/topology.hpp"
#include "../../architecture/core_data.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <memory>
#include <stdexcept>
#include <unordered_map>
#include <utility>
#include <vector>
#if defined(_MSC_VER)
#include <intrin.h>
#endif

namespace coordinate_data {
struct Target { int site,port; };
constexpr bool canonical_roles_need_no_net_normalization() {
    int sources=0,targets=0;
    for(int p=0;p<arch::NP;++p) {
        if(coredata::srcmap[p]>=0) {++sources;if(arch::net_to[p]>=0)return false;}
        if(coredata::dstmap[p]>=0) {++targets;if(arch::net_from[p]>=0)return false;}
    }
    return sources==208&&targets==288;
}
static_assert(canonical_roles_need_no_net_normalization(),
    "Canonical sampling must preserve the selected SRB coordinates with zero endpoint extra");

// This is the same exact physical compression used by FastExact: an input
// state traverses a local Arc and then its real physical Net; an answer ends
// after a local Arc. All site-dependent crossings and tolls remain in hops.
struct SharedGraph {
    static constexpr int INPUT_STATES=208,INF=1000000000;
    struct Edge { uint16_t next_input,type; int cost; };
    struct Move { int base=-1,cost=0; };
    std::array<int,arch::NP> input{};
    std::vector<int> ports,edge_offset;
    std::vector<Edge> edges;
    std::vector<Move> hops;
    uint64_t valid_hops=0;
    int state_count=arch::W*arch::H*INPUT_STATES;

    SharedGraph() {
        input.fill(-1);
        for(int p=0;p<arch::NP;++p) if(arch::offset[p+1]>arch::offset[p]) {
            input[p]=int(ports.size());ports.push_back(p);
        }
        if(ports.size()!=INPUT_STATES) throw std::runtime_error("unexpected canonical input count");
        edge_offset.resize(INPUT_STATES+1);
        for(int ip=0;ip<INPUT_STATES;++ip) {
            int port=ports[ip];edge_offset[ip]=int(edges.size());
            for(int a=arch::offset[port];a<arch::offset[port+1];++a) {
                const auto arc=arch::edges[a];
                int type=arch::net_type[arc.to];if(type<0)continue;
                int next=input[arch::net_to[arc.to]];
                if(next<0)throw std::runtime_error("Net arrives outside canonical input states");
                bool duplicate=false;
                for(int k=edge_offset[ip];k<int(edges.size());++k) {
                    if(edges[k].next_input==next&&edges[k].type==type) {
                        edges[k].cost=std::min(edges[k].cost,int(arc.delay));duplicate=true;break;
                    }
                }
                if(!duplicate)edges.push_back({uint16_t(next),uint16_t(type),int(arc.delay)});
            }
        }
        edge_offset[INPUT_STATES]=int(edges.size());
        hops.resize(size_t(arch::W)*arch::H*arch::NT);
        for(int y=0;y<arch::H;++y)for(int x=0;x<arch::W;++x)if(routing::exists(x,y)) {
            for(int type=0;type<arch::NT;++type) {
                auto h=routing::hop(x,y,type);if(!h.valid())continue;
                auto& move=hops[(size_t(y)*arch::W+x)*arch::NT+type];
                move.base=(h.y*arch::W+h.x)*INPUT_STATES;move.cost=h.delay;++valid_hops;
            }
        }
    }
    uint64_t bytes() const noexcept {
        return sizeof(*this)+ports.capacity()*sizeof(int)+edge_offset.capacity()*sizeof(int)
            +edges.capacity()*sizeof(Edge)+hops.capacity()*sizeof(Move);
    }
};

// Monotone uint32 distances, uint32 node IDs. No distance quantization or
// shortened horizon: keys are the original exact nonnegative path costs.
class IntegerRadixQueue {
    std::array<std::vector<uint64_t>,33> buckets_;
    uint32_t last_=0;
    uint64_t count_=0;
    static unsigned bit_width(uint32_t value) {
        if(!value)return 0;
#if defined(_MSC_VER)
        unsigned long index;_BitScanReverse(&index,value);return unsigned(index)+1;
#else
        return 32U-unsigned(__builtin_clz(value));
#endif
    }
public:
    void clear() { for(auto&bucket:buckets_)bucket.clear();last_=0;count_=0; }
    bool empty() const { return count_==0; }
    void push(uint32_t distance,uint32_t id) {
        if(distance<last_)throw std::runtime_error("non-monotone Dijkstra queue insertion");
        buckets_[bit_width(distance^last_)].push_back((uint64_t(distance)<<32)|id);++count_;
    }
    std::pair<uint32_t,uint32_t> pop() {
        if(!count_)throw std::runtime_error("empty radix queue");
        if(buckets_[0].empty()) {
            unsigned b=1;while(buckets_[b].empty())++b;
            uint32_t next=(std::numeric_limits<uint32_t>::max)();
            for(uint64_t item:buckets_[b])next=std::min(next,uint32_t(item>>32));
            last_=next;
            for(uint64_t item:buckets_[b]) {
                unsigned destination=bit_width(uint32_t(item>>32)^last_);
                // Every redistributed key belongs below the original bucket.
                if(destination>=b)throw std::runtime_error("radix redistribution invariant failed");
                buckets_[destination].push_back(item);
            }
            buckets_[b].clear();
        }
        uint64_t result=buckets_[0].back();buckets_[0].pop_back();--count_;
        return {uint32_t(result>>32),uint32_t(result)};
    }
    uint64_t bytes() const noexcept {
        uint64_t result=sizeof(*this);
        for(const auto&bucket:buckets_)result+=bucket.capacity()*sizeof(uint64_t);
        return result;
    }
};

class FieldSolver {
    std::shared_ptr<const SharedGraph> graph_;
    std::vector<uint32_t> distance_;
    IntegerRadixQueue queue_;
public:
    uint64_t expanded=0;
    explicit FieldSolver(std::shared_ptr<const SharedGraph> graph):graph_(std::move(graph)) {
        if(!graph_)throw std::invalid_argument("missing exact physical graph");
        distance_.resize(graph_->state_count);
    }
    uint64_t scratch_bytes() const noexcept {
        // Per-call goal maps/vectors (at most requested targets) are additional;
        // the large state-distance array and retained queue are counted here.
        return sizeof(*this)+distance_.capacity()*sizeof(uint32_t)+queue_.bytes();
    }
    std::vector<int> solve(int source_site,int source_port,const std::vector<Target>& targets) {
        expanded=0;
        if(source_site<0||source_site>=arch::W*arch::H||
           !routing::exists(source_site%arch::W,source_site/arch::W)||
           unsigned(source_port)>=arch::NP||coredata::srcmap[source_port]<0||graph_->input[source_port]<0)
            throw std::invalid_argument("field source is not a canonical legal endpoint");
        if(targets.empty())return {};
        if(targets.size()>uint64_t((std::numeric_limits<uint32_t>::max)())-graph_->state_count)
            throw std::length_error("too many terminal goals");

        std::vector<int> site_slot(arch::W*arch::H,-1),aliases(targets.size());
        std::vector<std::array<int,arch::NP>> goal_lookup;
        std::vector<Target> unique;
        unique.reserve(targets.size());
        for(size_t i=0;i<targets.size();++i) {
            const auto target=targets[i];
            if(target.site<0||target.site>=arch::W*arch::H||
               !routing::exists(target.site%arch::W,target.site/arch::W)||
               unsigned(target.port)>=arch::NP||coredata::dstmap[target.port]<0)
                throw std::invalid_argument("field target is not a canonical legal endpoint");
            int slot=site_slot[target.site];
            if(slot<0) {
                slot=int(goal_lookup.size());site_slot[target.site]=slot;
                goal_lookup.emplace_back();goal_lookup.back().fill(-1);
            }
            int&index=goal_lookup[slot][target.port];
            if(index<0){index=int(unique.size());unique.push_back(target);}
            aliases[i]=index;
        }
        std::vector<uint32_t> terminal_distance(unique.size(),SharedGraph::INF);
        std::vector<uint8_t> settled(unique.size(),0);
        std::fill(distance_.begin(),distance_.end(),uint32_t(SharedGraph::INF));queue_.clear();
        const uint32_t source=uint32_t(source_site*SharedGraph::INPUT_STATES+graph_->input[source_port]);
        distance_[source]=0;queue_.push(0,source);
        // General identity support; canonical role sets are normally disjoint.
        int source_slot=site_slot[source_site];
        if(source_slot>=0&&goal_lookup[source_slot][source_port]>=0) {
            int goal=goal_lookup[source_slot][source_port];terminal_distance[goal]=0;
            queue_.push(0,uint32_t(graph_->state_count+goal));
        }
        size_t remaining=unique.size();
        while(!queue_.empty()&&remaining) {
            auto [value,id]=queue_.pop();
            if(id>=uint32_t(graph_->state_count)) {
                size_t goal=id-graph_->state_count;
                if(settled[goal]||terminal_distance[goal]!=value)continue;
                // Only removing the terminal from the global Dijkstra queue
                // certifies its answer; first discovery never finalizes it.
                settled[goal]=1;--remaining;continue;
            }
            if(distance_[id]!=value)continue;
            ++expanded;
            int site=int(id)/SharedGraph::INPUT_STATES;
            int ip=int(id)-site*SharedGraph::INPUT_STATES;
            int slot=site_slot[site];
            if(slot>=0) {
                int port=graph_->ports[ip];
                for(int a=arch::offset[port];a<arch::offset[port+1];++a) {
                    const auto arc=arch::edges[a];int goal=goal_lookup[slot][arc.to];
                    if(goal<0||settled[goal])continue;
                    uint32_t candidate=value+arc.delay;
                    if(candidate<terminal_distance[goal]) {
                        terminal_distance[goal]=candidate;
                        queue_.push(candidate,uint32_t(graph_->state_count+goal));
                    }
                }
            }
            for(int e=graph_->edge_offset[ip];e<graph_->edge_offset[ip+1];++e) {
                const auto edge=graph_->edges[e];
                const auto move=graph_->hops[size_t(site)*arch::NT+edge.type];if(move.base<0)continue;
                uint32_t candidate=value+uint32_t(edge.cost+move.cost);
                uint32_t next=uint32_t(move.base+edge.next_input);
                if(candidate<distance_[next]) {
                    distance_[next]=candidate;queue_.push(candidate,next);
                }
            }
        }
        std::vector<int> answer(targets.size(),-1);
        for(size_t i=0;i<answer.size();++i) {
            size_t goal=aliases[i];if(settled[goal])answer[i]=int(terminal_distance[goal]);
        }
        return answer;
    }
};
}
