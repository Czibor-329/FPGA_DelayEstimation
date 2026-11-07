// Independent full-array oracle plus frozen prototype winner/response checks.
#include "../src/ring/runtime/seed_chunks_vcore.hpp"
#include "../src/ring/runtime/hcore_load_fast/hcore.hpp"
#include "../src/ring/corner12.hpp"
#include "../src/components/endpoint/endpoint-exact.hpp"
#include "../src/components/forest/features2.hpp"
#include "../src/components/endpoint/envelope_runtime.hpp"
#include "../src/components/endpoint/axis_lazy56_runtime.hpp"
#include "../src/components/endpoint/endpoint_lazy120_runtime.hpp"
#include <fstream>
#include <iostream>
#include <sys/resource.h>
using endpoint_lazy120::require;
namespace {
constexpr int NS=208,NT=288,K=16;
struct Query {int32_t h,s,t,sc,tc,core;};
struct Result {int32_t delta,source,target,scert,tcert,sreads,treads,sfull,tfull,sempty,tempty;};
static_assert(sizeof(Query)==24&&sizeof(Result)==44);
struct Batch {int dx[512]{},dy[512]{},source_site[512]{},target_site[512]{},sp[512]{},tp[512]{},geo[512]{},valid[512]{},zero[512]{};};
std::array<int,NS> inverse;
int full_side(const uint8_t* c,bool target,int h,int s,int t,const dual150::ClassProfile& profile){
    int x=endpoint_lazy120::SHAPE[h][0],y=endpoint_lazy120::SHAPE[h][1];
    auto C=[&](int source,int dx,int dy,int dest){require(std::abs(dx)<=36&&std::abs(dy)<=36,"oracle child domain");return int(corner12::read(c,((size_t(source)*73+dx+36)*73+dy+36)*NT+dest));};
    int base=C(s,x,y,t),best=1000000;
    auto take=[&](int port,int type,int cost){
        if(!profile.net[type][0])return;
        int jump=profile.net[type][1]?(arch::dx[type]>0?14:arch::dx[type]<0?-14:0):0;
        int dx=x-arch::dx[type]-jump,dy=y-arch::dy[type];
        best=std::min(best,cost+(target?C(s,dx,dy,port):C(port,dx,dy,t))-base+int(profile.net[type][2]));
    };
    if(target){for(int j=0;j<coredata::counts[t];++j){int at=t*coredata::FAN_PAD+j,raw=inverse[coredata::indices[at]];take(coredata::dstmap[arch::net_from[raw]],arch::net_type[raw],coredata::costs[at]);}}
    else {int raw=inverse[s];for(int j=arch::offset[raw];j<arch::offset[raw+1];++j){auto a=arch::edges[j];if(arch::net_to[a.to]>=0)take(coredata::srcmap[arch::net_to[a.to]],arch::net_type[a.to],a.delay);}}
    return best==1000000?0:best;
}
unsigned oracle(const Batch& n,int i,const uint8_t* c,const dual150::Context& context){
    if(!n.valid[i]||n.zero[i])return 0;
    int h=-1;for(int j=0;j<120;++j)if(n.dx[i]==endpoint_lazy120::SHAPE[j][0]&&n.dy[i]==endpoint_lazy120::SHAPE[j][1])h=j;
    if(h<0)return 0;
    int ss=n.source_site[i],ts=n.target_site[i],s=n.sp[i],t=n.tp[i];
    if(unsigned(ss)>=66000||unsigned(ts)>=66000||unsigned(s)>=208||unsigned(t)>=288)return 0;
    int sx=ss%120,sy=ss/120,tx=ts%120,ty=ts/120;
    if(tx-sx!=n.dx[i]||ty-sy!=n.dy[i]||n.geo[i]!=std::abs(arch::gx[tx]-arch::gx[sx])+std::abs(arch::gy[ty]-arch::gy[sy]))return 0;
    int q=(n.dx[i]<0)+2*(n.dy[i]<0);unsigned sc=context.class_ids[q*66000+ss],tc=context.class_ids[(q+4)*66000+ts];
    return unsigned(std::max({0,full_side(c,false,h,s,t,context.profile[sc]),full_side(c,true,h,s,t,context.profile[tc])}));
}
}
int main(int argc,char**argv){try{
    require(argc==4&&std::string(argv[1])=="-in","usage: lazy120-test -in prototype_directory assets_directory");
    std::string reference=argv[2],assets=argv[3];
    inverse.fill(-1);for(int p=0;p<arch::NP;++p)if(coredata::srcmap[p]>=0)inverse[coredata::srcmap[p]]=p;
    for(int h=0;h<120;++h){auto d=endpoint_lazy120::SHAPE[h];require(endpoint_lazy120::shape_for(d[0],d[1])==h,"lazy120 shape order/uniqueness");}
    for(int h=0;h<64;++h)require(endpoint_lazy120::SHAPE[h]==endpoint_envelope::SHAPE[h],"Q64 shape prefix changed");
    for(int h=0;h<56;++h)require(endpoint_lazy120::SHAPE[h+64]==endpoint_axis56::SHAPE[h],"axis56 shape suffix changed");
    require(endpoint_lazy120::shape_for(0,0)<0&&endpoint_lazy120::shape_for(0,25)<0&&endpoint_lazy120::shape_for(13,0)<0,"shape boundary");
    std::vector<uint8_t> packed(corner12::PACKED_BYTES+corner12::GUARD_BYTES);
    {corepack::Tables v;v.load(assets,"_q2",false);hcorepack_fast::Tables h;h.load(assets,48,4,false,true);corner12::load_expand(assets+"/corner_core36_q2_r12_escape.pack",v,h,packed.data());}
    endpoint_distill::Features features;dual150::Context context(features.class_ids(),features.groups,features.class_ids());
    endpoint_lazy120::Tables tables(packed.data(),context);
    std::ifstream wf(reference+"/winner.u8",std::ios::binary);require(bool(wf),"winner input");
    std::vector<uint8_t> winner(tables.winners().size());wf.read(reinterpret_cast<char*>(winner.data()),winner.size());
    require(bool(wf)&&winner==tables.winners()&&wf.peek()==std::char_traits<char>::eof(),"full winner bytes mismatch");
    uint64_t profiles=0;for(size_t c=0;c<context.profile.size();++c){
        require(tables.profile(c).changed==context.profile[c].change_mask,"profile changed mismatch");
        for(int k=0;k<K;++k){unsigned fee=context.profile[c].net[k][0]?context.profile[c].net[k][2]:65535;require(tables.profile(c).fee[k]==fee,"profile valid/fee mismatch");++profiles;}
    }
    std::ifstream qf(reference+"/queries.bin",std::ios::binary),rf(reference+"/responses.bin",std::ios::binary);require(bool(qf)&&bool(rf),"prototype query/response inputs");
    uint64_t count=0,positive=0,negative=0,certificates=0,reads=0;Query q;Result r;
    while(qf.read(reinterpret_cast<char*>(&q),sizeof(q))){
        require(bool(rf.read(reinterpret_cast<char*>(&r),sizeof(r))),"prototype response truncated");
        require(tables.baseline(q.h,q.s,q.t)==q.core,"query C mismatch");
        auto a=tables.audit_side(false,q.h,q.s,q.t,tables.profile(q.sc)),b=tables.audit_side(true,q.h,q.s,q.t,tables.profile(q.tc));
        require(a.positive==std::max(0,r.source)&&b.positive==std::max(0,r.target),"prototype side response mismatch");
        require(a.certificate==bool(r.scert)&&b.certificate==bool(r.tcert)&&a.reads==r.sreads&&b.reads==r.treads,"prototype certificate/read count mismatch");
        require(full_side(packed.data(),false,q.h,q.s,q.t,context.profile[q.sc])==r.source&&full_side(packed.data(),true,q.h,q.s,q.t,context.profile[q.tc])==r.target,"independent full oracle mismatch");
        require(tables.response(q.h,q.s,q.t,q.sc,q.tc)==unsigned(r.delta),"prototype combined delta mismatch");
        require(a.reads<=26&&b.reads<=24,"read bound");++count;positive+=r.delta>0;negative+=r.source<0||r.target<0;certificates+=a.certificate+b.certificate;reads+=a.reads+b.reads;
    }
    require(qf.eof()&&qf.gcount()==0&&rf.peek()==std::char_traits<char>::eof()&&count==629544,"prototype record count");
    for(bool target:{false,true}){
        endpoint_lazy120::Profile p;auto empty=tables.audit_side(target,119,207,287,p);require(empty.positive==0&&empty.empty&&empty.reads==0&&!empty.certificate,"all-invalid empty side");
        p.fee.fill(1);auto one=tables.audit_side(target,119,207,287,p);require(one.positive==1&&!one.certificate&&one.reads>0,"fee-one complete bounded min");
        p.fee.fill(0);auto zero=tables.audit_side(target,119,207,287,p);require(zero.positive==0&&zero.certificate&&zero.reads==0,"ordinary winner zero certificate");
    }
    // Actual prototype queries have no negative signed side. Exercise the
    // signed branch separately with a deliberately synthetic single-type
    // changed, fee-free profile; it is not an accuracy observation.
    unsigned synthetic_negative=0;
    for(int h=0;h<120&&!synthetic_negative;++h)for(int s=0;s<16&&!synthetic_negative;++s)
    for(int t=0;t<32&&!synthetic_negative;++t)for(int k=0;k<K&&!synthetic_negative;++k)if(arch::dx[k]){
        dual150::ClassProfile oracle_profile;oracle_profile.net[k]={1,1,0};
        for(bool target:{false,true})if(full_side(packed.data(),target,h,s,t,oracle_profile)<0){
            endpoint_lazy120::Profile p;p.fee[k]=0;p.changed=uint16_t(1u<<k);
            auto actual=tables.audit_side(target,h,s,t,p);
            require(actual.positive==0&&actual.reads>0&&!actual.certificate&&!actual.empty,"negative candidate early stop");
            ++synthetic_negative;break;
        }
    }
    require(synthetic_negative>0,"missing synthetic signed-negative coverage");
    Batch n;uint64_t gate_queries=0;
    for(int round=0;round<120;++round){
        for(int i=0;i<512;++i){
            auto d=endpoint_lazy120::SHAPE[(i+round)%120];int sx=13+(i*37+round*13)%94,sy=25+(i*97+round*31)%500;
            n.dx[i]=d[0];n.dy[i]=d[1];n.source_site[i]=sy*120+sx;n.target_site[i]=(sy+d[1])*120+sx+d[0];n.sp[i]=(i*47+round*19)%NS;n.tp[i]=(i*79+round*23)%NT;
            n.geo[i]=std::abs(arch::gx[sx+d[0]]-arch::gx[sx])+std::abs(arch::gy[sy+d[1]]-arch::gy[sy]);n.valid[i]=routing::exists(sx,sy)&&routing::exists(sx+d[0],sy+d[1])?-1:0;n.zero[i]=0;
            if(round>0)switch(i%13){case 0:n.valid[i]=0;break;case 1:n.zero[i]=-1;break;case 2:++n.geo[i];break;case 3:n.dx[i]=31;break;case 4:++n.target_site[i];break;case 5:n.source_site[i]=-1;break;case 6:n.sp[i]=NS;break;case 7:n.dx[i]=0;n.dy[i]=12;break;}
            if(i==511){n.dx[i]=0;n.dy[i]=24;n.source_site[i]=200*120+50;n.target_site[i]=224*120+50;n.sp[i]=207;n.tp[i]=287;n.geo[i]=std::abs(arch::gy[224]-arch::gy[200]);n.valid[i]=-1;n.zero[i]=0;}
        }
        std::array<unsigned,512> expected;for(int i=0;i<512;++i){expected[i]=oracle(n,i,packed.data(),context);require(tables.delta(n,i)==expected[i],"scalar gate response");++gate_queries;}
        for(size_t length:{size_t(0),size_t(1),size_t(7),size_t(8),size_t(9),size_t(255),size_t(256),size_t(257),size_t(511),size_t(512)}){
            int values[512];std::fill(values,values+512,123);uint64_t sum=0;for(size_t i=0;i<length;++i)sum+=expected[i];
            require(tables.apply(n,length,values)==sum,"lazy120 checksum");for(size_t i=0;i<512;++i)require(values[i]==123+int(i<length?expected[i]:0),"lazy120 SIMD/tail bounds");
        }
    }
    require(positive&&certificates,"missing response coverage");rusage usage;getrusage(RUSAGE_SELF,&usage);
    std::cout<<"{\"passed\":true,\"winner_bytes_compared\":"<<winner.size()<<",\"minimum_checks\":"<<tables.minimum_checks<<",\"profile_fields\":"<<profiles<<",\"prototype_queries\":"<<count<<",\"positive_queries\":"<<positive<<",\"negative_sides_queries\":"<<negative<<",\"synthetic_negative_branches\":"<<synthetic_negative<<",\"certificates\":"<<certificates<<",\"candidate_reads\":"<<reads<<",\"gate_tail_queries\":"<<gate_queries<<",\"data_bytes\":"<<tables.data_bytes()<<",\"peak_rss_bytes\":"<<uint64_t(usage.ru_maxrss)*1024<<"}\n";
}catch(const std::exception&e){std::cerr<<e.what()<<'\n';return 1;}}
