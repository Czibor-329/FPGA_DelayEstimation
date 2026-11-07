#pragma once
// Architecture-only fixed endpoint responses. No query-time Arc traversal or
// path search. Optional contracts: exact v2 eight shapes, exact v3 32 shapes,
// and the separately accepted fixed q2/clip127 64-shape candidate.
#include "../../architecture/arch_data.hpp"
#include "../../architecture/core_data.hpp"
#include "../../architecture/topology.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <immintrin.h>
#include <map>
#include <stdexcept>
#include <type_traits>
#include <vector>

namespace endpoint_envelope {
inline constexpr int NS=208, NT=288, K=16, SITES=120*550;
#ifdef RING_ENDPOINT_ENVELOPE_Q64
inline constexpr bool QUANTIZED=true;
#else
inline constexpr bool QUANTIZED=false;
#endif
#if defined(RING_ENDPOINT_ENVELOPE_V3) || defined(RING_ENDPOINT_ENVELOPE_Q64)
inline constexpr bool CHANGED=true;
inline constexpr int SHAPES=QUANTIZED?64:32;
inline constexpr std::array<std::array<int,2>,SHAPES> SHAPE=[] {
    std::array<std::array<int,2>,SHAPES> a{};int n=0;
    for(int x=-1;x<=1;++x)for(int y=-1;y<=1;++y)if(x||y)a[n++]={x,y};
    for(auto d:std::array<std::array<int,2>,6>{{{4,12},{2,4},{4,2},{8,4},{8,16},{12,8}}})
        for(int sx:{-1,1})for(int sy:{-1,1})a[n++]={sx*d[0],sy*d[1]};
    if constexpr(QUANTIZED){
        for(int length:{2,4,10}){a[n++]={-length,0};a[n++]={length,0};}
        for(int length:{2,4,12}){a[n++]={0,-length};a[n++]={0,length};}
        for(auto d:std::array<std::array<int,2>,5>{{{1,2},{2,1},{1,4},{4,1},{4,4}}})
            for(int sx:{-1,1})for(int sy:{-1,1})a[n++]={sx*d[0],sy*d[1]};
    }
    return a;
}();
#else
inline constexpr bool CHANGED=false;
inline constexpr int SHAPES=8;
inline constexpr std::array<std::array<int,2>,SHAPES> SHAPE={{{-1,-1},{-1,0},{-1,1},{0,-1},{0,1},{1,-1},{1,0},{1,1}}};
#endif
using Value=std::conditional_t<QUANTIZED,int8_t,std::conditional_t<CHANGED,int16_t,uint16_t>>;
using ChangedValue=std::conditional_t<QUANTIZED,int8_t,int16_t>;
inline constexpr uint16_t INF=65535;
inline int shape_for(int dx,int dy) {
    if constexpr(CHANGED) {
        if(dx < -12 || dx > 12 || dy < -16 || dy > 16)return -1;
        static constexpr auto index=[] {
            std::array<unsigned char,25*33> a{};
            for(int h=0;h<SHAPES;++h)a[(SHAPE[h][0]+12)*33+SHAPE[h][1]+16]=h+1;
            return a;
        }();
        return int(index[(dx+12)*33+dy+16])-1;
    }else {
        if(dx < -1 || dx > 1 || dy < -1 || dy > 1 || !(dx||dy))return -1;
        int h=(dx+1)*3+dy+1;return h>4?h-1:h;
    }
}

inline void require(bool ok,const char* message) {
    if(!ok)throw std::runtime_error(message);
}
inline int8_t quantize(int value) {
    require(value>=-256,"envelope q64 G below -256: reject candidate");
    // C++ division truncates toward zero. Negative odd values need one more
    // downward step to match mathematical floor and the frozen Python oracle.
    int q=value/2-int(value<0&&value%2!=0);
    return int8_t(std::min(q,127));
}
inline Value store_ordinary(int value) {
    if constexpr(QUANTIZED)return quantize(value);else return Value(value);
}
inline ChangedValue store_changed(int value) {
    if constexpr(QUANTIZED)return quantize(value);else return ChangedValue(value);
}

class Tables {
    using Slots=std::array<int8_t,K>;
    const uint16_t* class_ids_;
    size_t groups_;
    std::array<Slots,NS> source_slot_;
    std::array<Slots,NT> target_slot_;
    std::array<uint32_t,NS+1> source_prefix_{};
    std::array<uint32_t,NT+1> target_prefix_{};
    std::array<uint16_t,NS> source_pattern_{};
    std::array<uint16_t,NT> target_pattern_{};
    std::vector<Slots> patterns_;
    std::vector<Value> source_,target_;
    std::vector<uint16_t> fees_,changed_,changed_lanes_;
    std::array<Slots,NS> source_changed_slot_;
    std::array<Slots,NT> target_changed_slot_;
    std::array<uint32_t,NS+1> source_changed_prefix_{};
    std::array<uint32_t,NT+1> target_changed_prefix_{};
    std::vector<ChangedValue> source_changed_,target_changed_;
    std::vector<std::array<uint8_t,32>> horizontal_shuffle_;

    size_t source_offset(int shape,int source,int target) const {
        return (size_t(shape)*NT+target)*source_prefix_[NS]+source_prefix_[source];
    }
    size_t target_offset(int shape,int source,int target) const {
        return (size_t(shape)*NS+source)*target_prefix_[NT]+target_prefix_[target];
    }
    size_t source_changed_offset(int shape,int source,int target) const {
        return (size_t(shape)*NT+target)*source_changed_prefix_[NS]+source_changed_prefix_[source];
    }
    size_t target_changed_offset(int shape,int source,int target) const {
        return (size_t(shape)*NS+source)*target_changed_prefix_[NT]+target_changed_prefix_[target];
    }
    const uint16_t* fee_row(int pattern,int physical_class) const {
        return fees_.data()+(size_t(pattern)*groups_+physical_class)*K;
    }

  public:
    uint64_t minimum_checks=0;
    int signed_min=0,signed_max=0;
    template<class ReadCore,class Context>
    Tables(ReadCore read_core,const Context& context)
        : class_ids_(context.class_ids),groups_(context.profile.size()),changed_(groups_) {
        struct First {int source,type,cost;};
        struct Last {int target,type,cost;};
        std::array<std::vector<First>,NS> first;
        std::array<std::vector<Last>,NT> last;
        std::array<int,NS> inverse;inverse.fill(-1);
        for(int p=0;p<arch::NP;++p)if(coredata::srcmap[p]>=0) {
            int s=coredata::srcmap[p];
            require(s<NS&&inverse[s]<0,"envelope ambiguous source inverse");inverse[s]=p;
        }
        std::map<Slots,uint16_t> pattern_ids;
        auto support=[&](unsigned mask,Slots& slots,uint16_t& pattern) {
            Slots types;types.fill(-1);slots.fill(-1);int count=0;
            for(int k=0;k<K;++k)if(mask&(1u<<k)){slots[k]=int8_t(count);types[count++]=int8_t(k);}
            require(count>0,"envelope empty static support");
            auto [it,inserted]=pattern_ids.emplace(types,uint16_t(patterns_.size()));
            if(inserted)patterns_.push_back(types);
            pattern=it->second;return count;
        };
        for(int s=0;s<NS;++s) {
            int raw=inverse[s];require(raw>=0,"envelope missing source inverse");unsigned mask=0;
            for(int j=arch::offset[raw];j<arch::offset[raw+1];++j) {
                auto arc=arch::edges[j];if(arch::net_to[arc.to]<0)continue;
                int k=arch::net_type[arc.to],next=coredata::srcmap[arch::net_to[arc.to]];
                require(k>=0&&k<K&&next>=0&&next<160,"envelope source Arc-Net mapping");
                first[s].push_back({next,k,int(arc.delay)});mask|=1u<<k;
            }
            source_prefix_[s+1]=source_prefix_[s]+support(mask,source_slot_[s],source_pattern_[s]);
        }
        for(int t=0;t<NT;++t) {
            unsigned mask=0;
            for(int j=0;j<coredata::counts[t];++j) {
                int at=t*coredata::FAN_PAD+j,p=coredata::indices[at];
                require(p>=0&&p<160,"envelope target fan-in mapping");
                int raw=inverse[p],k=arch::net_type[raw],previous=arch::net_from[raw];
                require(k>=0&&k<K&&previous>=0,"envelope target incoming Net");
                int target=coredata::dstmap[previous];
                require(target>=0&&target<NT,"envelope target previous output");
                last[t].push_back({target,k,coredata::costs[at]});mask|=1u<<k;
            }
            target_prefix_[t+1]=target_prefix_[t]+support(mask,target_slot_[t],target_pattern_[t]);
        }
        require(source_prefix_[NS]==2272&&target_prefix_[NT]==3264,"envelope architecture support changed");
        if constexpr(CHANGED) {
            for(auto b:arch::blocks){require(!b.vc,"envelope vertical change unsupported");if(b.hc)require(b.right-b.left+1==14&&b.hcost==292,"envelope block contract");}
            auto horizontal=[](const Slots& slots,Slots& result){
                result.fill(-1);int count=0;
                for(int k=0;k<K;++k)if(slots[k]>=0&&arch::dx[k])result[k]=int8_t(count++);
                return count;
            };
            for(int s=0;s<NS;++s)source_changed_prefix_[s+1]=source_changed_prefix_[s]+horizontal(source_slot_[s],source_changed_slot_[s]);
            for(int t=0;t<NT;++t)target_changed_prefix_[t+1]=target_changed_prefix_[t]+horizontal(target_slot_[t],target_changed_slot_[t]);
            require(source_changed_prefix_[NS]==1136&&target_changed_prefix_[NT]==1632,"envelope horizontal support changed");
            source_changed_.resize(size_t(SHAPES)*NT*source_changed_prefix_[NS]+7,0);
            target_changed_.resize(size_t(SHAPES)*NS*target_changed_prefix_[NT]+7,0);
            horizontal_shuffle_.resize(patterns_.size());
            for(size_t p=0;p<patterns_.size();++p){
                auto& shuffle=horizontal_shuffle_[p];shuffle.fill(0x80);int horizontal_slot=0;
                for(int lane=0;lane<K;++lane){int k=patterns_[p][lane];if(k>=0&&arch::dx[k]){
                    require(horizontal_slot<8,"envelope horizontal SIMD width");
                    if constexpr(QUANTIZED)shuffle[lane]=uint8_t(horizontal_slot);
                    else{shuffle[2*lane]=uint8_t(2*horizontal_slot);shuffle[2*lane+1]=uint8_t(2*horizontal_slot+1);}
                    ++horizontal_slot;
                }}
            }
        }
        // A full16 load may cross a ragged row. Unused lanes have fee INF;
        // the final15 elements make even the final row's load physically valid.
        source_.resize(size_t(SHAPES)*NT*source_prefix_[NS]+K-1,0);
        target_.resize(size_t(SHAPES)*NS*target_prefix_[NT]+K-1,0);
        for(int h=0;h<SHAPES;++h)for(int s=0;s<NS;++s)for(int t=0;t<NT;++t) {
            uint16_t a[K],b[K],ac[K],bc[K];std::fill(a,a+K,INF);std::fill(b,b+K,INF);
            if constexpr(CHANGED){std::fill(ac,ac+K,INF);std::fill(bc,bc+K,INF);}
            const int dx=SHAPE[h][0],dy=SHAPE[h][1];
            auto child=[&](int cs,int ct,int k,bool changed=false) {
                int jump=changed?(arch::dx[k]>0?14:arch::dx[k]<0?-14:0):0;
                int x=dx-arch::dx[k]-jump,y=dy-arch::dy[k];
                require(std::abs(x)<=36&&std::abs(y)<=36,"envelope child outside C domain");
                unsigned value=read_core(cs,x,y,ct);require(value<4096,"envelope C width");return value;
            };
            for(auto arc:first[s]) {
                unsigned cost=child(arc.source,t,arc.type)+unsigned(arc.cost);
                require(cost<INF,"envelope source overflow");a[arc.type]=std::min(a[arc.type],uint16_t(cost));
                if constexpr(CHANGED)if(arch::dx[arc.type]){
                    cost=child(arc.source,t,arc.type,true)+unsigned(arc.cost);
                    require(cost<32767,"envelope changed source overflow");ac[arc.type]=std::min(ac[arc.type],uint16_t(cost));
                }
            }
            for(auto arc:last[t]) {
                unsigned cost=child(s,arc.target,arc.type)+unsigned(arc.cost);
                require(cost<INF,"envelope target overflow");b[arc.type]=std::min(b[arc.type],uint16_t(cost));
                if constexpr(CHANGED)if(arch::dx[arc.type]){
                    cost=child(s,arc.target,arc.type,true)+unsigned(arc.cost);
                    require(cost<32767,"envelope changed target overflow");bc[arc.type]=std::min(bc[arc.type],uint16_t(cost));
                }
            }
            uint16_t amin=*std::min_element(a,a+K),bmin=*std::min_element(b,b+K);
            unsigned baseline=read_core(s,dx,dy,t);
            require(amin==baseline&&bmin==baseline,"envelope v2 unconditional min differs from C");
            ++minimum_checks;
            const size_t so=source_offset(h,s,t),to=target_offset(h,s,t);
            auto signed_difference=[&](uint16_t value) {
                require(value!=INF,"envelope missing horizontal type");int diff=int(value)-int(baseline);
                require(diff>-32767&&diff<32767,"envelope signed width");signed_min=std::min(signed_min,diff);signed_max=std::max(signed_max,diff);return store_changed(diff);
            };
            for(int k=0;k<K;++k) {
                if(source_slot_[s][k]>=0) {
                    require(a[k]!=INF,"envelope missing supported source type");
                    source_[so+source_slot_[s][k]]=store_ordinary(a[k]-amin);
                }
                if(target_slot_[t][k]>=0) {
                    require(b[k]!=INF,"envelope missing supported target type");
                    target_[to+target_slot_[t][k]]=store_ordinary(b[k]-bmin);
                }
                if constexpr(CHANGED){
                    if(source_changed_slot_[s][k]>=0)source_changed_[source_changed_offset(h,s,t)+source_changed_slot_[s][k]]=signed_difference(ac[k]);
                    if(target_changed_slot_[t][k]>=0)target_changed_[target_changed_offset(h,s,t)+target_changed_slot_[t][k]]=signed_difference(bc[k]);
                    if(a[k]!=INF)(void)signed_difference(a[k]);if(b[k]!=INF)(void)signed_difference(b[k]);
                }
            }
        }
        // The production forest Context contains summary masks only. Derive
        // per-type fees from one representative of each ORIGINAL class at
        // startup; do not change its compact ClassProfile layout.
        std::vector<uint16_t> physical_fee(groups_*K,INF);
        std::vector<unsigned char> done(groups_,0);
        for(int sideq=0;sideq<8;++sideq)for(int site=0;site<SITES;++site) {
            const int x=site%120,y=site/120;
            if(!routing::exists(x,y))continue;
            const unsigned c=class_ids_[sideq*SITES+site];require(c<groups_,"envelope class range");
            if(done[c])continue;done[c]=1;
            const bool reverse=sideq>=4;const int q=sideq&3;
            const int xs=((q&1)?-1:1)*(reverse?-1:1),ys=((q&2)?-1:1)*(reverse?-1:1);
            unsigned valid=0,change=0;
            for(int k=0;k<K;++k) {
                const auto hop=routing::hop(x,y,k,reverse);if(!hop.valid())continue;
                valid|=1u<<k;
                const int sign=reverse?-1:1;
                if(hop.x-x!=sign*arch::dx[k]||hop.y-y!=sign*arch::dy[k])change|=1u<<k;
                const int fee=int(hop.delay)-xs*(arch::gx[hop.x]-arch::gx[x])-ys*(arch::gy[hop.y]-arch::gy[y]);
                require(fee>=0&&fee<INF,"envelope reduced fee range");physical_fee[c*K+k]=uint16_t(fee);
            }
            require(valid==unsigned(context.profile[c].valid_mask)&&change==unsigned(context.profile[c].change_mask),"envelope physical profile contract");
        }
        fees_.resize(patterns_.size()*groups_*K,INF);
        if constexpr(CHANGED)changed_lanes_.resize(patterns_.size()*groups_,0);
        for(size_t c=0;c<groups_;++c) {
            const auto& p=context.profile[c];
            require(p.change_mask>=0&&p.change_mask<=65535,"envelope change mask range");
            changed_[c]=uint16_t(p.change_mask);
            if constexpr(CHANGED)require(!(p.change_mask&0x0ff0),"envelope changed vertical profile");
            for(size_t pattern=0;pattern<patterns_.size();++pattern)for(int lane=0;lane<K;++lane) {
                const int k=patterns_[pattern][lane];
                if(k>=0){
                    fees_[(pattern*groups_+c)*K+lane]=physical_fee[c*K+k];
                    if constexpr(CHANGED)if(p.change_mask&(1u<<k))changed_lanes_[pattern*groups_+c]|=uint16_t(1u<<lane);
                }
            }
        }
    }

    // SIMD is across fixed net types within one eligible query. No data-driven
    // route traversal; all query-time memory reads are bounded table accesses.
    static unsigned response(const void* slack,const uint16_t* fees) {
        auto a=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(slack));
        auto b=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(fees));
        auto sum=_mm256_adds_epu16(a,b);
        auto half=_mm_min_epu16(_mm256_castsi256_si128(sum),_mm256_extracti128_si256(sum,1));
        unsigned value=unsigned(_mm_extract_epi16(_mm_minpos_epu16(half),0));
        return value==INF?0:value;
    }
    static int reduce_signed(__m256i selected,__m256i fees) {
        auto half=[](__m128i values,__m128i fee){
            auto f=_mm256_cvtepu16_epi32(fee),v=_mm256_cvtepi16_epi32(values);
            auto sum=_mm256_add_epi32(v,f);
            return _mm256_blendv_epi8(sum,_mm256_set1_epi32(1000000),_mm256_cmpeq_epi32(f,_mm256_set1_epi32(INF)));
        };
        auto v=_mm256_min_epi32(half(_mm256_castsi256_si128(selected),_mm256_castsi256_si128(fees)),
                                half(_mm256_extracti128_si256(selected,1),_mm256_extracti128_si256(fees,1)));
        auto r=_mm_min_epi32(_mm256_castsi256_si128(v),_mm256_extracti128_si256(v,1));
        r=_mm_min_epi32(r,_mm_shuffle_epi32(r,_MM_SHUFFLE(1,0,3,2)));
        r=_mm_min_epi32(r,_mm_shuffle_epi32(r,_MM_SHUFFLE(2,3,0,1)));
        int value=_mm_cvtsi128_si32(r);return value==1000000?0:value;
    }
    int signed_response(const void* ordinary,const void* horizontal,int pattern,int physical_class) const {
        __m256i nominal,expanded;
        if constexpr(QUANTIZED){
            nominal=_mm256_cvtepi8_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i*>(ordinary)));
            auto compact=_mm_loadl_epi64(reinterpret_cast<const __m128i*>(horizontal));
            auto arranged=_mm_shuffle_epi8(compact,_mm_loadu_si128(reinterpret_cast<const __m128i*>(horizontal_shuffle_[pattern].data())));
            expanded=_mm256_cvtepi8_epi16(arranged);
        }else{
            nominal=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(ordinary));
            auto compact=_mm_loadu_si128(reinterpret_cast<const __m128i*>(horizontal));
            expanded=_mm256_shuffle_epi8(_mm256_broadcastsi128_si256(compact),
                _mm256_loadu_si256(reinterpret_cast<const __m256i*>(horizontal_shuffle_[pattern].data())));
        }
        auto bits=_mm256_setr_epi16(1,2,4,8,16,32,64,128,256,512,1024,2048,4096,8192,16384,-32768);
        auto mask=_mm256_cmpeq_epi16(_mm256_and_si256(_mm256_set1_epi16(int16_t(changed_lanes_[size_t(pattern)*groups_+physical_class])),bits),bits);
        auto selected=_mm256_blendv_epi8(nominal,expanded,mask);
        if constexpr(QUANTIZED)selected=_mm256_add_epi16(selected,selected); // exact 2*q in [-256,254]
        auto fees=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(fee_row(pattern,physical_class)));
        return reduce_signed(selected,fees);
    }
    template<class Normalized>
    unsigned delta(const Normalized& n,size_t i) const {
        if(!n.valid[i]||n.zero[i])return 0;
        const int dx=n.dx[i],dy=n.dy[i];
        const int h=shape_for(dx,dy);if(h<0)return 0;
        const int ss=n.source_site[i],ts=n.target_site[i],s=n.sp[i],t=n.tp[i];
        if(unsigned(ss)>=SITES||unsigned(ts)>=SITES||unsigned(s)>=NS||unsigned(t)>=NT)return 0;
        const int sx=ss%120,sy=ss/120,tx=ts%120,ty=ts/120;
        if(tx-sx!=dx||ty-sy!=dy)return 0;
        // Exact feature20 contract, including mandatory raw-port hop extras.
        if(n.geo[i]!=std::abs(arch::gx[tx]-arch::gx[sx])+std::abs(arch::gy[ty]-arch::gy[sy]))return 0;
        const int q=(dx<0)|((dy<0)<<1);
        const unsigned sc=class_ids_[q*SITES+ss],tc=class_ids_[(q+4)*SITES+ts];
        if(sc>=groups_||tc>=groups_)return 0;
        if constexpr(CHANGED){
            int a=signed_response(source_.data()+source_offset(h,s,t),source_changed_.data()+source_changed_offset(h,s,t),source_pattern_[s],sc);
            int b=signed_response(target_.data()+target_offset(h,s,t),target_changed_.data()+target_changed_offset(h,s,t),target_pattern_[t],tc);
            return unsigned(std::max({0,a,b}));
        }else{
            if(changed_[sc]||changed_[tc])return 0;
            unsigned a=response(source_.data()+source_offset(h,s,t),fee_row(source_pattern_[s],sc));
            unsigned b=response(target_.data()+target_offset(h,s,t),fee_row(target_pattern_[t],tc));
            return std::max(a,b);
        }
    }
    template<class Normalized>
    uint64_t apply(const Normalized& n,size_t count,int* values) const {
        const auto zero=_mm256_setzero_si256(),xbound=_mm256_set1_epi32(CHANGED?13:2),ybound=_mm256_set1_epi32(CHANGED?17:2),ones=_mm256_set1_epi32(-1);
        uint64_t added=0;size_t i=0;
        for(;i+8<=count;i+=8) {
            auto dx=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(n.dx+i));
            auto dy=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(n.dy+i));
            auto mask=_mm256_and_si256(_mm256_cmpgt_epi32(xbound,_mm256_abs_epi32(dx)),
                                      _mm256_cmpgt_epi32(ybound,_mm256_abs_epi32(dy)));
            mask=_mm256_andnot_si256(_mm256_cmpeq_epi32(_mm256_or_si256(dx,dy),zero),mask);
            auto valid=_mm256_xor_si256(_mm256_cmpeq_epi32(_mm256_loadu_si256(reinterpret_cast<const __m256i*>(n.valid+i)),zero),ones);
            auto identity=_mm256_xor_si256(_mm256_cmpeq_epi32(_mm256_loadu_si256(reinterpret_cast<const __m256i*>(n.zero+i)),zero),ones);
            mask=_mm256_and_si256(mask,_mm256_andnot_si256(identity,valid));
            unsigned lanes=unsigned(_mm256_movemask_ps(_mm256_castsi256_ps(mask)));
            while(lanes){unsigned lane=__builtin_ctz(lanes);lanes&=lanes-1;unsigned d=delta(n,i+lane);values[i+lane]+=int(d);added+=d;}
        }
        for(;i<count;++i){unsigned d=delta(n,i);values[i]+=int(d);added+=d;}
        return added;
    }
    size_t data_bytes() const {return (source_.size()+target_.size())*sizeof(Value)+(source_changed_.size()+target_changed_.size())*sizeof(ChangedValue)+(fees_.size()+changed_.size()+changed_lanes_.size())*sizeof(uint16_t)+horizontal_shuffle_.size()*32;}
    size_t pattern_count() const {return patterns_.size();}
    // Read-only audit interface reconstructs the exact dense exported contract.
    uint16_t slack(bool target,int shape,int source,int dest,int type) const {
        int slot=target?target_slot_[dest][type]:source_slot_[source][type];
        if(slot<0)return INF;
        return target?target_[target_offset(shape,source,dest)+slot]:source_[source_offset(shape,source,dest)+slot];
    }
    int signed_value(bool target,bool changed,int shape,int source,int dest,int type) const {
        if(!changed||!arch::dx[type]){
            int slot=target?target_slot_[dest][type]:source_slot_[source][type];if(slot<0)return 32767;
            int value=target?target_[target_offset(shape,source,dest)+slot]:source_[source_offset(shape,source,dest)+slot];
            return QUANTIZED?2*value:value;
        }
        int slot=target?target_changed_slot_[dest][type]:source_changed_slot_[source][type];if(slot<0)return 32767;
        int value=target?target_changed_[target_changed_offset(shape,source,dest)+slot]:source_changed_[source_changed_offset(shape,source,dest)+slot];
        return QUANTIZED?2*value:value;
    }
};
}
