// Prepared only: no assets, model expansion, labels or estimator invocation.
#include "../src/tables/terminal_pair_cse16.hpp"
#include "../src/architecture/core_data.hpp"
#include <algorithm>
#include <array>
#include <iostream>
#include <string>
#include <vector>

namespace cse=terminal_pair_cse16;
namespace plan=terminal_pair_cse_plan;
constexpr int GUARD=32,POISON=-22222;
void require(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}

// Independent signed-32 direct Arc oracle; no factorization data is used.
void original(const int16_t* input,const uint8_t* active,int nc,int16_t* output){
    for(int c=0;c<nc;++c)for(int t=0;t<cse::NT;++t)for(int b=0;b<cse::B;++b){
        int best=cse::INF;
        for(int j=0;j<coredata::counts[t];++j){
            const int at=t*coredata::FAN_PAD+j,p=coredata::indices[at];
            if(active[p]&(1u<<c))best=std::min(best,int(input[(c*cse::NP+p)*cse::B+b])+coredata::costs[at]);
        }
        output[(c*cse::NT+t)*cse::B+b]=int16_t(best);
    }
}
void scalar_factored(const int16_t* input,const uint8_t* active,int nc,int16_t* output){
    std::array<int,plan::GROUPS> group{};
    for(int c=0;c<nc;++c)for(int b=0;b<cse::B;++b){
        for(int g=0;g<plan::GROUPS;++g){auto p=plan::pairs[g];int value=cse::INF;
            if(active[p.p]&(1u<<c))value=std::min(value,int(input[(c*cse::NP+p.p)*cse::B+b])+p.offset_p);
            if(active[p.q]&(1u<<c))value=std::min(value,int(input[(c*cse::NP+p.q)*cse::B+b])+p.offset_q);
            group[g]=value;
        }
        for(int t=0;t<cse::NT;++t){int value=cse::INF;
            for(int j=plan::direct_offsets[t];j<plan::direct_offsets[t+1];++j){auto a=plan::direct_terms[j];
                if(active[a.index]&(1u<<c))value=std::min(value,int(input[(c*cse::NP+a.index)*cse::B+b])+a.cost);
            }
            for(int j=plan::reference_offsets[t];j<plan::reference_offsets[t+1];++j){auto a=plan::reference_terms[j];value=std::min(value,group[a.index]+a.cost);}
            output[(c*cse::NT+t)*cse::B+b]=int16_t(value);
        }
    }
}
int main(){try{
    const size_t INPUTS=size_t(cse::MAX_CATEGORIES)*cse::NP*cse::B;
    const size_t OUTPUTS=size_t(cse::MAX_CATEGORIES)*cse::NT*cse::B;
    std::vector<int16_t> input(INPUTS+2*GUARD,POISON),reference(OUTPUTS+2*GUARD),scalar(reference.size()),simd(reference.size());
    std::array<uint8_t,cse::NP> active{};uint64_t cases=0,values=0;
    auto check=[&](int nc){
        const auto old=input;const auto old_active=active;
        std::fill(reference.begin(),reference.end(),POISON);std::fill(scalar.begin(),scalar.end(),POISON);std::fill(simd.begin(),simd.end(),POISON);
        original(input.data()+GUARD,active.data(),nc,reference.data()+GUARD);
        scalar_factored(input.data()+GUARD,active.data(),nc,scalar.data()+GUARD);
        cse::propagate(input.data()+GUARD,active.data(),nc,simd.data()+GUARD);
        require(reference==scalar&&reference==simd,"direct/factored/SIMD mismatch or output guard write");
        require(input==old&&active==old_active,"input modified");
        ++cases;values+=uint64_t(nc)*cse::NT*cse::B;
    };
    auto fill=[&](int16_t value){std::fill(input.begin()+GUARD,input.end()-GUARD,value);};
    for(int nc:{0,1,6,7})for(int16_t value:{int16_t(-574),int16_t(0),int16_t(4031),int16_t(cse::INF)}){
        fill(value);active.fill(uint8_t((1u<<nc)-1));check(nc);
        active.fill(0);check(nc); // finite bytes behind inactive ports are ignored
    }
    for(int p=0;p<cse::NP;++p){
        fill(cse::INF);active.fill(0);active[p]=1;
        for(int b=0;b<cse::B;++b)input[GUARD+p*cse::B+b]=int16_t((b&1)?4031:-574);
        check(1);
    }
    uint32_t state=0x26c5e160;
    auto random=[&](){state^=state<<13;state^=state>>17;state^=state<<5;return state;};
    for(int n=0;n<=cse::B;++n){
        for(auto& a:active)a=uint8_t(random()&127);
        for(int c=0;c<7;++c)for(int p=0;p<cse::NP;++p)for(int b=0;b<cse::B;++b){
            const auto r=random();input[GUARD+(c*cse::NP+p)*cse::B+b]=
                b>=n||(r&7)==0?int16_t(cse::INF):int16_t(-574+int(r%4606));
        }
        check(7); // every logical tail, with readable INF-filled padded lanes
    }
    bool rejected=false;try{cse::propagate(input.data()+GUARD,active.data(),8,simd.data()+GUARD);}catch(const std::exception&){rejected=true;}
    require(rejected,"invalid category count accepted");
    std::cout<<"{\"status\":\"passed\",\"cases\":"<<cases<<",\"scalar_output_values_compared\":"<<values
             <<",\"scratch_bytes\":"<<cse::SCRATCH_BYTES<<",\"scope\":\"pure synthetic kernel equivalence; no performance claim\"}\n";
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
