// Unlabeled uniform queries over all legal roles, including Net aliases and same-site pairs.
#include "../generators/shared/sampling.hpp"
#include "../generators/uniform/exact_set.hpp"
#include <cstdio>
#include <cstring>
#include <string>
#include <chrono>
#include <filesystem>
#include <iostream>

int main(int argc, char** argv) try {
    if (argc != 4) throw std::runtime_error("usage: generate_requests OUTPUT ROWS SEED");
    if (std::filesystem::exists(argv[1])) throw std::runtime_error("output already exists");
    const uint64_t rows = std::stoull(argv[2]), seed = std::stoull(argv[3]);
    data_sampling::Sampler sampler(seed, data_sampling::Mode::UniformAll);
    data_generation::ExactSet seen(data_generation::capacity_for(rows));
    std::vector<std::string> prefix(arch::W * arch::H);
    for (int y=0;y<arch::H;++y) for(int x=0;x<arch::W;++x)
        prefix[y*arch::W+x]="SRB_"+std::to_string(x)+"_"+std::to_string(y)+"/";
    auto pin=[&](char* p,const routing::Endpoint& e) {
        const auto& s=prefix[e.y*arch::W+e.x];
        memcpy(p,s.data(),s.size()); p+=s.size();
        size_t n=strlen(arch::names[e.p]); memcpy(p,arch::names[e.p],n); return p+n;
    };
    FILE* f=fopen(argv[1],"wb"); if(!f) throw std::runtime_error("cannot open output");
    std::vector<char> buffer(8<<20); size_t used=0;
    auto flush=[&]() { if(fwrite(buffer.data(),1,used,f)!=used) throw std::runtime_error("write failed"); used=0; };
    memcpy(buffer.data(),"From,To\n",8); used=8;
    auto start=std::chrono::steady_clock::now(); uint64_t rejected=0;
    for(uint64_t i=0;i<rows;) {
        auto q=sampler.sample(); if(!seen.insert(q.key)) {++rejected; continue;}
        if(used+128>buffer.size()) flush();
        char* b=buffer.data()+used; char* p=pin(b,q.from); *p++=','; p=pin(p,q.to); *p++='\n'; used+=p-b;
        if(++i%10000000==0) std::cout<<"rows="<<i<<" seconds="<<std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count()<<std::endl;
    }
    flush(); if(fclose(f)) throw std::runtime_error("close failed");
    std::cout<<"complete rows="<<rows<<" duplicates_rejected="<<rejected<<" seed="<<seed<<std::endl;
} catch(const std::exception& e) {std::cerr<<e.what()<<std::endl;return 1;}
