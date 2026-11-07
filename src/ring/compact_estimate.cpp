// Single-read approximation. Payloads contain reusable architecture entries, never request answers.
#define RING_CORE_GEOMETRY_ONLY
#define RING_PAIR_COST_REGISTER
#define CSV_IO_TWO_COLUMN_FAST
#define RING_CSV_NORMALIZE_LAYOUT
#ifdef COMPACT_FROM_SEEDS
#define RING_CORE_V_KX COMPACT_KX
#include "runtime/seed_chunks_vcore.hpp"
#include "runtime/far_expand_plane/expand.hpp"
#endif
#include "../architecture/core_data.hpp"
#include "../runtime/csv_io_packed_query.hpp"
#include "../components/endpoint/topology.hpp"
#include "../components/endpoint/family_direct_runtime.hpp"
#include "../tables/compact_arena.hpp"
#ifdef COMPACT_RAW_V_AXIS
#if !defined(COMPACT_CSV_ROLE_IDS) || !defined(COMPACT_VQ16) || defined(COMPACT_SMALL_META)
#error "Folded raw axes need the canonical role visitor and plain VQ scratch"
#endif
#include "compact_raw_axes.hpp"
#endif
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iomanip>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>

namespace {
constexpr int k = COMPACT_KX, r = COMPACT_CORNER, radius = k*10+9, cols = 2*radius+1, cw=2*r+1;
static_assert(k>=0 && k<=6 && r>=-1 && r<=36);
#ifdef COMPACT_SINGLE_END
constexpr int targets=80;
#else
constexpr int targets=288;
#endif
constexpr int words = cols*12*targets, side=208*words;
#if defined(COMPACT_VQ16) || defined(COMPACT_AFFINE16)
constexpr int entry_bytes=2;
#else
constexpr int entry_bytes=4;
#endif
constexpr int vbytes=side*2*entry_bytes;
constexpr size_t cbytes = r<0 ? 0 : size_t(208)*cw*cw*288*3/2;
double now(){timespec t{};clock_gettime(CLOCK_PROCESS_CPUTIME_ID,&t);return t.tv_sec+t.tv_nsec*1e-9;}
using Vec=__m256i;
inline Vec lit(int a){return _mm256_set1_epi32(a);}
inline Vec load(const int *a){return _mm256_load_si256(reinterpret_cast<const Vec*>(a));}
inline void put(int *a,Vec v){_mm256_store_si256(reinterpret_cast<Vec*>(a),v);}
inline Vec mul(Vec a,int c){return _mm256_mullo_epi32(a,lit(c));}
inline Vec add(Vec a,Vec b){return _mm256_add_epi32(a,b);}
inline Vec sub(Vec a,Vec b){return _mm256_sub_epi32(a,b);}
inline Vec andv(Vec a,Vec b){return _mm256_and_si256(a,b);}
inline Vec choose(Vec mask,Vec yes,Vec no){return _mm256_blendv_epi8(no,yes,mask);}
using Batch=fast_hop_transpose::Topology::Batch;
struct Scratch {
    alignas(32) int off[256], kx[256], ky[256], near[256], dir[256], ys[256];
#ifdef COMPACT_SMALL_META
    int exceptional=0;
    uint16_t rows[256];
#endif
};
struct Model {
#ifdef COMPACT_RAW_V_AXIS
    compact_raw_axes::Tables axes;
#endif
    compact_arena::Storage arena{
#ifdef COMPACT_FROM_SEEDS
        size_t(2ull<<30)
#else
        size_t(vbytes)+cbytes+8+compact_arena::alignment
#endif
    };
    uint32_t* payload;
#ifdef COMPACT_SINGLE_END
    static_assert(side < (1<<24));
    alignas(32) uint32_t endpoint[2*208*288];
#endif
#ifdef COMPACT_VQ16
    alignas(32) int16_t curve[2*64*46+1]{};
    int minoff[2],step[2];
#endif
    alignas(32) int direct[208*288];
    explicit Model(const std::filesystem::path& dir):
        payload(static_cast<uint32_t*>(compact_arena::allocate(size_t(vbytes)+cbytes+8))) {
        std::copy(std::begin(coredata::direct),std::end(coredata::direct),direct);
#ifdef COMPACT_SINGLE_END
        std::array<uint8_t,288> group;
        std::vector<int16_t> biases(2*208*288);
        std::ifstream gm(dir/"target-group.u8",std::ios::binary), bm(dir/"pair-bias.i16",std::ios::binary);
        if(!gm.read(reinterpret_cast<char*>(group.data()),group.size()) || gm.peek()!=EOF ||
           !bm.read(reinterpret_cast<char*>(biases.data()),biases.size()*2) || bm.peek()!=EOF)
            throw std::runtime_error("invalid target group map");
        for(size_t j=0;j<biases.size();j++){
            unsigned sp=(j/288)%208,tp=j%288;
            if(group[tp]>=targets || biases[j]<-128 || biases[j]>127)throw std::runtime_error("bad endpoint correction");
            endpoint[j]=(sp*words+group[tp])|(uint32_t(uint8_t(biases[j]))<<24);
        }
#endif
        std::vector<uint8_t> block(size_t(words)*entry_bytes);
#ifdef COMPACT_VQ16
        std::ifstream lut(dir/"curve-lut.i16",std::ios::binary), params(dir/"vq-params.txt");
        if(!lut.read(reinterpret_cast<char*>(curve),2*64*46*2)||lut.peek()!=EOF ||
           !(params>>minoff[0]>>minoff[1]>>step[0]>>step[1]) || step[0]<1 ||step[1]<1)
            throw std::runtime_error("invalid VQ parameters");
#ifdef COMPACT_VISITOR
        if(step[0]!=1 || step[1]!=1)throw std::runtime_error("fused VQ requires unit intercept steps");
#endif
#endif
#ifdef COMPACT_FROM_SEEDS
        static_assert(r<0 && entry_bytes==2,"seed-built VQ candidate has no near table");
        corepack::Tables core; core.load(dir.string(),"_q2",false);
        corecost_plane::Tables original;
        std::vector<uint16_t> map(1u<<22);
        for(int s=0;s<2;++s) {
            original.expand_sign(core,s,"");core.release_sign(s);
            std::ifstream f(dir/("vq-map"+std::to_string(s)+".u16"),std::ios::binary);
            if(!f.read(reinterpret_cast<char*>(map.data()),map.size()*2)||f.peek()!=EOF || step[s]!=1)
                throw std::runtime_error("bad VQ map");
            const auto* src=reinterpret_cast<const uint32_t*>(original.desc[s].data());
            uint16_t* dst=reinterpret_cast<uint16_t*>(payload)+s*side;
            for(int i=0;i<side;++i){
                uint32_t orig=src[i];int m=map[orig>>10];
                int intercept=int(orig&1023)+(m&1023)-512-minoff[s];
                if(m==65535 || unsigned(intercept)>1023)throw std::runtime_error("unmapped VQ key or intercept overflow");
                dst[i]=uint16_t((m&0xfc00)|intercept);
            }
            madvise(original.desc[s].data(),compact_arena::round(original.desc[s].size()),MADV_DONTNEED);
        }
#elif defined(COMPACT_EXPAND_GROUPS)
        static_assert(r<0 && entry_bytes==2 && targets==288);
        // Read the group representation once, and materialize the 288-target
        // table used by the ordinary VQ visitor. The per-pair bias is absorbed
        // in the intercept; no group lookup is needed for individual requests.
        auto exact_file=[](const std::filesystem::path& fpath,void* dst,size_t bytes){
            std::ifstream f(fpath,std::ios::binary);
            if(!f.read(static_cast<char*>(dst),bytes) || f.peek()!=EOF) throw std::runtime_error("invalid compact group metadata");
        };
        std::array<uint8_t,288> groups;
        std::array<int,288> slot; slot.fill(-1);
        std::vector<int16_t> bias(2*208*288);
        exact_file(dir/"target-group.u8",groups.data(),groups.size());
        exact_file(dir/"pair-bias.i16",bias.data(),bias.size()*2);
        const auto ef=dir/"exact-targets.u16";
        auto bytes=std::filesystem::file_size(ef);
        if(bytes>2*288 || bytes%2) throw std::runtime_error("bad exact-target count");
        int ne=int(bytes/2); std::array<uint16_t,288> ids{};
        exact_file(ef,ids.data(),bytes);
        for(int i=0;i<ne;i++){
            if(ids[i]>=288 || (i && ids[i]<=ids[i-1]))throw std::runtime_error("bad exact target");
            slot[ids[i]]=i;
        }
        for(auto g:groups)if(g>=80)throw std::runtime_error("bad compact group");
        constexpr int grid=cols*12;
        std::vector<uint8_t> groupbuf(2*grid*80),exactbuf(2*grid*ne);
        alignas(32) uint16_t col[288],shift[288];
        std::vector<uint16_t> row(80+ne);
        for(int s=0;s<2;s++){
            minoff[s]-=64;
            std::ifstream gf(dir/("v"+std::to_string(s)+".u16planes"),std::ios::binary),
                          xf(dir/("exact"+std::to_string(s)+".u16planes"),std::ios::binary);
            for(int sp=0;sp<208;sp++){
                if(!gf.read(reinterpret_cast<char*>(groupbuf.data()),groupbuf.size()) ||
                   (ne && !xf.read(reinterpret_cast<char*>(exactbuf.data()),exactbuf.size())))throw std::runtime_error("short compact group block");
                for(int t=0;t<288;t++){
                    col[t]=slot[t]<0?groups[t]:80+slot[t];
                    int b=slot[t]<0?bias[(s*208+sp)*288+t]:0;
                    if(b< -64 || b>64)throw std::runtime_error("bad rebased bias");
                    shift[t]=64+b;
                }
                uint16_t* dst=reinterpret_cast<uint16_t*>(payload)+s*side+sp*words;
                for(int g=0;g<grid;g++){
                    for(int j=0;j<80;j++)row[j]=groupbuf[g*80+j]|(unsigned(groupbuf[(g+grid)*80+j])<<8);
                    for(int j=0;j<ne;j++)row[80+j]=exactbuf[g*ne+j]|(unsigned(exactbuf[(g+grid)*ne+j])<<8);
                    for(int t=0;t<288;t++){
                        unsigned w=row[col[t]],v=w+shift[t];
                        if((w^v)&0xfc00)throw std::runtime_error("VQ intercept overflow");
                        dst[g*288+t]=uint16_t(v);
                    }
                }
            }
            if(gf.peek()!=EOF || xf.peek()!=EOF)throw std::runtime_error("extra group data");
        }
#else
        for(int s=0;s<2;++s){
#if defined(COMPACT_VQ16) || defined(COMPACT_AFFINE16)
            std::ifstream f(dir/("v"+std::to_string(s)+".u16planes"),std::ios::binary);
#else
            std::ifstream f(dir/("v"+std::to_string(s)+".bin"),std::ios::binary);
#endif
            for(int sp=0;sp<208;++sp){
                if(!f.read(reinterpret_cast<char*>(block.data()),block.size())) throw std::runtime_error("bad V asset size");
#if defined(COMPACT_VQ16) || defined(COMPACT_AFFINE16)
                auto *dst=reinterpret_cast<uint16_t*>(payload)+s*side+sp*words;
                for(int i=0;i<words;++i)dst[i]=uint16_t(block[i]|(unsigned(block[words+i])<<8));
#else
                auto *dst=payload+s*side+sp*words;
                for(int i=0;i<words;++i) dst[i]=uint32_t(block[i])|(uint32_t(block[words+i])<<8)|
                       (uint32_t(block[2*words+i])<<16)|(uint32_t(block[3*words+i])<<24);
#endif
            }
            if(f.peek()!=EOF) throw std::runtime_error("extra V bytes");
        }
#endif
        if constexpr(r>=0){
            std::ifstream f(dir/"corner.bin",std::ios::binary);
            if(!f.read(reinterpret_cast<char*>(payload)+vbytes,cbytes)||f.peek()!=EOF) throw std::runtime_error("bad corner size");
        }
    }
#ifdef COMPACT_VISITOR
    // Only these four vectors survive normalization: address, additive delay,
    // shape-table row, and optional DIRECT/identity cap. The rest stays in registers.
    inline void prepare(size_t i,Vec sp,Vec tp,Vec dx,Vec dy,Vec geo,Vec invalid,Vec zero,Scratch& z)const {
        static_assert(entry_bytes==2);
        Vec ax=_mm256_abs_epi32(dx),ay=_mm256_abs_epi32(dy);
        Vec kx=_mm256_srli_epi32(mul(ax,205),11),ky=_mm256_srli_epi32(mul(ay,683),13);
        Vec x=_mm256_sign_epi32(sub(ax,mul(_mm256_max_epi32(lit(0),sub(kx,lit(k))),10)),dx);
        Vec sign=_mm256_srai_epi32(dy,31);
        Vec inactive=_mm256_or_si256(invalid,zero);
        Vec gr=add(mul(add(x,lit(radius)),12),sub(ay,mul(ky,12)));
#ifdef COMPACT_SINGLE_END
        Vec rawpair=add(andv(sign,lit(208*288)),add(mul(sp,288),tp));
        Vec meta=_mm256_i32gather_epi32(reinterpret_cast<const int*>(endpoint),_mm256_andnot_si256(inactive,rawpair),4);
        Vec idx=add(andv(meta,lit(0xffffff)),mul(gr,targets));
#else
        Vec idx=add(mul(add(mul(sp,cols*12),gr),targets),tp);
#endif
        Vec off=mul(add(idx,andv(sign,lit(side))),entry_bytes);
        Vec base=add(add(geo,lit(39)),add(mul(kx,125),_mm256_mullo_epi32(ky,choose(sign,lit(125),lit(127)))));
#ifdef COMPACT_AFFINE16
        base=sub(base,lit(1024));
        Vec tag=ky;
#else
        base=add(base,choose(sign,lit(minoff[1]),lit(minoff[0])));
        Vec tag=add(ky,andv(sign,lit(64*46)));
#endif
#ifdef COMPACT_SINGLE_END
        base=add(base,_mm256_srai_epi32(meta,24));
#endif
        if constexpr(r>=0) {
            Vec near=andv(_mm256_cmpgt_epi32(lit(r+1),ax),_mm256_cmpgt_epi32(lit(r+1),ay));
            if(!_mm256_testz_si256(near,near)){
                Vec ci=add(mul(add(mul(add(mul(sp,cw),add(dx,lit(r))),cw),add(dy,lit(r))),288),tp);
                off=choose(near,add(lit(vbytes),add(ci,_mm256_srli_epi32(ci,1))),off);
                base=choose(near,geo,base);
                tag=choose(near,_mm256_or_si256(lit(INT32_MIN),mul(andv(tp,lit(1)),4)),tag);
            }
        }
        put(z.off+i,_mm256_andnot_si256(inactive,off));
        for(int lane=0;lane<8;lane++) __builtin_prefetch(reinterpret_cast<const char*>(payload)+z.off[i+lane],0,3);
        Vec dm=_mm256_andnot_si256(inactive,_mm256_cmpeq_epi32(_mm256_or_si256(dx,dy),lit(0)));
#ifdef COMPACT_SMALL_META
        // Upper half is signed base. Even the worst allowed endpoint delays, gap
        // prefixes, crossing, detour, kx and ky fit in int16. The low half is
        // the LUT row; bit 15 marks an exact near value. Most batches have no
        // zero/invalid/direct rows at all.
        Vec enc=andv(tag,lit(4095));
        if constexpr(r>=0) enc=_mm256_or_si256(enc,andv(_mm256_srai_epi32(tag,31),lit(32768)));
        put(z.kx+i,_mm256_or_si256(_mm256_slli_epi32(base,16),enc));
        unsigned exceptions=_mm256_movemask_ps(_mm256_castsi256_ps(_mm256_or_si256(inactive,dm)));
        if(exceptions){
            Vec di=add(mul(sp,288),tp);
            Vec cap=andv(dm,add(geo,_mm256_mask_i32gather_epi32(lit(0),direct,di,dm,4)));
            put(z.dir+i,cap);
            while(exceptions){z.rows[z.exceptional++]=uint16_t(i+__builtin_ctz(exceptions));exceptions&=exceptions-1;}
        }
#else
        put(z.kx+i,base);put(z.ky+i,tag);
        Vec cap=_mm256_andnot_si256(inactive,lit(INT32_MAX));
        if(!_mm256_testz_si256(dm,dm)){
            Vec di=add(mul(sp,288),tp);
            cap=choose(dm,add(geo,_mm256_mask_i32gather_epi32(lit(0),direct,di,dm,4)),cap);
        }
        put(z.dir+i,cap);
#endif
    }
#ifdef COMPACT_RAW_V_AXIS
    void prepare_raw(size_t i,Vec sp,Vec tp,Vec ax,Vec ay,Vec bx,Vec by,Scratch& z)const {
        static_assert(k==3 && r<0 && targets==288 && entry_bytes==2);
        auto p=axes.parts(ax,ay,bx,by);
        Vec sign=_mm256_srai_epi32(p.y,31);
        Vec gr=add(_mm256_srli_epi32(p.x,12),andv(_mm256_srli_epi32(p.y,25),lit(15)));
        Vec idx=add(add(mul(sp,words),tp),add(mul(gr,targets),andv(sign,lit(side))));
        put(z.off+i,mul(idx,entry_bytes));
        for(int j=0;j<8;j++) __builtin_prefetch(reinterpret_cast<const char*>(payload)+z.off[i+j],0,3);
        Vec base=add(add(andv(p.x,lit(4095)),p.ygap),add(andv(p.y,lit(8191)),lit(39)));
        put(z.kx+i,add(base,choose(sign,lit(minoff[1]),lit(minoff[0]))));
        put(z.ky+i,andv(_mm256_srli_epi32(p.y,13),lit(4095)));
        Vec dm=_mm256_cmpeq_epi32(_mm256_or_si256(_mm256_xor_si256(ax,bx),_mm256_xor_si256(ay,by)),lit(0));
        Vec cap=lit(INT32_MAX);
        if(!_mm256_testz_si256(dm,dm))cap=choose(dm,_mm256_mask_i32gather_epi32(lit(0),direct,add(mul(sp,288),tp),dm,4),cap);
        put(z.dir+i,cap);
    }
#endif
    void finish(Batch& n,int count,Scratch& z,int *ans)const{
        const int end=(count+7)&~7;
        if(count&7){
            for(int i=count&~7;i<count;i++)n.valid[i]=-int(n.valid[i]!=0);
            for(int i=count;i<end;i++){n.sp[i]=n.tp[i]=n.dx[i]=n.dy[i]=n.geo[i]=n.valid[i]=0;n.zero[i]=-1;}
            int i=count&~7;
            prepare(i,load(n.sp+i),load(n.tp+i),load(n.dx+i),load(n.dy+i),load(n.geo+i),
                    _mm256_cmpeq_epi32(load(n.valid+i),lit(0)),load(n.zero+i),z);
        }
        for(int i=0;i<end;i+=8){
            Vec e=_mm256_i32gather_epi32(reinterpret_cast<const int*>(payload),load(z.off+i),1);
#ifdef COMPACT_SMALL_META
            Vec m=load(z.kx+i),base=_mm256_srai_epi32(m,16),tag=andv(m,lit(4095));
            Vec nearmask=_mm256_srai_epi32(_mm256_slli_epi32(m,16),31);
#else
            Vec tag=load(z.ky+i),base=load(z.kx+i),nearmask=_mm256_srai_epi32(tag,31);
#endif
#ifdef COMPACT_AFFINE16
            Vec v=add(andv(e,lit(2047)),_mm256_mullo_epi32(andv(_mm256_srli_epi32(e,11),lit(15)),tag));
#else
            Vec id=add(r>=0?andv(tag,lit(4095)):tag,mul(andv(_mm256_srli_epi32(e,10),lit(63)),46));
            Vec v=_mm256_i32gather_epi32(reinterpret_cast<const int*>(curve),id,2);
            v=add(andv(e,lit(1023)),_mm256_srai_epi32(_mm256_slli_epi32(v,16),16));
#endif
            if constexpr(r>=0) {
                if(_mm256_movemask_ps(_mm256_castsi256_ps(nearmask))) v=choose(nearmask,
                     andv(_mm256_srlv_epi32(e,andv(tag,lit(4))),lit(4095)),v);
            }
            v=add(base,v);
#ifdef COMPACT_SMALL_META
            put(ans+i,_mm256_max_epi32(lit(0),v));
#else
            put(ans+i,_mm256_max_epi32(lit(0),_mm256_min_epi32(v,load(z.dir+i))));
#endif
        }
#ifdef COMPACT_SMALL_META
        for(int j=0;j<z.exceptional;j++){const int row=z.rows[j];ans[row]=std::min(ans[row],z.dir[row]);}
        z.exceptional=0;
#endif
    }
#else
    void evaluate(Batch& n,int count,Scratch& z,int *ans) const {
        const int end=(count+7)&~7;
        // The normalizer emits bools for a scalar tail and full masks for SIMD.
        for(int i=count&~7;i<count;i++) n.valid[i]=-int(n.valid[i]!=0);
        for(int i=count;i<end;i++) {n.sp[i]=n.tp[i]=n.dx[i]=n.dy[i]=n.geo[i]=0;n.valid[i]=0;n.zero[i]=-1;}
        for(int i=0;i<end;i+=8){
            Vec dx=load(n.dx+i),dy=load(n.dy+i),sp=load(n.sp+i),tp=load(n.tp+i),ax=_mm256_abs_epi32(dx),ay=_mm256_abs_epi32(dy);
            Vec kx=_mm256_srli_epi32(mul(ax,205),11),ky=_mm256_srli_epi32(mul(ay,683),13),ry=sub(ay,mul(ky,12));
            Vec x=_mm256_sign_epi32(sub(ax,mul(_mm256_max_epi32(lit(0),sub(kx,lit(k))),10)),dx);
            Vec sign=_mm256_srai_epi32(dy,31);
            Vec vi=add(mul(add(mul(add(mul(sp,cols),add(x,lit(radius))),12),ry),288),tp);
            Vec off=mul(add(vi,andv(sign,lit(side))),entry_bytes);
            if constexpr(r>=0){
                Vec near=andv(_mm256_cmpgt_epi32(lit(r+1),ax),_mm256_cmpgt_epi32(lit(r+1),ay));
                Vec ci=add(mul(add(mul(add(mul(sp,cw),add(dx,lit(r))),cw),add(dy,lit(r))),288),tp);
                off=choose(near,add(lit(vbytes),add(ci,_mm256_srli_epi32(ci,1))),off);
                put(z.near+i,near);
            }
            put(z.off+i,andv(load(n.valid+i),off));put(z.kx+i,kx);put(z.ky+i,ky);put(z.ys+i,sign);
            put(z.dir+i,andv(load(n.valid+i),_mm256_cmpeq_epi32(_mm256_or_si256(dx,dy),lit(0))));
        }
        const char* raw=reinterpret_cast<const char*>(payload);
        for(int i=0;i<count;i++) __builtin_prefetch(raw+z.off[i],0,3);
        for(int i=0;i<end;i+=8){
            Vec e=_mm256_i32gather_epi32(reinterpret_cast<const int*>(raw),load(z.off+i),1);
            Vec ky=load(z.ky+i),sign=load(z.ys+i), tp=load(n.tp+i);
#ifdef COMPACT_VQ16
            Vec shape=andv(_mm256_srli_epi32(e,10),lit(63));
            Vec id=add(add(andv(sign,lit(64*46)),mul(shape,46)),ky);
            Vec cv=_mm256_i32gather_epi32(reinterpret_cast<const int*>(curve),id,2);
            cv=_mm256_srai_epi32(_mm256_slli_epi32(cv,16),16);
            Vec intercept=add(choose(sign,lit(minoff[1]),lit(minoff[0])),
                _mm256_mullo_epi32(andv(e,lit(1023)),choose(sign,lit(step[1]),lit(step[0]))));
            Vec v=add(add(lit(39),mul(load(z.kx+i),125)),add(cv,add(intercept,
                _mm256_mullo_epi32(ky,choose(sign,lit(125),lit(127))))));
#else
            Vec cost=family_direct::pair_costs8(add(andv(sign,lit(16)),_mm256_srli_epi32(e,28)),lit(-1));
            Vec fast=_mm256_mullo_epi32(ky,choose(sign,lit(125),lit(127)));
            Vec a=sub(_mm256_mullo_epi32(ky,andv(cost,lit(255))),andv(_mm256_srli_epi32(e,10),lit(511)));
            Vec b=sub(_mm256_mullo_epi32(ky,_mm256_srli_epi32(cost,8)),andv(_mm256_srli_epi32(e,19),lit(511)));
            Vec v=add(add(lit(39),mul(load(z.kx+i),125)),add(andv(e,lit(1023)),_mm256_min_epi32(fast,_mm256_min_epi32(a,b))));
#endif
            if constexpr(r>=0) v=choose(load(z.near+i),andv(_mm256_srlv_epi32(e,mul(andv(tp,lit(1)),4)),lit(4095)),v);
            Vec dm=load(z.dir+i);
            if(!_mm256_testz_si256(dm,dm)){
                Vec ix=add(mul(load(n.sp+i),288),tp);
                Vec d=_mm256_mask_i32gather_epi32(lit(0),direct,ix,dm,4);
                v=choose(dm,_mm256_min_epi32(v,d),v);
            }
            put(ans+i,andv(_mm256_andnot_si256(load(n.zero+i),load(n.valid+i)),_mm256_max_epi32(lit(0),add(v,load(n.geo+i)))));
        }
    }
#endif
};
}
int main(int argc,char** argv) {
    try {
        double start=now();
        std::filesystem::path assets=std::filesystem::read_symlink("/proc/self/exe").parent_path()/"assets";
        std::string in,out;
        for(int i=1;i<argc;i+=2){
            if(i+1>=argc)throw std::runtime_error("missing value");
            std::string key=argv[i];if(key=="-in")in=argv[i+1];else if(key=="-out")out=argv[i+1];
            else if(key=="--model" || key=="--graph")assets=argv[i+1];else throw std::runtime_error("unknown argument");
        }
        if(in.empty()||out.empty())throw std::runtime_error("expected -in and -out");
        Model model(assets); fast_hop_transpose::Topology topo(coredata::srcmap,coredata::dstmap);
        csv_io::PortMap ports(arch::names); std::array<csv_io::Row,256> rows;
        Batch batch; Scratch z; csv_io::NormalizeLayout layout; alignas(32) int delays[256];
        const double init=now(); uint64_t count=0,sum=0;
        {csv_io::Reader reader(in.c_str());csv_io::Writer writer(out.c_str());
        while(size_t n=reader.next_batch_layout(rows.data(),256,ports,layout)){
#ifdef COMPACT_RAW_V_AXIS
            struct Visit {
                const Model& m; Scratch& z;
                void raw(size_t i,Vec s,Vec t,Vec x,Vec y,Vec u,Vec v)const{m.prepare_raw(i,s,t,x,y,u,v,z);}
                void operator()(size_t i,Vec s,Vec t,Vec x,Vec y,Vec g,Vec inv,Vec zero)const{m.prepare(i,s,t,x,y,g,inv,zero,z);}
            } visit{model,z};
            topo.normalize_batch(rows.data(),n,batch,layout,visit);model.finish(batch,int(n),z,delays);
#elif defined(COMPACT_VISITOR)
            topo.normalize_batch(rows.data(),n,batch,layout,[&](size_t i,Vec sp,Vec tp,Vec dx,Vec dy,Vec geo,Vec inv,Vec zero){
                model.prepare(i,sp,tp,dx,dy,geo,inv,zero,z);
            });model.finish(batch,int(n),z,delays);
#else
            topo.normalize_batch(rows.data(),n,batch,layout);model.evaluate(batch,int(n),z,delays);
#endif
            for(size_t i=0;i<n;++i){writer.write(rows[i],delays[i]);sum+=delays[i];}count+=n;
        }writer.flush();}
        double stop=now();
        std::cerr<<std::setprecision(12)<<"rows="<<count<<" checksum="<<sum<<" invalid=0 init_cpu_s="<<init-start
                 <<" query_cpu_s="<<stop-init<<" total_cpu_s="<<stop-start<<"\n";
    }catch(const std::exception&e){std::cerr<<e.what()<<"\n";return 1;}
}
