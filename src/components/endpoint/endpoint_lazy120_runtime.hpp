#pragma once
// Registered exact 120-shape replacement for Q64+axis56 responses.
// This candidate never constructs or applies the Q64 vector envelope.
// Architecture adjacency is flattened only during construction. Queries use
// bounded arrays of at most 26/24 one-level Arc-C algebraic candidates.
#include "../../ring/corner12.hpp"
#include "../../architecture/topology.hpp"
#include <array>
#include <algorithm>
#include <cstdint>
#include <immintrin.h>
#include <stdexcept>
#include <vector>
#ifdef RING_ENDPOINT_LAZY120_FROZEN_WINNERS
#include "lazy120_frozen_winners.hpp"
#endif

namespace endpoint_lazy120 {
inline constexpr int NS=208,NT=288,K=16,SITES=66000,SHAPES=120;
inline constexpr int FIRST_MAX=26,LAST_MAX=24,INF=1000000;
inline constexpr uint16_t INVALID_FEE=65535;
inline constexpr size_t SOURCE_VALUES=73*73*NT;
inline constexpr bool q64_axis(int x,int y) {
    int a=x<0?-x:x,b=y<0?-y:y;
    return (!y&&(a==1||a==2||a==4||a==10))||(!x&&(b==1||b==2||b==4||b==12));
}
inline constexpr auto SHAPE=[] {
    std::array<std::array<int,2>,SHAPES> result{};int n=0;
    for(int x=-1;x<=1;++x)for(int y=-1;y<=1;++y)if(x||y)result[n++]={x,y};
    for(auto d:std::array<std::array<int,2>,6>{{{4,12},{2,4},{4,2},{8,4},{8,16},{12,8}}})
        for(int sx:{-1,1})for(int sy:{-1,1})result[n++]={sx*d[0],sy*d[1]};
    for(int length:{2,4,10}){result[n++]={-length,0};result[n++]={length,0};}
    for(int length:{2,4,12}){result[n++]={0,-length};result[n++]={0,length};}
    for(auto d:std::array<std::array<int,2>,5>{{{1,2},{2,1},{1,4},{4,1},{4,4}}})
        for(int sx:{-1,1})for(int sy:{-1,1})result[n++]={sx*d[0],sy*d[1]};
    for(int x=-12;x<=12;++x)if(x&&!q64_axis(x,0))result[n++]={x,0};
    for(int y=-24;y<=24;++y)if(y&&!q64_axis(0,y))result[n++]={0,y};
    return result;
}();
#ifdef RING_ENDPOINT_LAZY120_FROZEN_WINNERS
static_assert(endpoint_lazy120_frozen::same_shapes(SHAPE),"frozen L120 shape order changed");
#endif
inline int shape_for(int x,int y) {
    if(x < -12 || x > 12 || y < -24 || y > 24)return -1;
    static constexpr auto indices=[] {
        std::array<uint8_t,25*49> a{};
        for(int h=0;h<SHAPES;++h)a[(SHAPE[h][0]+12)*49+SHAPE[h][1]+24]=uint8_t(h+1);
        return a;
    }();
    return int(indices[(x+12)*49+y+24])-1;
}
inline void require(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
struct Candidate {int16_t port=-1;uint16_t cost=0;uint8_t type=0;};
static_assert(sizeof(Candidate)==6,"lazy120 candidate footprint");
struct Profile {
    std::array<uint16_t,K> fee=[] {std::array<uint16_t,K> a{};a.fill(INVALID_FEE);return a;}();
    uint16_t changed=0; bool restricted=false;
};
struct SideAudit {int positive=0,reads=0;bool certificate=false,empty=false;};

class Tables {
    const uint8_t* core_;
    const uint16_t* class_ids_;
    std::array<std::array<Candidate,FIRST_MAX>,NS> first_;
    std::array<std::array<Candidate,LAST_MAX>,NT> last_;
    std::array<std::array<std::array<uint32_t,K>,2>,SHAPES> child_{};
    std::array<uint32_t,SHAPES> root_{};
    std::vector<uint8_t> winner_;
    std::vector<Profile> profile_;
    std::array<std::array<int32_t,K>,2> child_step_{};
    std::array<uint8_t,53*49> nearby_{};
    static int nearby_index(int dx,int dy) { return (dx+26)*49+dy+24; }

    template<bool Source,size_t Bound>
    int near_side(const std::array<Candidate,Bound>& candidates,const Profile& p,
                  int dx,uint32_t point,int s,int t,int base) const {
        if (!p.restricted || (std::abs(dx)>12 && p.changed)) return 0;
        int best=INF;
        for (const auto& a:candidates) {
            if (a.port<0) break;
            const auto fee=p.fee[a.type];
            if(fee==INVALID_FEE) continue;
            const auto child=point+child_step_[(p.changed>>a.type)&1][a.type];
            const int value=a.cost+fee+(Source?read(a.port,child,t):read(s,child,a.port));
            if(value<=base) return 0;
            best=std::min(best,value);
        }
        return best==INF?0:std::max(0,best-base);
    }

    static size_t row(int h,int s,int t){return (size_t(h)*NS+s)*NT+t;}
    int read(int s,uint32_t point,int t) const {
        return corner12::read(core_,size_t(s)*SOURCE_VALUES+point+size_t(t));
    }
    template<bool Source,bool Audit=false,size_t Bound>
    int side(const std::array<Candidate,Bound>& candidates,const Profile& p,
             int winner,int h,int s,int t,int baseline,SideAudit* audit=nullptr) const {
        // The saved ordinary winner is a real zero candidate when still valid,
        // unchanged and fee-free. This proves only that the positive part is 0.
        const bool certificate=p.fee[winner]==0&&!(p.changed&(1u<<winner));
        if constexpr(Audit)audit->certificate=certificate;
        if(certificate)return 0;
        int best=INF;
        for(const auto& a:candidates){
            if(a.port<0||p.fee[a.type]==INVALID_FEE)continue;
            uint32_t point=child_[h][(p.changed>>a.type)&1][a.type];
            int value=int(a.cost)+(Source?read(a.port,point,t):read(s,point,a.port))
                      -baseline+int(p.fee[a.type]);
            if constexpr(Audit)++audit->reads;
            best=std::min(best,value);
            if(best<=0)return 0;
        }
        if constexpr(Audit)audit->empty=best==INF;
        return best==INF?0:best;
    }

  public:
    uint64_t minimum_checks=0;
    template<class Context>
    Tables(const uint8_t* packed_core,const Context& context)
        :core_(packed_core),class_ids_(context.class_ids),winner_(size_t(SHAPES)*NS*NT),profile_(context.profile.size()) {
        for(auto b:arch::blocks){require(!b.vc,"lazy120 vertical change unsupported");if(b.hc)require(b.right-b.left+1==14&&b.hcost==292,"lazy120 block contract");}
        std::array<int,NS> inverse;inverse.fill(-1);
        for(int p=0;p<arch::NP;++p)if(coredata::srcmap[p]>=0){
            int s=coredata::srcmap[p];require(s<NS&&inverse[s]<0,"lazy120 ambiguous source inverse");inverse[s]=p;
        }
        int total_first=0,total_last=0;
        for(int s=0;s<NS;++s){
            int raw=inverse[s],count=0;require(raw>=0,"lazy120 missing source inverse");
            for(int j=arch::offset[raw];j<arch::offset[raw+1];++j){
                auto arc=arch::edges[j];if(arch::net_to[arc.to]<0)continue;
                int p=coredata::srcmap[arch::net_to[arc.to]],k=arch::net_type[arc.to];
                require(count<FIRST_MAX&&p>=0&&p<160&&k>=0&&k<K&&unsigned(arc.delay)<65535,"lazy120 first candidate contract");
                first_[s][count++]={int16_t(p),uint16_t(arc.delay),uint8_t(k)};
            }
            total_first+=count;
        }
        for(int t=0;t<NT;++t){
            int count=coredata::counts[t];require(count<=LAST_MAX,"lazy120 last candidate bound");
            for(int j=0;j<count;++j){
                int at=t*coredata::FAN_PAD+j,p=coredata::indices[at];require(p>=0&&p<160,"lazy120 last input mapping");
                int raw=inverse[p],previous=arch::net_from[raw],k=arch::net_type[raw];
                require(previous>=0&&k>=0&&k<K,"lazy120 incoming net mapping");
                int target=coredata::dstmap[previous],cost=coredata::costs[at];
                require(target>=0&&target<NT&&unsigned(cost)<65535,"lazy120 previous output mapping");
                last_[t][j]={int16_t(target),uint16_t(cost),uint8_t(k)};
            }
            total_last+=count;
        }
        require(total_first==3968&&total_last==5824,"lazy120 architecture candidate counts");
        for(int x=-26;x<=26;++x)for(int y=-24;y<=24;++y){
            int best=100000,best_index=0;
            for(int h=0;h<SHAPES;++h){
                const int ex=std::abs(SHAPE[h][0]-x),ey=std::abs(SHAPE[h][1]-y);
                const int cost=(ex+ey) + (ex%10!=0)*8 + (ey%12!=0)*8
                    + ((x>0)!=(SHAPE[h][0]>0))*4 + ((y>0)!=(SHAPE[h][1]>0))*4;
                if(cost<best){best=cost;best_index=h;}
            }
            nearby_[nearby_index(x,y)]=uint8_t(best_index);
        }
        for(int change=0;change<2;++change) for(int k=0;k<K;++k){
            const int jump=change*(arch::dx[k]>0?14:arch::dx[k]<0?-14:0);
            child_step_[change][k]=(-73*(arch::dx[k]+jump)-arch::dy[k])*NT;
        }
        auto point=[](int x,int y){require(std::abs(x)<=36&&std::abs(y)<=36,"lazy120 child outside C domain");return uint32_t(((x+36)*73+y+36)*NT);};
        for(int h=0;h<SHAPES;++h){
            int x=SHAPE[h][0],y=SHAPE[h][1];root_[h]=point(x,y);
            for(int c=0;c<2;++c)for(int k=0;k<K;++k){
                int jump=c*(arch::dx[k]>0?14:arch::dx[k]<0?-14:0);
                child_[h][c][k]=point(x-arch::dx[k]-jump,y-arch::dy[k]);
            }
        }
#ifdef RING_ENDPOINT_LAZY120_FROZEN_WINNERS
        // Full winner/ordinary-closure proof is inherited from the frozen
        // model asset audit. This branch does not rerun those min checks.
        endpoint_lazy120_frozen::decode(winner_.data(),winner_.size());
#else
        // Exactly the prototype's static scan order: update only on strict <.
        // Packed C already contains the direct center alternative.
        for(int h=0;h<SHAPES;++h)for(int s=0;s<NS;++s)for(int t=0;t<NT;++t){
            int sm=INF,tm=INF,sw=-1,tw=-1,base=read(s,root_[h],t);
            for(const auto& a:first_[s])if(a.port>=0){int v=a.cost+read(a.port,child_[h][0][a.type],t);if(v<sm){sm=v;sw=a.type;}}
            for(const auto& a:last_[t])if(a.port>=0){int v=a.cost+read(s,child_[h][0][a.type],a.port);if(v<tm){tm=v;tw=a.type;}}
            require(sm==base&&tm==base&&sw>=0&&tw>=0,"lazy120 unconditional min differs from C: reject fixed120");
            winner_[row(h,s,t)]=uint8_t(sw|(tw<<4));++minimum_checks;
        }
#endif
        // Original class IDs, never endpoint-median's gated classes. The full
        // per-type profiles are derived once; routing::hop is startup-only.
        std::vector<uint8_t> done(profile_.size(),0);
        for(int sideq=0;sideq<8;++sideq)for(int site=0;site<SITES;++site){
            int x=site%120,y=site/120;if(!routing::exists(x,y))continue;
            unsigned c=class_ids_[sideq*SITES+site];require(c<profile_.size(),"lazy120 class range");
            if(done[c])continue;done[c]=1;
            bool reverse=sideq>=4;int q=sideq&3;
            int xs=((q&1)?-1:1)*(reverse?-1:1),ys=((q&2)?-1:1)*(reverse?-1:1);
            unsigned valid=0,changed=0;
            for(int k=0;k<K;++k){
                auto hop=routing::hop(x,y,k,reverse);if(!hop.valid())continue;
                valid|=1u<<k;int sign=reverse?-1:1;
                if(hop.x-x!=sign*arch::dx[k]||hop.y-y!=sign*arch::dy[k])changed|=1u<<k;
                int fee=int(hop.delay)-xs*(arch::gx[hop.x]-arch::gx[x])-ys*(arch::gy[hop.y]-arch::gy[y]);
                require(fee>=0&&fee<INVALID_FEE,"lazy120 reduced fee range");profile_[c].fee[k]=uint16_t(fee);
            }
            require(valid==unsigned(context.profile[c].valid_mask)&&changed==unsigned(context.profile[c].change_mask)&&!(changed&0x0ff0),"lazy120 physical profile contract");
            profile_[c].changed=uint16_t(changed);
            profile_[c].restricted = valid != 65535 || changed || context.profile[c].max_fee > 0;
        }
    }
    unsigned response(int h,int s,int t,unsigned sc,unsigned tc) const {
        unsigned wins=winner_[row(h,s,t)];const auto& a=profile_[sc];const auto& b=profile_[tc];
        bool azero=a.fee[wins&15]==0&&!(a.changed&(1u<<(wins&15)));
        bool bzero=b.fee[wins>>4]==0&&!(b.changed&(1u<<(wins>>4)));
        if(azero&&bzero)return 0;
        int baseline=read(s,root_[h],t);
        int sv=azero?0:side<true>(first_[s],a,wins&15,h,s,t,baseline);
        int tv=bzero?0:side<false>(last_[t],b,wins>>4,h,s,t,baseline);
        return unsigned(std::max(sv,tv));
    }
    template<class Normalized>
    unsigned delta(const Normalized& n,size_t i,int prediction) const {
        if(!n.valid[i]||n.zero[i])return 0;
        int dx=n.dx[i],dy=n.dy[i],h=shape_for(dx,dy);
        if(h<0 && ((!dx && !dy) || std::abs(dx)>RING_WIDE_RADIUS_X || std::abs(dy)>RING_WIDE_RADIUS_Y))return 0;
        int ss=n.source_site[i],ts=n.target_site[i],s=n.sp[i],t=n.tp[i];
        if(unsigned(ss)>=SITES||unsigned(ts)>=SITES||unsigned(s)>=NS||unsigned(t)>=NT)return 0;
        int sx=ss%120,sy=ss/120,tx=ts%120,ty=ts/120;
        if(tx-sx!=dx||ty-sy!=dy)return 0;
        if(n.geo[i]!=std::abs(arch::gx[tx]-arch::gx[sx])+std::abs(arch::gy[ty]-arch::gy[sy]))return 0;
        return physical_delta(dx,dy,ss,ts,s,t,n.geo[i],prediction);
    }
    unsigned physical_delta(int dx,int dy,int ss,int ts,int s,int t,int geo,int prediction)const {
        int h=shape_for(dx,dy);
        int q=(dx<0)|((dy<0)<<1);unsigned sc=class_ids_[q*SITES+ss],tc=class_ids_[(q+4)*SITES+ts];
        if(sc>=profile_.size()||tc>=profile_.size())return 0;
        // Both unrestricted endpoint profiles have identically zero response.
        // Check before loading the large winner table, including the 120 shapes.
        if(!profile_[sc].restricted && !profile_[tc].restricted)return 0;
        if(h>=0)return response(h,s,t,sc,tc);
        const auto &pa=profile_[sc],&pb=profile_[tc];
        if(!pa.restricted && !pb.restricted)return 0;
        const auto wins = winner_[row(nearby_[nearby_index(dx,dy)],s,t)];
        const auto uncertified=[](const Profile& p,unsigned type){
            return p.fee[type]!=0 || bool(p.changed&(1u<<type));
        };
        #ifdef SPRINT_WIDE_FULL
        const bool check_a=pa.restricted,check_b=pb.restricted;
#else
        const bool check_a=uncertified(pa,wins&15), check_b=uncertified(pb,wins>>4);
#endif
        if(!check_a && !check_b)return 0;
        const uint32_t point=uint32_t(((dx+36)*73+dy+36)*NT);
        const int base=read(s,point,t);
        const int ds=check_a?near_side<true>(first_[s],pa,dx,point,s,t,base):0;
        const int dt=check_b?near_side<false>(last_[t],pb,dx,point,s,t,base):0;
        const int boost=std::max(ds,dt);
        return boost?unsigned(std::max(0,base+geo+boost-prediction)):0;
    }
    template<class Normalized>
    uint64_t apply(const Normalized& n,size_t count,int* values) const {
        const auto z=_mm256_setzero_si256(),xb=_mm256_set1_epi32(std::max(12,RING_WIDE_RADIUS_X)+1),yb=_mm256_set1_epi32(std::max(24,RING_WIDE_RADIUS_Y)+1),ones=_mm256_set1_epi32(-1);
        uint64_t added=0;size_t i=0;
        for(;i+8<=count;i+=8){
            auto dx=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(n.dx+i)),dy=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(n.dy+i));
            auto nonzero=_mm256_xor_si256(_mm256_cmpeq_epi32(_mm256_or_si256(dx,dy),z),ones);
            auto bounds=_mm256_and_si256(_mm256_cmpgt_epi32(xb,_mm256_abs_epi32(dx)),_mm256_cmpgt_epi32(yb,_mm256_abs_epi32(dy)));
            auto valid=_mm256_xor_si256(_mm256_cmpeq_epi32(_mm256_loadu_si256(reinterpret_cast<const __m256i*>(n.valid+i)),z),ones);
            auto zero=_mm256_xor_si256(_mm256_cmpeq_epi32(_mm256_loadu_si256(reinterpret_cast<const __m256i*>(n.zero+i)),z),ones);
            auto mask=_mm256_and_si256(_mm256_and_si256(nonzero,bounds),_mm256_andnot_si256(zero,valid));
            unsigned lanes=unsigned(_mm256_movemask_ps(_mm256_castsi256_ps(mask)));
            while(lanes){unsigned lane=__builtin_ctz(lanes);lanes&=lanes-1;unsigned d=delta(n,i+lane,values[i+lane]);values[i+lane]+=int(d);added+=d;}
        }
        for(;i<count;++i){unsigned d=delta(n,i,values[i]);values[i]+=int(d);added+=d;}
        return added;
    }
    size_t data_bytes() const {return winner_.size()+profile_.size()*sizeof(Profile)+sizeof(first_)+sizeof(last_)+sizeof(child_)+sizeof(root_);}
    const std::vector<uint8_t>& winners() const {return winner_;}
    const Profile& profile(size_t c) const {return profile_[c];}
    int baseline(int h,int s,int t) const {return read(s,root_[h],t);}
    SideAudit audit_side(bool target,int h,int s,int t,const Profile& p) const {
        SideAudit result;unsigned wins=winner_[row(h,s,t)];int base=read(s,root_[h],t);
        result.positive=target?side<false,true>(last_[t],p,wins>>4,h,s,t,base,&result):side<true,true>(first_[s],p,wins&15,h,s,t,base,&result);
        return result;
    }
};
}
