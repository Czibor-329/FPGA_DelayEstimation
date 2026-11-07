#pragma once
#include "../shared/sampling.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <vector>

namespace mechanism_data {
inline uint64_t mix_seed(uint64_t seed,uint64_t identity) {
    uint64_t z=seed+0x9e3779b97f4a7c15ULL*(identity+1);
    z=(z^(z>>30))*0xbf58476d1ce4e5b9ULL;
    z=(z^(z>>27))*0x94d049bb133111ebULL;
    return z^(z>>31);
}
template<class T> inline void shuffle(std::vector<T>& values,data_sampling::Xoshiro256StarStar& rng) {
    for(size_t n=values.size();n>1;--n)std::swap(values[n-1],values[size_t(rng.bounded(n))]);
}
inline uint32_t site(int x,int y) { return uint32_t(y*arch::W+x); }
inline routing::Endpoint endpoint(uint32_t value,uint16_t port) {return {int(value%arch::W),int(value/arch::W),int(port)};}
inline uint64_t coordinate_key(uint32_t from,uint32_t to) {return uint64_t(from)*(arch::W*arch::H)+to;}
inline uint64_t shape_key(int dx,int dy) {return uint64_t(uint32_t(dx))<<32|uint32_t(dy);}
// A directed shape always receives the same split, independently of seed,
// position, family kind, selected roles, predictions and labels.
inline std::string shape_split(int dx,int dy) {
    auto value=mix_seed(0x52444544415f5635ULL,shape_key(dx,dy))%10;
    return value<6?"TRAIN":value<8?"CAL":"DEV";
}
inline bool ordinary_site(int x,int y) {
    if(!routing::exists(x,y)||x<3||y<3||x>=arch::W-3||y>=arch::H-3)return false;
    // No fee transition in the +/-2 coordinate neighborhood. This is an
    // explicit endpoint condition, not a route-clearance certificate.
    for(int d=-2;d<=2;++d)if(arch::gx[x+d]!=arch::gx[x]||arch::gy[y+d]!=arch::gy[y])return false;
    for(auto b:arch::blocks)if(x>=b.left-3&&x<=b.right+3&&y>=b.lo-3&&y<=b.hi+3)return false;
    return true;
}
struct Placement {uint32_t source_site=0,target_site=0;int scan_offset=0;};
struct Family {
    uint64_t id=0;
    std::string kind,split,scan_axis="none";
    int dx=0,dy=0,boundary=-1,block_index=-1;
    std::vector<uint16_t> source_ports,target_ports;
    std::vector<Placement> placements;
};

// Frozen label-independent v6 profile. Order is 50 near, 30 mid, 20 far
// directed shapes. Five consecutive families use one identical shape.
// Four signs retain direction; pure axes are distinct directed shapes.
inline const std::array<std::array<int,2>,100>& profile_shapes() {
    static const auto shapes=[] {
        std::array<std::array<int,2>,100> result{};size_t next=0;
        auto quadrant=[&](int dx,int dy) {
            for(int sx:{1,-1})for(int sy:{1,-1})result.at(next++)={sx*dx,sy*dy};
        };
        auto axis=[&](int dx,int dy){result.at(next++)={dx,dy};result.at(next++)={-dx,-dy};};
        constexpr std::array<std::array<int,2>,10> near_shapes={{{1,1},{2,4},{4,2},{4,12},{8,4},{8,16},{12,8},{16,24},{24,16},{32,32}}};
        for(auto s:near_shapes)quadrant(s[0],s[1]);
        axis(1,0);axis(4,0);axis(12,0);axis(0,4);axis(0,24);
        if(next!=50)throw std::logic_error("invalid near shape quota");
        constexpr std::array<std::array<int,2>,6> mid={{{8,33},{16,64},{24,96},{32,128},{48,48},{64,96}}};
        for(auto s:mid)quadrant(s[0],s[1]);
        axis(64,0);axis(0,64);axis(0,96);
        if(next!=80)throw std::logic_error("invalid mid shape quota");
        constexpr std::array<std::array<int,2>,4> far_shapes={{{8,129},{24,160},{48,256},{64,320}}};
        for(auto s:far_shapes)quadrant(s[0],s[1]);
        axis(0,192);axis(0,384);
        if(next!=100)throw std::logic_error("invalid far shape quota");
        return result;
    }();
    return shapes;
}
inline unsigned distance_band(int dx,int dy) {
    int d=std::max(std::abs(dx),std::abs(dy));return d<=32?0:d<=128?1:2;
}

// These are deliberately selected mechanism contrasts, not a uniform sample
// of queries. Endpoint geometry does not certify the selected shortest path
// crosses/avoids a gap or block, nor that an ordinary control is predicted well.
struct Plan {
    std::vector<Family> families;
    uint64_t rows=0,family_width=0,group_width=0,seed=0;
    unsigned source_port_count=100,target_port_count=250,sister_count=8;

    Plan(uint64_t count=500,uint64_t selected_seed=2026110306000ULL,unsigned source_ports=100,unsigned target_ports=250,unsigned sisters=8)
      :seed(selected_seed),source_port_count(source_ports),target_port_count(target_ports),sister_count(sisters) {
        if(!count||count>500||!source_ports||source_ports>208||!target_ports||target_ports>288||sisters<2||sisters>16)
            throw std::invalid_argument("mechanism v6 plan requires families1..500,sourceports1..208,targetports1..288,sisters2..16");
        group_width=uint64_t(source_ports)*target_ports;family_width=group_width*sisters;rows=count*family_width;
        std::vector<uint16_t> canonical_source,canonical_target;
        for(int p=0;p<arch::NP;++p) {
            if(coredata::srcmap[p]>=0){if(arch::net_to[p]>=0)throw std::runtime_error("source normalization changed");canonical_source.push_back(uint16_t(p));}
            if(coredata::dstmap[p]>=0){if(arch::net_from[p]>=0)throw std::runtime_error("target normalization changed");canonical_target.push_back(uint16_t(p));}
        }
        if(canonical_source.size()!=208||canonical_target.size()!=288)throw std::runtime_error("canonical role counts changed");
        std::vector<int> xgaps,ygaps;
        for(int x=1;x<arch::W;++x)if(arch::gx[x]!=arch::gx[x-1])xgaps.push_back(x);
        for(int y=1;y<arch::H;++y)if(arch::gy[y]!=arch::gy[y-1])ygaps.push_back(y);
        static constexpr const char* kinds[]={"translation","gap_scan","block_scan","board_edge","ordinary_control"};
        const auto& shapes=profile_shapes();
        std::unordered_set<uint64_t> used_coordinates;
        families.reserve(size_t(count));
        const int low=-int(sisters/2),high=low+int(sisters)-1;
        for(uint64_t id=0;id<count;++id) {
            Family f;f.id=id;f.kind=kinds[id%5];uint64_t shape_index=id/5;
            f.dx=shapes.at(size_t(shape_index))[0];f.dy=shapes.at(size_t(shape_index))[1];
            f.split=shape_split(f.dx,f.dy);
            data_sampling::Xoshiro256StarStar rng(mix_seed(seed,id));
            data_sampling::Xoshiro256StarStar ports_rng(mix_seed(seed^0x706f7274735f7635ULL,shape_key(f.dx,f.dy)));
            f.source_ports=canonical_source;f.target_ports=canonical_target;
            // Identical directed shapes share roles across all mechanism
            // kinds as well as across the sisters inside a family.
            shuffle(f.source_ports,ports_rng);shuffle(f.target_ports,ports_rng);
            f.source_ports.resize(source_ports);f.target_ports.resize(target_ports);
            auto random_int=[&](int a,int b){if(a>b)throw std::logic_error("invalid mechanism random interval");return a+int(rng.bounded(uint64_t(b-a+1)));};
            auto append_if_legal=[&](std::vector<Placement>& values,int x,int y,int offset,bool ordinary) {
                int tx=x+f.dx,ty=y+f.dy;
                if(!routing::exists(x,y)||!routing::exists(tx,ty)||(x==tx&&y==ty))return false;
                if(ordinary&&(!ordinary_site(x,y)||!ordinary_site(tx,ty)))return false;
                uint32_t a=site(x,y),b=site(tx,ty);auto key=coordinate_key(a,b);
                if(used_coordinates.count(key))return false;
                for(auto p:values)if(coordinate_key(p.source_site,p.target_site)==key)return false;
                values.push_back({a,b,offset});return true;
            };
            bool made=false;
            for(unsigned attempt=0;attempt<50000&&!made;++attempt) {
                std::vector<Placement> candidate;
                if(id%5==0||id%5==4) {
                    f.scan_axis="none";f.boundary=-1;f.block_index=-1;
                    // An entire family is accepted together. No invalid sister
                    // is skipped or replaced by a discontinuous scan point.
                    for(unsigned s=0;s<sisters;++s) {
                        bool found=false;
                        for(unsigned k=0;k<2000&&!found;++k)found=append_if_legal(candidate,random_int(0,arch::W-1),random_int(0,arch::H-1),0,id%5==4);
                        if(!found)break;
                    }
                } else {
                    int x=0,y=0;bool axis_x=false;
                    f.block_index=-1;
                    if(id%5==1) {
                        axis_x=rng.bounded(2)==0;
                        const auto& gaps=axis_x?xgaps:ygaps;
                        f.boundary=gaps[size_t(rng.bounded(gaps.size()))];
                        x=axis_x?f.boundary:random_int(0,arch::W-1);
                        y=axis_x?random_int(0,arch::H-1):f.boundary;
                        // Either endpoint may be aligned with the selected gap.
                        if(rng.bounded(2)){x-=f.dx;y-=f.dy;}
                    } else if(id%5==2) {
                        f.block_index=int(rng.bounded(sizeof(arch::blocks)/sizeof(arch::blocks[0])));
                        auto b=arch::blocks[f.block_index];
                        f.boundary=rng.bounded(2)?b.lo:b.hi+1;
                        // Scan a horizontal block boundary with one endpoint
                        // immediately outside either vertical side. Short and
                        // vertical shapes need not straddle the whole block.
                        x=rng.bounded(2)?b.left-1:b.right+1;y=f.boundary;
                        if(rng.bounded(2)){x-=f.dx;y-=f.dy;}
                    } else {
                        // All points lie inside the board, beginning/ending at
                        // an actual edge. Their offsets remain consecutive.
                        axis_x=f.dx!=0;
                        if(axis_x){x=f.dx>0?-low:arch::W-int(sisters)-low;y=random_int(0,arch::H-1);f.boundary=f.dx>0?0:arch::W-1;}
                        else {y=f.dy>0?-low:arch::H-int(sisters)-low;x=random_int(0,arch::W-1);f.boundary=f.dy>0?0:arch::H-1;}
                    }
                    f.scan_axis=axis_x?"x":"y";
                    for(int offset=low;offset<=high;++offset)if(!append_if_legal(candidate,x+(axis_x?offset:0),y+(axis_x?0:offset),offset,false))break;
                }
                if(candidate.size()==sisters){f.placements=std::move(candidate);made=true;}
            }
            if(!made)throw std::runtime_error("cannot construct complete unique mechanism family "+std::to_string(id)+" kind="+f.kind+"; shape retained, no partial family emitted");
            for(auto p:f.placements)used_coordinates.insert(coordinate_key(p.source_site,p.target_site));
            families.push_back(std::move(f));
        }
    }
    data_sampling::Pair query_at(uint64_t row) const {
        if(row>=rows)throw std::out_of_range("row outside mechanism plan");
        const auto& f=families.at(size_t(row/family_width));
        uint64_t within=row%family_width;
        const auto& p=f.placements.at(size_t(within/group_width));uint64_t offset=within%group_width;
        auto from=endpoint(p.source_site,f.source_ports.at(size_t(offset/target_port_count)));
        auto to=endpoint(p.target_site,f.target_ports.at(size_t(offset%target_port_count)));
        return {from,to,data_sampling::pair_key(from,to)};
    }
};
}
