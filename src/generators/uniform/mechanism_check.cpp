#include "exact_set.hpp"
#include "uniform_sampling.hpp"
#include <array>
#include <cmath>
#include <iostream>
#include <unordered_set>
static void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
static double chi(const std::vector<uint64_t>& obs,const std::vector<uint64_t>& weights) {
    uint64_t n=0,total=0;for(auto x:obs)n+=x;for(auto x:weights)total+=x;
    check(n&&total&&obs.size()==weights.size(),"invalid chi-square census");double result=0;unsigned bins=0;
    for(size_t i=0;i<obs.size();++i){if(!weights[i]){check(!obs[i],"sample outside census support");continue;}double e=double(n)*weights[i]/total;result+=(obs[i]-e)*(obs[i]-e)/e;++bins;}
    double df=double(bins-1);check(result<=df+8*std::sqrt(2*df)+32,"predeclared chi-square gate failed");return result;
}
int main(){try {
    using namespace data_generation;constexpr uint64_t seed=2026110307000ULL;
    check(capacity_for(1000000000ULL)==1666711552ULL,"1B set slots");check(storage_bytes(capacity_for(1000000000ULL))==6875185152ULL,"1B set bytes");
    uint64_t checks=0;
    for(uint64_t x:{0ULL,1ULL,0xffffffffULL,1ULL<<32,(1ULL<<50)-1}){check(unpermute(permute(x))==x,"50bit bijection boundary");++checks;}
    ExactSet crowded(BUCKETS*3);std::unordered_set<uint64_t> reference;
    for(uint64_t suffix:{2ULL,5ULL,8ULL,0ULL,0xffffffffULL,11ULL}) {
        uint64_t key=unpermute((uint64_t(17)<<32)|suffix)+1;
        check(crowded.insert(key)==reference.insert(key).second,"crowded insertion");check(!crowded.insert(key),"crowded duplicate");for(auto k:reference){check(crowded.contains(k),"crowded lost key");++checks;}
    }
    check(crowded.overflow_size()==3,"full bucket overflow");check(!crowded.contains(unpermute((uint64_t(17)<<32)|14)+1),"overflow false positive");
    bool bad=false;try{crowded.insert(0);}catch(const std::invalid_argument&){bad=true;}check(bad,"zero key accepted");
    data_sampling::Xoshiro256StarStar rng(seed);ExactSet random(capacity_for(1000000));reference.clear();
    for(unsigned i=0;i<1000000;++i) {
        uint64_t raw=rng.next()&MASK,key=raw+1;check(unpermute(permute(raw))==raw,"random bijection");check(random.contains(key)==bool(reference.count(key)),"random set lookup");
        check(random.insert(key)==reference.insert(key).second,"random set insertion");check(!random.insert(key),"random duplicate insertion");++checks;
    }
    for(auto key:reference){check(random.contains(key),"random set lost key");++checks;}
    // Expected population is independently enumerated from architecture arrays,
    // not production predicates: canonical roles, existing sites, no sameSRB.
    std::vector<uint64_t> sp(arch::NP),tp(arch::NP),space(36),quadrants(4);
    std::vector<uint32_t> sites;std::vector<int> source_ports,target_ports;
    auto spatial=[](const routing::Endpoint& e){return (e.y*6/arch::H)*6+e.x*6/arch::W;};
    auto quadrant=[](const routing::Endpoint& e){return int(e.x>=arch::W/2)+2*int(e.y>=arch::H/2);};
    for(int p=0;p<arch::NP;++p) {
        if(coredata::srcmap[p]>=0){check(arch::net_to[p]<0,"source role requires normalization");source_ports.push_back(p);sp[p]=1;}
        if(coredata::dstmap[p]>=0){check(arch::net_from[p]<0,"target role requires normalization");target_ports.push_back(p);tp[p]=1;}
    }
    for(int y=0;y<arch::H;++y)for(int x=0;x<arch::W;++x)if(routing::exists(x,y)){sites.push_back(uint32_t(y*arch::W+x));routing::Endpoint e{x,y,0};++space[spatial(e)];++quadrants[quadrant(e)];}
    check(sites.size()==60200&&source_ports.size()==208&&target_ports.size()==288,"canonical population changed");
    const uint64_t population=uint64_t(sites.size())*(sites.size()-1)*source_ports.size()*target_ports.size();check(population==217090885939200ULL,"distinct-site population");
    std::vector<uint64_t> osp(arch::NP),otp(arch::NP),oss(36),ots(36),joint(16),expected(16);
    for(int i=0;i<4;++i)for(int j=0;j<4;++j)expected[i*4+j]=quadrants[i]*quadrants[j]-(i==j?quadrants[i]:0);
    data_sampling::Sampler sampler(seed);data_sampling::Xoshiro256StarStar reference_rng(seed);
    uint64_t same_site=0,query_digest=1469598103934665603ULL;
    // Cross-language replay is separate QA; this reference checks role/site
    // draw order and excluding-source target rank independently of Sampler.
    auto reference_sample=[&] {
        int p=source_ports[size_t(reference_rng.bounded(source_ports.size()))],q=target_ports[size_t(reference_rng.bounded(target_ports.size()))];
        size_t s=size_t(reference_rng.bounded(sites.size())),t=size_t(reference_rng.bounded(sites.size()-1));if(t>=s)++t;
        auto a=sites[s],b=sites[t];routing::Endpoint from{int(a%arch::W),int(a/arch::W),p},to{int(b%arch::W),int(b/arch::W),q};return data_sampling::pair_key(from,to);
    };
    for(unsigned i=0;i<1000000;++i) {
        auto q=sampler.sample();check(q.key==reference_sample(),"proposal order/rank mapping changed");check(coredata::srcmap[q.from.p]>=0&&coredata::dstmap[q.to.p]>=0,"noncanonical role sampled");
        check(routing::exists(q.from.x,q.from.y)&&routing::exists(q.to.x,q.to.y),"nonexistent SRB sampled");
        ++osp[q.from.p];++otp[q.to.p];++oss[spatial(q.from)];++ots[spatial(q.to)];++joint[quadrant(q.from)*4+quadrant(q.to)];if(q.from.x==q.to.x&&q.from.y==q.to.y)++same_site;
        auto a=q.from,b=q.to;int extra=-1;check(routing::normalize(a,b,extra)&&extra==0,"canonical endpoint extra");
        check(a.x==q.from.x&&a.y==q.from.y&&a.p==q.from.p&&b.x==q.to.x&&b.y==q.to.y&&b.p==q.to.p,"canonical normalization moved endpoints");
        auto restored=data_sampling::pair_from_key(q.key);check(restored.key==q.key&&data_sampling::pair_key(restored.from,restored.to)==q.key,"full key round trip");query_digest=(query_digest^q.key)*1099511628211ULL;
    }
    check(same_site==0,"sameSRB sample included");check(sampler.site_count()==60200&&sampler.mode()==data_sampling::Mode::UniformAll,"sampler API");
    check(sampler.draws()==1000000&&sampler.rejected_legal()==0&&sampler.rng_state()==reference_rng.state(),"counters or final RNG differ");
    auto state=sampler.rng_state();std::array<uint64_t,256> future;for(auto& k:future)k=sampler.sample().key;sampler.set_rng_state(state);for(auto k:future)check(sampler.sample().key==k,"RNG replay");
    bad=false;try{rng.bounded(0);}catch(const std::invalid_argument&){bad=true;}check(bad,"zero bound accepted");bad=false;try{rng.set_state({0,0,0,0});}catch(const std::invalid_argument&){bad=true;}check(bad,"zero RNG state accepted");
    for(size_t n=2;n<=17;++n)for(size_t s=0;s<n;++s){std::unordered_set<size_t> seen;for(size_t rank=0;rank<n-1;++rank){size_t t=rank+(rank>=s);check(t<n&&t!=s&&seen.insert(t).second,"target skip bijection");}check(seen.size()==n-1,"target skip omission");}
    double a=chi(osp,sp),b=chi(otp,tp),c=chi(oss,space),d=chi(ots,space),e=chi(joint,expected);
    std::cout<<"{\"status\":\"passed\",\"sampling_id\":\""<<data_sampling::SAMPLING_ID<<"\",\"seed\":"<<seed<<",\"set_and_bijection_checks\":"<<checks
      <<",\"forced_overflow_keys\":"<<crowded.overflow_size()<<",\"random_overflow_keys\":"<<random.overflow_size()<<",\"one_billion_fixed_set_bytes\":6875185152,\"uniform_proposals\":1000000,\"same_srb_proposals\":"<<same_site
      <<",\"canonical_source_roles\":208,\"canonical_target_roles\":288,\"existing_sites\":60200,\"legal_source_endpoints\":12521600,\"legal_target_endpoints\":17337600,\"canonical_directed_distinct_site_queries_before_reachability\":"<<population
      <<",\"proposal_reference_keys\":1000000,\"query_digest_fnv64\":"<<query_digest<<",\"chisq_from_port\":"<<a<<",\"chisq_to_port\":"<<b<<",\"chisq_from_space36\":"<<c<<",\"chisq_to_space36\":"<<d<<",\"chisq_source_target_quadrants16\":"<<e
      <<",\"gate\":\"df+8sqrt(2df)+32\",\"scope\":\"canonical208x288 roles on uniform directed distinct existing SRBs before exact reachability filtering;endpoint extra0;fixed-seed pseudorandom implementation;SRSWOR argument assumes ideal independent uniform words\"}\n";
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
