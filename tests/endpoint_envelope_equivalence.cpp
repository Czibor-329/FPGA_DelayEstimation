// Compare production ragged storage to independently exported dense candidate
// vectors. This test uses architecture assets only, never golden labels.
#include "../src/ring/runtime/seed_chunks_vcore.hpp"
#include "../src/ring/runtime/hcore_load_fast/hcore.hpp"
#include "../src/ring/corner12.hpp"
#include "../src/components/endpoint/endpoint-exact.hpp"
#include "../src/components/forest/features2.hpp"
#include "../src/components/endpoint/envelope_runtime.hpp"
#include <fstream>
#include <iostream>
#include <sys/mman.h>
#include <unistd.h>
#include <sys/resource.h>
using endpoint_envelope::require;
namespace {
constexpr int NS=208,NT=288,K=16;
constexpr size_t N=endpoint_envelope::SHAPES*NS*NT*K;
// Dense audit files are decoded i16 views even when production stores i8 q.
using Value=std::conditional_t<endpoint_envelope::CHANGED,int16_t,uint16_t>;
std::vector<Value> read(const std::string& path){
    std::ifstream f(path,std::ios::binary|std::ios::ate);require(bool(f),"missing dense vector");
    require(size_t(f.tellg())==2*N,"dense vector size");f.seekg(0);
    std::vector<Value> a(N);f.read(reinterpret_cast<char*>(a.data()),N*2);require(bool(f),"dense read");return a;
}
struct Batch {int dx[512]{},dy[512]{},source_site[512]{},target_site[512]{},sp[512]{},tp[512]{},geo[512]{},valid[512]{},zero[512]{};};
unsigned oracle(const Batch& n,size_t i,const dual150::Context& c,const std::vector<Value>& s,const std::vector<Value>& t,const std::vector<Value>& sj,const std::vector<Value>& tj){
    if(!n.valid[i]||n.zero[i])return 0;
    int shape=-1;for(int h=0;h<endpoint_envelope::SHAPES;++h)if(n.dx[i]==endpoint_envelope::SHAPE[h][0]&&n.dy[i]==endpoint_envelope::SHAPE[h][1])shape=h;
    if(shape<0)return 0;
    int ss=n.source_site[i],ts=n.target_site[i],sp=n.sp[i],tp=n.tp[i];
    if(unsigned(ss)>=66000||unsigned(ts)>=66000||unsigned(sp)>=208||unsigned(tp)>=288)return 0;
    int sx=ss%120,sy=ss/120,tx=ts%120,ty=ts/120;
    if(tx-sx!=n.dx[i]||ty-sy!=n.dy[i]||n.geo[i]-std::abs(arch::gx[tx]-arch::gx[sx])-std::abs(arch::gy[ty]-arch::gy[sy]))return 0;
    int q=(n.dx[i]<0)+2*(n.dy[i]<0);auto sc=c.class_ids[q*66000+ss],tc=c.class_ids[(q+4)*66000+ts];
    if constexpr(!endpoint_envelope::CHANGED)if(c.profile[sc].change_mask||c.profile[tc].change_mask)return 0;
    size_t row=((shape*NS+sp)*NT+tp)*K;
    auto one=[&](const std::vector<Value>& data,const std::vector<Value>& changed,int cls){
        int best=1000000;for(int k=0;k<K;++k){
            int value=data[row+k];if constexpr(endpoint_envelope::CHANGED)if(c.profile[cls].net[k][1])value=changed[row+k];
            if(c.profile[cls].net[k][0]&&value!=(endpoint_envelope::CHANGED?32767:65535))
                best=std::min(best,value+int(c.profile[cls].net[k][2]));
        }
        return best==1000000?0:best;
    };
    return unsigned(std::max({0,one(s,sj,sc),one(t,tj,tc)}));
}
void response_guards(){
    require(endpoint_envelope::quantize(-256)==-128&&endpoint_envelope::quantize(-255)==-128&&
            endpoint_envelope::quantize(-209)==-105&&endpoint_envelope::quantize(-1)==-1&&
            endpoint_envelope::quantize(1)==0&&endpoint_envelope::quantize(253)==126&&
            endpoint_envelope::quantize(254)==127&&endpoint_envelope::quantize(668)==127,"q2 floor/cap boundaries");
    bool rejected=false;try{(void)endpoint_envelope::quantize(-257);}catch(const std::runtime_error&){rejected=true;}
    require(rejected,"q2 lower overflow must reject");
    size_t page=size_t(sysconf(_SC_PAGESIZE));void* memory=mmap(nullptr,2*page,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    require(memory!=MAP_FAILED,"guard allocation");require(mprotect(static_cast<char*>(memory)+page,page,PROT_NONE)==0,"guard protection");
    auto* a=reinterpret_cast<uint16_t*>(static_cast<char*>(memory)+page-32);uint16_t fee[16];
    std::fill(a,a+16,65535);std::fill(fee,fee+16,0);require(endpoint_envelope::Tables::response(a,fee)==0,"all INF response");
    std::fill(a,a+16,0);std::fill(fee,fee+16,65535);require(endpoint_envelope::Tables::response(a,fee)==0,"all invalid response");
    a[0]=65530;fee[0]=30;require(endpoint_envelope::Tables::response(a,fee)==0,"saturated INF response");
    a[15]=17;fee[15]=2;require(endpoint_envelope::Tables::response(a,fee)==19,"last readable lane");
    a[15]=0;fee[15]=0;require(endpoint_envelope::Tables::response(a,fee)==0,"zero response");munmap(memory,2*page);
    int16_t signed_values[16];std::fill(signed_values,signed_values+16,-209);std::fill(fee,fee+16,65535);
    auto response=[&]{return endpoint_envelope::Tables::reduce_signed(_mm256_loadu_si256(reinterpret_cast<const __m256i*>(signed_values)),_mm256_loadu_si256(reinterpret_cast<const __m256i*>(fee)));};
    require(response()==0,"signed empty response");fee[15]=2;require(response()==-207,"signed negative value must survive min");
    signed_values[15]=668;fee[15]=32766;require(response()==33434,"signed candidate must add in int32");
    fee[0]=0;signed_values[0]=17;require(response()==17,"invalid negatives must not win");
}
}
int main(int argc,char**argv){try{
    require(argc==4&&std::string(argv[1])=="-in","usage: test -in dense_directory assets_directory");
    std::string dense=argv[2],assets=argv[3];response_guards();
    std::vector<uint8_t> packed(corner12::PACKED_BYTES+corner12::GUARD_BYTES);
    {corepack::Tables v;v.load(assets,"_q2",false);hcorepack_fast::Tables h;h.load(assets,48,4,false,true);
     corner12::load_expand(assets+"/corner_core36_q2_r12_escape.pack",v,h,packed.data());}
    endpoint_distill::Features features;dual150::Context context(features.class_ids(),features.groups,features.class_ids());
    endpoint_envelope::Tables tables([&](int s,int x,int y,int t){return corner12::read(packed.data(),((size_t(s)*73+x+36)*73+y+36)*NT+t);},context);
    auto source=read(dense+(endpoint_envelope::CHANGED?"/source_nominal.i16":"/source_slack.u16"));
    auto target=read(dense+(endpoint_envelope::CHANGED?"/target_nominal.i16":"/target_bellman_slack.u16"));
    std::vector<Value> source_changed,target_changed;
    if constexpr(endpoint_envelope::CHANGED){source_changed=read(dense+"/source_changed.i16");target_changed=read(dense+"/target_changed.i16");}
    uint64_t checks=0,negative=0;
    for(int h=0;h<endpoint_envelope::SHAPES;++h)for(int s=0;s<NS;++s)for(int t=0;t<NT;++t)for(int k=0;k<K;++k){
        size_t r=((h*NS+s)*NT+t)*K+k;
        if constexpr(endpoint_envelope::CHANGED){
            require(tables.signed_value(false,false,h,s,t,k)==source[r],"source ordinary mismatch");
            require(tables.signed_value(true,false,h,s,t,k)==target[r],"target ordinary mismatch");
            require(tables.signed_value(false,true,h,s,t,k)==source_changed[r],"source changed mismatch");
            require(tables.signed_value(true,true,h,s,t,k)==target_changed[r],"target changed mismatch");checks+=4;
            negative+=source_changed[r]<0;negative+=target_changed[r]<0;
        }else{
            require(tables.slack(false,h,s,t,k)==source[r],"source ragged/dense mismatch");
            require(tables.slack(true,h,s,t,k)==target[r],"target ragged/dense mismatch");checks+=2;
        }
    }
    uint64_t query_checks=0,nonzero=0;Batch n;
    for(int round=0;round<48;++round){
        for(int i=0;i<512;++i){
            int h=(i+round)%endpoint_envelope::SHAPES,dx=endpoint_envelope::SHAPE[h][0],dy=endpoint_envelope::SHAPE[h][1];
            int sx=13+(i*37+round*13)%94,sy=17+(i*97+round*31)%516;
            if(round==0){sx=109;sy=548;dx=1;dy=1;}
            n.dx[i]=dx;n.dy[i]=dy;n.source_site[i]=sy*120+sx;n.target_site[i]=(sy+dy)*120+sx+dx;
            n.sp[i]=(i*47+round*19)%NS;n.tp[i]=(i*79+round*23)%NT;
            n.geo[i]=std::abs(arch::gx[sx+dx]-arch::gx[sx])+std::abs(arch::gy[sy+dy]-arch::gy[sy]);
            n.valid[i]=routing::exists(sx,sy)&&routing::exists(sx+dx,sy+dy)?-1:0;n.zero[i]=0;
            if(round>0)switch(i%13){case 0:n.valid[i]=0;break;case 1:n.zero[i]=-1;break;case 2:++n.geo[i];break;case 3:n.dx[i]=31;break;case 4:++n.target_site[i];break;case 5:n.source_site[i]=-1;break;case 6:n.sp[i]=NS;break;}
            if(i==511){h=endpoint_envelope::SHAPES-1;dx=endpoint_envelope::SHAPE[h][0];dy=endpoint_envelope::SHAPE[h][1];
                n.dx[i]=dx;n.dy[i]=dy;n.sp[i]=NS-1;n.tp[i]=NT-1;n.source_site[i]=200*120+50;n.target_site[i]=(200+dy)*120+50+dx;
                n.geo[i]=std::abs(arch::gx[50+dx]-arch::gx[50])+std::abs(arch::gy[200+dy]-arch::gy[200]);n.valid[i]=-1;n.zero[i]=0;}
        }
        std::array<unsigned,512> expected;
        for(int i=0;i<512;++i){expected[i]=oracle(n,i,context,source,target,source_changed,target_changed);require(tables.delta(n,i)==expected[i],"scalar gate/response mismatch");++query_checks;nonzero+=expected[i]>0;}
        for(size_t count:{size_t(0),size_t(1),size_t(7),size_t(8),size_t(9),size_t(255),size_t(256),size_t(257),size_t(512)}){
            int values[512];std::fill(values,values+512,123);uint64_t sum=0;for(size_t i=0;i<count;++i)sum+=expected[i];
            require(tables.apply(n,count,values)==sum,"checksum mismatch");
            for(size_t i=0;i<512;++i)require(values[i]==123+int(i<count?expected[i]:0),"SIMD/scalar tail or gate mismatch");
        }
    }
    require(nonzero>0,"missing positive response coverage");if constexpr(endpoint_envelope::CHANGED)require(negative>0,"missing negative difference coverage");rusage usage;getrusage(RUSAGE_SELF,&usage);
    std::cout<<"{\"passed\":true,\"dense_values_compared\":"<<checks<<",\"minimum_checks\":"<<tables.minimum_checks
      <<",\"query_checks\":"<<query_checks<<",\"positive_queries\":"<<nonzero<<",\"data_bytes\":"<<tables.data_bytes()
      <<",\"support_patterns\":"<<tables.pattern_count()<<",\"negative_changed_values\":"<<negative<<",\"signed_min\":"<<tables.signed_min<<",\"signed_max\":"<<tables.signed_max<<",\"peak_rss_bytes\":"<<uint64_t(usage.ru_maxrss)*1024<<"}\n";
}catch(const std::exception&e){std::cerr<<e.what()<<'\n';return 1;}}
