#pragma once
#include "../shared/sampling.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace coordinate_data {
constexpr unsigned SOURCE_STRATA=6*6*4;
constexpr unsigned TARGET_STRATA=4*3*4;
inline uint64_t mix_seed(uint64_t seed,uint64_t identity) {
    uint64_t z=seed+0x9e3779b97f4a7c15ULL*(identity+1);
    z=(z^(z>>30))*0xbf58476d1ce4e5b9ULL;
    z=(z^(z>>27))*0x94d049bb133111ebULL;
    return z^(z>>31);
}
template<class T> inline void shuffle(std::vector<T>& values,data_sampling::Xoshiro256StarStar& rng) {
    for(size_t n=values.size();n>1;--n)std::swap(values[n-1],values[size_t(rng.bounded(n))]);
}
inline routing::Endpoint endpoint(uint32_t site,uint16_t port) {
    return {int(site%arch::W),int(site/arch::W),int(port)};
}
inline std::vector<std::string> source_stratum_names() {
    static constexpr const char* classes[]={"interior","board_edge_2","gap_near_2","block_near_2"};
    std::vector<std::string> names;
    for(unsigned ty=0;ty<6;++ty)for(unsigned tx=0;tx<6;++tx)for(unsigned kind=0;kind<4;++kind)
        names.push_back("tile_"+std::to_string(tx)+"_"+std::to_string(ty)+"/"+classes[kind]);
    return names;
}
inline std::vector<std::string> target_stratum_names() {
    static constexpr const char* quadrants[]={"dx_nonnegative_dy_nonnegative","dx_negative_dy_nonnegative","dx_nonnegative_dy_negative","dx_negative_dy_negative"};
    static constexpr const char* distances[]={"chebyshev_1_32","chebyshev_33_128","chebyshev_129_plus"};
    static constexpr const char* terrain[]={"same_gap_no_block_bbox","different_gap_intervals","block_bbox_straddle","different_gap_and_block_bbox"};
    std::vector<std::string> names;
    for(unsigned q=0;q<4;++q)for(unsigned d=0;d<3;++d)for(unsigned t=0;t<4;++t)
        names.push_back(std::string(quadrants[q])+"/"+distances[d]+"/"+terrain[t]);
    return names;
}
struct Group {
    uint32_t target_site=0;
    std::vector<uint16_t> target_ports;
    uint64_t start_row=0,rows=0;
    uint16_t stratum=0;
};
struct Source {
    uint32_t site=0;
    uint16_t stratum=0;
    std::vector<uint16_t> source_ports;
    std::vector<Group> groups;
    std::vector<uint64_t> target_strata_population=std::vector<uint64_t>(TARGET_STRATA);
    std::vector<uint64_t> target_strata_selected=std::vector<uint64_t>(TARGET_STRATA);
};
struct Geometry {
    std::vector<uint32_t> sites;
    std::array<uint16_t,arch::W*arch::H> source_layer{};
    // These masks describe endpoint bounding boxes, not exact route crossings.
    std::array<std::array<uint8_t,arch::W>,arch::W> block_x{};
    std::array<std::array<uint8_t,arch::H>,arch::H> block_y{};
    Geometry() {
        constexpr size_t blocks=sizeof(arch::blocks)/sizeof(arch::blocks[0]);
        static_assert(blocks<=8,"endpoint block mask needs more than8bits");
        for(int a=0;a<arch::W;++a)for(int b=0;b<arch::W;++b)for(size_t i=0;i<blocks;++i) {
            const auto z=arch::blocks[i];
            if(std::min(a,b)<z.left&&std::max(a,b)>z.right)block_x[a][b]|=uint8_t(1U<<i);
        }
        for(int a=0;a<arch::H;++a)for(int b=0;b<arch::H;++b)for(size_t i=0;i<blocks;++i) {
            const auto z=arch::blocks[i];
            if(std::max(a,b)>=z.lo&&std::min(a,b)<=z.hi)block_y[a][b]|=uint8_t(1U<<i);
        }
        for(int y=0;y<arch::H;++y)for(int x=0;x<arch::W;++x)if(routing::exists(x,y)) {
            uint32_t site=uint32_t(y*arch::W+x);sites.push_back(site);
            unsigned kind=0;
            if(x<=2||x>=arch::W-3||y<=2||y>=arch::H-3)kind=1;
            bool gap=false;
            for(int d=-2;d<=2;++d) {
                int nx=x+d,ny=y+d;
                if(nx>=0&&nx<arch::W&&arch::gx[nx]!=arch::gx[x])gap=true;
                if(ny>=0&&ny<arch::H&&arch::gy[ny]!=arch::gy[y])gap=true;
            }
            if(gap)kind=2;
            for(auto b:arch::blocks) {
                if(x>=b.left-2&&x<=b.right+2&&y>=b.lo-2&&y<=b.hi+2)kind=3;
            }
            source_layer[site]=uint16_t(((y*6/arch::H)*6+x*6/arch::W)*4+kind);
        }
        if(sites.size()!=60200)throw std::runtime_error("unexpected valid SRB count");
    }
    uint16_t target_layer(uint32_t source,uint32_t target) const {
        int sx=int(source%arch::W),sy=int(source/arch::W),tx=int(target%arch::W),ty=int(target/arch::W);
        int dx=tx-sx,dy=ty-sy;
        unsigned q=unsigned(dx<0)+2*unsigned(dy<0);
        int distance=std::max(std::abs(dx),std::abs(dy));
        unsigned d=distance<=32?0:distance<=128?1:2;
        unsigned terrain=unsigned(arch::gx[sx]!=arch::gx[tx]||arch::gy[sy]!=arch::gy[ty]);
        if(block_x[sx][tx]&block_y[sy][ty])terrain|=2;
        return uint16_t((q*3+d)*4+terrain);
    }
};
inline const Geometry& geometry() { static const Geometry value;return value; }

// The plan is a coordinate/port-block diagnostic design. It deliberately
// balances nonempty geometry strata; it is not a simple uniform sample of
// all coordinate pairs. Store population and selected counts with every run.
// All random streams use stable identities, so an N-row plan is a prefix of
// a larger same-seed/same-shape plan (including a partial last rectangle).
struct Plan {
    uint64_t rows=0,total_groups=0,group_width=0;
    uint64_t seed=0;
    unsigned targets_per_source=25,source_port_count=200,target_port_count=200;
    std::vector<Source> sources;
    std::vector<uint64_t> source_strata_population=std::vector<uint64_t>(SOURCE_STRATA);
    std::vector<uint64_t> source_strata_selected=std::vector<uint64_t>(SOURCE_STRATA);
    std::vector<uint64_t> target_strata_population=std::vector<uint64_t>(TARGET_STRATA);
    std::vector<uint64_t> target_strata_selected=std::vector<uint64_t>(TARGET_STRATA);

    Plan(uint64_t requested_rows,uint64_t requested_seed,unsigned targets=25,unsigned source_ports=200,unsigned target_ports=200)
        :rows(requested_rows),seed(requested_seed),targets_per_source(targets),source_port_count(source_ports),target_port_count(target_ports) {
        if(!rows||!targets_per_source||targets_per_source>60199||!source_port_count||source_port_count>208||!target_port_count||target_port_count>288)
            throw std::invalid_argument("invalid coordinate-plan rows or shape");
        group_width=uint64_t(source_port_count)*target_port_count;
        const auto& geo=geometry();
        uint64_t source_width=group_width*targets_per_source;
        uint64_t wanted_sources=(rows-1)/source_width+1;
        if(wanted_sources>geo.sites.size())throw std::invalid_argument("requested rows exceed distinct-source coordinate-plan capacity");
        std::vector<uint16_t> canonical_source_ports,canonical_target_ports;
        for(int p=0;p<arch::NP;++p) {
            if(coredata::srcmap[p]>=0) {
                if(arch::net_to[p]>=0)throw std::runtime_error("source port is not normalization-stable");
                canonical_source_ports.push_back(uint16_t(p));
            }
            if(coredata::dstmap[p]>=0) {
                if(arch::net_from[p]>=0)throw std::runtime_error("target port is not normalization-stable");
                canonical_target_ports.push_back(uint16_t(p));
            }
        }
        if(canonical_source_ports.size()!=208||canonical_target_ports.size()!=288)throw std::runtime_error("canonical port counts changed");
        std::array<std::vector<uint32_t>,SOURCE_STRATA> source_buckets;
        for(uint32_t site:geo.sites)source_buckets[geo.source_layer[site]].push_back(site);
        std::vector<uint16_t> source_layers;
        for(unsigned layer=0;layer<SOURCE_STRATA;++layer) {
            source_strata_population[layer]=source_buckets[layer].size();
            data_sampling::Xoshiro256StarStar local(mix_seed(seed,0x10000+layer));
            shuffle(source_buckets[layer],local);
            if(!source_buckets[layer].empty())source_layers.push_back(uint16_t(layer));
        }
        data_sampling::Xoshiro256StarStar source_order_rng(mix_seed(seed,0x20000));shuffle(source_layers,source_order_rng);
        std::vector<uint32_t> source_order;source_order.reserve(geo.sites.size());
        for(size_t round=0;source_order.size()<geo.sites.size();++round)for(auto layer:source_layers) {
            if(round<source_buckets[layer].size())source_order.push_back(source_buckets[layer][round]);
        }
        sources.reserve(size_t(wanted_sources));
        uint64_t next_row=0;
        for(size_t source_index=0;source_index<wanted_sources;++source_index) {
            Source source;source.site=source_order[source_index];source.stratum=geo.source_layer[source.site];
            ++source_strata_selected[source.stratum];
            source.source_ports=canonical_source_ports;
            data_sampling::Xoshiro256StarStar ports_rng(mix_seed(seed,0x100000000ULL+source.site));
            shuffle(source.source_ports,ports_rng);source.source_ports.resize(source_port_count);
            std::array<std::vector<uint32_t>,TARGET_STRATA> buckets;
            for(uint32_t site:geo.sites)if(site!=source.site)buckets[geo.target_layer(source.site,site)].push_back(site);
            for(unsigned layer=0;layer<TARGET_STRATA;++layer) {
                source.target_strata_population[layer]=buckets[layer].size();
                target_strata_population[layer]+=buckets[layer].size();
            }
            data_sampling::Xoshiro256StarStar target_rng(mix_seed(seed,0x200000000ULL+source.site));
            std::vector<uint16_t> base_layers;
            std::array<std::vector<uint16_t>,12> terrain_orders;
            std::array<size_t,12> terrain_cursor{};
            for(unsigned base=0;base<12;++base) {
                for(unsigned terrain=0;terrain<4;++terrain)if(!buckets[base*4+terrain].empty())terrain_orders[base].push_back(uint16_t(base*4+terrain));
                if(!terrain_orders[base].empty()){shuffle(terrain_orders[base],target_rng);base_layers.push_back(uint16_t(base));}
            }
            shuffle(base_layers,target_rng);
            const uint64_t needed_groups=std::min<uint64_t>(targets_per_source,(rows-next_row-1)/group_width+1);
            source.groups.reserve(size_t(needed_groups));
            size_t base_cursor=0;
            while(source.groups.size()<needed_groups) {
                if(base_layers.empty())throw std::runtime_error("target strata unexpectedly exhausted");
                unsigned base=base_layers[base_cursor%base_layers.size()];++base_cursor;
                auto& terrain=terrain_orders[base];
                uint16_t selected=terrain[terrain_cursor[base]%terrain.size()];++terrain_cursor[base];
                auto& bucket=buckets[selected];
                if(bucket.empty()) {
                    terrain.erase(std::find(terrain.begin(),terrain.end(),selected));
                    if(terrain.empty())base_layers.erase(std::find(base_layers.begin(),base_layers.end(),base));
                    continue;
                }
                size_t chosen=size_t(target_rng.bounded(bucket.size()));
                Group group;group.target_site=bucket[chosen];group.stratum=selected;
                bucket[chosen]=bucket.back();bucket.pop_back();
                group.target_ports=canonical_target_ports;
                data_sampling::Xoshiro256StarStar target_ports_rng(mix_seed(seed,0x300000000ULL+uint64_t(source.site)*66000+group.target_site));
                shuffle(group.target_ports,target_ports_rng);group.target_ports.resize(target_port_count);
                group.start_row=next_row;group.rows=std::min(group_width,rows-next_row);
                next_row+=group.rows;++total_groups;
                ++source.target_strata_selected[selected];++target_strata_selected[selected];
                source.groups.push_back(std::move(group));
            }
            sources.push_back(std::move(source));
        }
        if(next_row!=rows)throw std::runtime_error("coordinate-plan row accounting failed");
    }
    data_sampling::Pair query_at(uint64_t row) const {
        if(row>=rows)throw std::out_of_range("query row outside coordinate plan");
        uint64_t group_number=row/group_width;
        const auto& source=sources.at(size_t(group_number/targets_per_source));
        const auto& group=source.groups.at(size_t(group_number%targets_per_source));
        uint64_t offset=row-group.start_row;
        auto from=endpoint(source.site,source.source_ports.at(size_t(offset/target_port_count)));
        auto to=endpoint(group.target_site,group.target_ports.at(size_t(offset%target_port_count)));
        return {from,to,data_sampling::pair_key(from,to)};
    }
};
}
