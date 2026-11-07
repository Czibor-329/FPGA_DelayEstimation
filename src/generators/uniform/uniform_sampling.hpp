#pragma once
// Uniform-only sampling over canonical208x288 roles on distinct existing SRBs.
// Caller applies exact reachability and accepted-key rejection. Raw Net aliases,
// endpoint extras and same-SRB queries are excluded.
// Under ideal independent uniform random words, rejection gives uniform
// proposals; implementation is deterministic xoshiro256** with unbiased bounds.
#include "../../architecture/core_data.hpp"
#include "../../architecture/topology.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace data_sampling {
inline constexpr char SAMPLING_ID[]="canonical208x288_distinct_sites_v7";
static_assert(arch::W==120&&arch::H==550&&arch::NP==496,"Uniform sampler requires the audited architecture");
static_assert(uint64_t(arch::W)*arch::H*arch::NP<(uint64_t(1)<<25),"Endpoint exceeds25bit key domain");
enum class Mode {UniformAll};
struct Pair {routing::Endpoint from,to;uint64_t key;};
inline uint32_t endpoint_id(const routing::Endpoint& p) {return (uint32_t(p.y)*arch::W+uint32_t(p.x))*arch::NP+uint32_t(p.p);}
inline uint64_t pair_key(const routing::Endpoint& from,const routing::Endpoint& to) {return ((uint64_t(endpoint_id(from))<<25)|endpoint_id(to))+1;}
inline routing::Endpoint endpoint_from_id(uint32_t id) {
    uint32_t port=id%arch::NP,site=id/arch::NP;
    return {int(site%arch::W),int(site/arch::W),int(port)};
}
inline Pair pair_from_key(uint64_t key) {
    if(!key||key>(uint64_t(1)<<50))throw std::invalid_argument("pair key is outside the50bit endpoint domain");
    uint64_t packed=key-1;
    Pair q{endpoint_from_id(uint32_t(packed>>25)),endpoint_from_id(uint32_t(packed&((uint64_t(1)<<25)-1))),key};
    if(!routing::exists(q.from.x,q.from.y)||!routing::exists(q.to.x,q.to.y))throw std::invalid_argument("pair key refers to a nonexistent SRB");
    return q;
}
class Xoshiro256StarStar {
    std::array<uint64_t,4> state_{};
    static uint64_t rotl(uint64_t x,unsigned n){return (x<<n)|(x>>(64-n));}
    static uint64_t splitmix(uint64_t& x) {
        uint64_t z=(x+=0x9e3779b97f4a7c15ULL);
        z=(z^(z>>30))*0xbf58476d1ce4e5b9ULL;
        z=(z^(z>>27))*0x94d049bb133111ebULL;
        return z^(z>>31);
    }
public:
    explicit Xoshiro256StarStar(uint64_t seed){for(auto& x:state_)x=splitmix(seed);}
    uint64_t next() {
        uint64_t result=rotl(state_[1]*5,7)*9,t=state_[1]<<17;
        state_[2]^=state_[0];state_[3]^=state_[1];state_[1]^=state_[2];state_[0]^=state_[3];
        state_[2]^=t;state_[3]=rotl(state_[3],45);return result;
    }
    uint64_t bounded(uint64_t bound) {
        if(!bound)throw std::invalid_argument("random bound must be positive");
        uint64_t threshold=(uint64_t(0)-bound)%bound;
        for(;;){uint64_t x=next();if(x>=threshold)return x%bound;}
    }
    std::array<uint64_t,4> state()const{return state_;}
    void set_state(const std::array<uint64_t,4>& s) {
        if(!(s[0]|s[1]|s[2]|s[3]))throw std::invalid_argument("xoshiro state cannot be all zero");state_=s;
    }
};
inline bool eligible_source_port(int p){return unsigned(p)<arch::NP&&coredata::srcmap[p]>=0&&arch::net_to[p]<0;}
inline bool eligible_target_port(int p){return unsigned(p)<arch::NP&&coredata::dstmap[p]>=0&&arch::net_from[p]<0;}
inline bool legal_source_endpoint(const routing::Endpoint& e) {
    return routing::exists(e.x,e.y)&&eligible_source_port(e.p);
}
inline bool legal_target_endpoint(const routing::Endpoint& e) {
    return routing::exists(e.x,e.y)&&eligible_target_port(e.p);
}
inline bool legal_pair(const Pair& q) {
    return legal_source_endpoint(q.from)&&legal_target_endpoint(q.to)&&(q.from.x!=q.to.x||q.from.y!=q.to.y);
}
class Sampler {
    Xoshiro256StarStar rng_;
    Mode mode_;
    std::vector<uint32_t> sites_;
    std::vector<uint16_t> source_ports_,target_ports_;
    uint64_t attempts_=0,rejected_legal_=0;
    routing::Endpoint at_site(uint32_t site,int port)const{return {int(site%arch::W),int(site/arch::W),port};}
public:
    explicit Sampler(uint64_t seed,Mode mode=Mode::UniformAll):rng_(seed),mode_(mode) {
        if(mode!=Mode::UniformAll)throw std::invalid_argument("unknown uniform sampling mode");
        for(int y=0;y<arch::H;++y)for(int x=0;x<arch::W;++x)if(routing::exists(x,y))sites_.push_back(uint32_t(y*arch::W+x));
        for(int p=0;p<arch::NP;++p){if(eligible_source_port(p))source_ports_.push_back(uint16_t(p));if(eligible_target_port(p))target_ports_.push_back(uint16_t(p));}
        if(sites_.size()!=60200||source_ports_.size()!=208||target_ports_.size()!=288)throw std::runtime_error("canonical sampling population changed");
    }
    Pair sample() {
        ++attempts_;
        // Each ordered distinct-site pair has exactly one excluding-source
        // target rank. No legal retry or distance/port quota changes its mass.
        int source_port=source_ports_[size_t(rng_.bounded(source_ports_.size()))];
        int target_port=target_ports_[size_t(rng_.bounded(target_ports_.size()))];
        size_t from_index=size_t(rng_.bounded(sites_.size()));
        size_t to_index=size_t(rng_.bounded(sites_.size()-1));
        if(to_index>=from_index)++to_index;
        Pair q{at_site(sites_[from_index],source_port),at_site(sites_[to_index],target_port),0};
        q.key=pair_key(q.from,q.to);return q;
    }
    std::array<uint64_t,4> rng_state()const{return rng_.state();}
    void set_rng_state(const std::array<uint64_t,4>& state){rng_.set_state(state);}
    size_t site_count()const{return sites_.size();}
    uint64_t draws()const{return attempts_;}
    uint64_t rejected_legal()const{return rejected_legal_;}
    Mode mode()const{return mode_;}
};
}
