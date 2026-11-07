// Full V/H descriptor byte audit without allocating either expanded arena.
#include "../src/ring/runtime/seed_chunks_vcore.hpp"
#include "../src/ring/runtime/hcore_load_fast/hcore.hpp"
#include "../src/ring/runtime/h_expand/kernels.hpp"
#include "../src/components/far/points_packed.hpp"
#include "../src/tables/select_lines.hpp"
#include "../src/tables/terminal_pair_cse16.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <iostream>
#include <sys/resource.h>
#include <vector>

namespace {
constexpr int B=64,NP=160,NT=288,INF=16000;
constexpr size_t ENTRIES=size_t(NT)*B,GUARD=32;
void require(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
uint64_t now(){timespec t{};clock_gettime(CLOCK_PROCESS_CPUTIME_ID,&t);return uint64_t(t.tv_sec)*1000000000ULL+t.tv_nsec;}
struct Counts {uint64_t tiles=0,propagated_values=0,descriptor_bytes=0,original_ns=0,candidate_ns=0;uint64_t crc=0;};
std::vector<int16_t> input(7*NP*B),old_values(7*NT*B),new_values(7*NT*B);
std::array<uint8_t,NP> active;
std::vector<uint32_t> words(ENTRIES);
std::vector<uint8_t> old_bytes(ENTRIES*4+2*GUARD),new_bytes(old_bytes.size());

void compare_propagation(int nc,Counts& count){
    auto original=[&]{auto start=now();h_expand_kernel::propagate(input.data(),active.data(),nc,old_values.data());count.original_ns+=now()-start;};
    auto candidate=[&]{auto start=now();terminal_pair_cse16::propagate(input.data(),active.data(),nc,new_values.data());count.candidate_ns+=now()-start;};
    // Deterministic alternating order, one pass only. These are diagnostic
    // stage intervals, not a production or platform performance comparison.
    if(count.tiles&1){candidate();original();}else{original();candidate();}
    const size_t n=size_t(nc)*NT*B;
    require(std::memcmp(old_values.data(),new_values.data(),n*sizeof(int16_t))==0,"complete propagation values differ");
    count.propagated_values+=n;
}
void compare_bytes(size_t bytes,Counts& count){
    require(std::memcmp(old_bytes.data(),new_bytes.data(),old_bytes.size())==0,"descriptor bytes or guards differ");
    require(std::all_of(old_bytes.begin(),old_bytes.begin()+GUARD,[](uint8_t b){return b==0xa5;}),"prefix guard write");
    require(std::all_of(old_bytes.begin()+GUARD+bytes,old_bytes.end(),[](uint8_t b){return b==0xa5;}),"suffix/unused output write");
    count.crc=lzma_crc64(old_bytes.data()+GUARD,bytes,count.crc);
    count.descriptor_bytes+=bytes;++count.tiles;
}
void select_v(const int16_t* values,int sign,size_t begin,int nb,uint8_t* output){
    alignas(32) int32_t normalization[B];
    for(int b=0;b<nb;++b){int x=int(((begin+b)/12)%139)-69;normalization[b]=125*(std::abs(x)/10)+39;}
    for(int t=0;t<NT;++t)for(int b=0;b<nb;b+=8){
        auto selected=family_three_packed::select_words8(values+t*B+b,NT*B,sign,normalization+b);
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(words.data()+t*B+b),selected);
    }
    for(int t=0;t<NT;t+=8)for(int b=0;b<nb;b+=8){
        __m256i rows[8],columns[8];
        for(int lane=0;lane<8;++lane)rows[lane]=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(words.data()+(t+lane)*B+b));
        far_expand_tiles::transpose8x8(rows,columns);
        for(int lane=0;lane<8;++lane)_mm256_storeu_si256(reinterpret_cast<__m256i*>(output+(size_t(b+lane)*NT+t)*4),columns[lane]);
    }
}
void select_h(const int16_t* values,int sign,size_t begin,int nb,const int* gain,uint8_t* output){
    const int nc=sign?7:6;
    const auto encoded=sign?_mm256_setr_epi32(0,4,6,7,8,9,10,10):_mm256_setr_epi32(0,1,2,3,8,9,9,9);
    require(nb%8==0,"registered H tail must be a complete SIMD group");
    for(int t=0;t<NT;++t)for(int b=0;b<nb;b+=8){
        auto selected=select_lines::eight<true>(values,t,b,nc,gain,begin+b);
        auto ci=_mm256_and_si256(_mm256_srli_epi32(selected,12),_mm256_set1_epi32(7));
        selected=_mm256_or_si256(_mm256_and_si256(selected,_mm256_set1_epi32(0xff0fff)),
                                _mm256_slli_epi32(_mm256_permutevar8x32_epi32(encoded,ci),12));
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(words.data()+t*B+b),selected);
    }
    h_expand_kernel::store_packed(words.data(),output,nb);
}
}

int main(int argc,char** argv){try{
    require(argc==3&&std::string(argv[1])=="-in","usage: fulltiles -in assets_directory");
    Counts vc,hc;const std::string assets=argv[2];
    {
        corepack::Tables core;core.load(assets,"_q2",false);
        constexpr size_t POINTS=size_t(208)*139*12;
        for(int sign=0;sign<2;++sign){
            require(core.value[sign].size()==POINTS*NP,"V core dimensions changed");
            for(size_t begin=0;begin<POINTS;begin+=B){
                int nb=int(std::min(size_t(B),POINTS-begin));
                require(nb==B,"registered V tile is not complete");
                std::fill(input.begin(),input.end(),INF);active.fill(1);
                // V and H frozen words use the same fast/category/delta
                // representation; this decoder also validates category bounds.
                h_expand_kernel::decode(core.value[sign].data(),begin,nb,6,input.data(),active.data());
                compare_propagation(6,vc);
                std::fill(old_bytes.begin(),old_bytes.end(),0xa5);std::fill(new_bytes.begin(),new_bytes.end(),0xa5);
                select_v(old_values.data(),sign,begin,nb,old_bytes.data()+GUARD);
                select_v(new_values.data(),sign,begin,nb,new_bytes.data()+GUARD);
                compare_bytes(size_t(nb)*NT*4,vc);
            }
            core.release_sign(sign);
        }
    }
    {
        hcorepack_fast::Tables core;core.load(assets,48,4,false,true);
        constexpr int costs[2][7]={{125,126,127,128,133,134,134},{125,129,131,132,133,134,135}};
        const size_t POINTS=size_t(208)*97*10;
        for(int sign=0;sign<2;++sign){
            require(core.radius==48&&core.value[sign].size()==POINTS*NP,"H core dimensions changed");
            int nc=sign?7:6;std::vector<int> gain(10*7*1024);
            for(int rx=0;rx<10;++rx)for(int c=1;c<nc;++c)for(int d=1;d<1024;++d){
                int g=0;for(int k=3;k<=11;++k)if(10*k+rx>36)
                    g+=(120-10*k-rx)*std::max(0,d-k*(costs[sign][c]-costs[sign][0]));
                gain[(rx*7+c)*1024+d]=g;
            }
            for(size_t begin=0;begin<POINTS;begin+=B){
                int nb=int(std::min(size_t(B),POINTS-begin));
                std::fill(input.begin(),input.end(),INF);active.fill(1);
                h_expand_kernel::decode(core.value[sign].data(),begin,nb,nc,input.data(),active.data());
                compare_propagation(nc,hc);
                std::fill(old_bytes.begin(),old_bytes.end(),0xa5);std::fill(new_bytes.begin(),new_bytes.end(),0xa5);
                select_h(old_values.data(),sign,begin,nb,gain.data(),old_bytes.data()+GUARD);
                select_h(new_values.data(),sign,begin,nb,gain.data(),new_bytes.data()+GUARD);
                compare_bytes(size_t(nb)*NT*3,hc);
            }
            std::vector<uint32_t>().swap(core.value[sign]);
        }
    }
    require(vc.descriptor_bytes==799358976ULL&&hc.descriptor_bytes==348641280ULL,"full descriptor coverage mismatch");
    rusage usage{};getrusage(RUSAGE_SELF,&usage);
    auto print=[](const Counts& c){std::cout<<"{\"tiles\":"<<c.tiles<<",\"propagation_values\":"<<c.propagated_values
        <<",\"descriptor_bytes\":"<<c.descriptor_bytes<<",\"descriptor_crc64\":"<<c.crc
        <<",\"original_propagate_cpu_ns\":"<<c.original_ns<<",\"candidate_propagate_cpu_ns\":"<<c.candidate_ns<<'}';};
    std::cout<<"{\"status\":\"passed\",\"V\":";print(vc);std::cout<<",\"H\":";print(hc);
    std::cout<<",\"peak_rss_bytes\":"<<uint64_t(usage.ru_maxrss)*1024
             <<",\"scope\":\"one full-table byte proof; alternating stage diagnostics, not production ranking\"}\n";
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
