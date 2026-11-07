// Pure fixture. No model assets, inference, or performance ranking.
#include "../src/tables/expanded_noinit_allocator.hpp"
#include "../src/components/endpoint/family_direct_runtime.hpp"
#include "../src/ring/runtime/h_expand/expand.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <vector>

namespace {
#ifndef RING_EXPAND_NOINIT
#error "This fixture must exercise the production noinit aliases"
#endif
static_assert(std::is_same_v<decltype(family_direct::Tables::desc),std::array<expanded_noinit::Vector<uint8_t>,2>>);
static_assert(std::is_same_v<decltype(hcorecost_fast::Tables::value),std::array<expanded_noinit::Vector<hcorecost_fast::Entry>,2>>);
constexpr size_t GUARD=32,NT=288;
void require(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
struct State {uint8_t poison;bool corrupt=false;size_t allocations=0,deallocations=0;};
template<class T>struct GuardAllocator {
    using value_type=T;std::shared_ptr<State> state;
    GuardAllocator():state(std::make_shared<State>(State{0xa5})){}
    explicit GuardAllocator(std::shared_ptr<State> s):state(std::move(s)){}
    template<class U>GuardAllocator(const GuardAllocator<U>& other):state(other.state){}
    T* allocate(size_t n){
        static_assert(alignof(T)<=alignof(std::max_align_t));
        auto* p=static_cast<uint8_t*>(std::malloc(n*sizeof(T)+2*GUARD));if(!p)throw std::bad_alloc();
        std::memset(p,state->poison,n*sizeof(T)+2*GUARD);++state->allocations;
        return reinterpret_cast<T*>(p+GUARD);
    }
    void deallocate(T* p,size_t n)noexcept{
        auto* raw=reinterpret_cast<uint8_t*>(p)-GUARD;
        for(size_t i=0;i<GUARD;++i)if(raw[i]!=state->poison||raw[GUARD+n*sizeof(T)+i]!=state->poison)state->corrupt=true;
        ++state->deallocations;std::free(raw);
    }
    template<class U>bool operator==(const GuardAllocator<U>& other)const{return state==other.state;}
    template<class U>bool operator!=(const GuardAllocator<U>& other)const{return !(*this==other);}
};
using Entry=hcorecost_fast::Entry;
static_assert(sizeof(Entry)==3&&std::is_trivially_default_constructible_v<Entry>);
uint32_t word(size_t point,size_t target){return uint32_t((point*2917+target*131+17)&0x00ffffffu);}

template<class T>void verify_constructor_contract(uint8_t poison){
    auto state=std::make_shared<State>(State{poison});
    using Base=GuardAllocator<T>;using Alloc=expanded_noinit::Allocator<T,Base>;
    {
        std::vector<T,Base> baseline{Base(state)};baseline.resize(193);
        const auto* bytes=reinterpret_cast<const uint8_t*>(baseline.data());
        require(std::all_of(bytes,bytes+baseline.size()*sizeof(T),[](uint8_t b){return b==0;}),"baseline value initialization changed");
        std::vector<T,Alloc> candidate{Alloc(Base(state))};candidate.resize(193);
        bytes=reinterpret_cast<const uint8_t*>(candidate.data());
        require(std::all_of(bytes,bytes+candidate.size()*sizeof(T),[&](uint8_t b){return b==poison;}),"default-init wrote payload bytes");
        // Explicit value/copy construction must remain normal initialization.
        T value{};std::memset(&value,0x3c,sizeof(value));
        std::vector<T,Alloc> filled{Alloc(Base(state))};filled.resize(77,value);
        bytes=reinterpret_cast<const uint8_t*>(filled.data());
        require(std::all_of(bytes,bytes+filled.size()*sizeof(T),[](uint8_t b){return b==0x3c;}),"explicit-value construction lost");
        auto copy=filled;require(std::memcmp(copy.data(),filled.data(),filled.size()*sizeof(T))==0,"copy construction lost");
    }
    require(!state->corrupt&&state->allocations==state->deallocations,"allocator guard/lifetime failure");
}

void coverage(bool horizontal,size_t points,uint8_t poison){
    auto state=std::make_shared<State>(State{poison});
    std::vector<uint32_t> tile(NT*64);
    std::vector<uint8_t> expected(points*NT*(horizontal?3:4));
    for(size_t p=0;p<points;++p)for(size_t t=0;t<NT;++t){auto w=word(p,t);for(size_t k=0;k<(horizontal?3:4);++k)expected[(p*NT+t)*(horizontal?3:4)+k]=uint8_t(w>>(8*k));}
    auto write=[&](uint8_t* destination){
        for(size_t begin=0;begin<points;begin+=64){int nb=int(std::min(size_t(64),points-begin));
            for(size_t t=0;t<NT;++t)for(int b=0;b<nb;++b)tile[t*64+b]=word(begin+b,t);
            if(horizontal)h_expand_kernel::store_packed(tile.data(),destination+begin*NT*3,nb);
            else{
                require(nb==64,"V requires full registered tiles");
                for(size_t t=0;t<NT;t+=8)for(int b=0;b<nb;b+=8){
                    __m256i rows[8],columns[8];
                    for(int k=0;k<8;++k)rows[k]=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(tile.data()+(t+k)*64+b));
                    far_expand_tiles::transpose8x8(rows,columns);
                    for(int k=0;k<8;++k)_mm256_storeu_si256(reinterpret_cast<__m256i*>(destination+((begin+b+k)*NT+t)*4),columns[k]);
                }
            }
        }
    };
    if(horizontal){
        using Base=GuardAllocator<Entry>;using Alloc=expanded_noinit::Allocator<Entry,Base>;
        std::vector<Entry,Alloc> data{Alloc(Base(state))};data.resize(points*NT);
        write(reinterpret_cast<uint8_t*>(data.data()));
        require(std::memcmp(data.data(),expected.data(),expected.size())==0,"H complete overwrite byte mismatch");
    }else{
        using Base=GuardAllocator<uint8_t>;using Alloc=expanded_noinit::Allocator<uint8_t,Base>;
        std::vector<uint8_t,Alloc> data{Alloc(Base(state))};data.resize(expected.size());
        write(data.data());require(std::memcmp(data.data(),expected.data(),expected.size())==0,"V complete overwrite byte mismatch");
    }
    require(!state->corrupt&&state->allocations==state->deallocations,"complete overwrite guard/lifetime failure");
}
}
int main(){try{
    for(uint8_t p:{uint8_t(0xa5),uint8_t(0x5a)}){
        verify_constructor_contract<uint8_t>(p);verify_constructor_contract<Entry>(p);
        for(size_t n:{size_t(64),size_t(128)})coverage(false,n,p);
        for(size_t n:{size_t(32),size_t(64),size_t(96)})coverage(true,n,p);
    }
    std::cout<<"{\"status\":\"passed\",\"poison_patterns\":2,\"coverage_cases\":10,\"types\":\"uint8_t, packed3B Entry\",\"scope\":\"synthetic allocator/store correctness only\"}\n";
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
