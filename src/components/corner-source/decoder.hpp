#pragma once
// canonical160原QCOR + logic48首跳预测和严格q2补丁。恢复原active mask、原残差码及最终表。
// 泛型V/H参数只读取原运行word，兼容独立派生加载器；文件和运行表不混入查询路径。
#include "../../architecture/arch_data.hpp"
#include "../../architecture/core_data.hpp"
#include "../../architecture/corner_expand.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <immintrin.h>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>
#include <sys/mman.h>

namespace corner_source {
inline constexpr int CANONICAL_SOURCES=160,TOTAL_SOURCES=208,TARGETS=160;
inline constexpr int SIDE=73,RADIUS=36;
inline constexpr size_t POINTS=size_t(SIDE)*SIDE,S=POINTS*TARGETS,MASK_BYTES=(S+7)/8;
alignas(32) inline constexpr int cy[2][8]={{127,128,129,132,134,135,135,135},{125,130,132,133,134,135,135,135}};
alignas(32) inline constexpr int cx[2][8]={{125,126,127,128,133,134,134,134},{125,129,131,132,133,134,135,135}};

// 所有格式边界必须显式验证，不静默解释损坏数据。
inline void require(bool condition,const char *message) {
    if(!condition) throw std::runtime_error(std::string("corner-source: ")+message);
}

// 持久流均为固定小端，不以宿主结构体布局解释文件。
inline void read_exact(FILE *file,void *destination,size_t length) {
    require(fread(destination,1,length,file)==length,"short asset");
}

// 读取小端32位计数；所有累计大小使用size_t。
inline uint32_t read_u32(FILE *file) {
    uint8_t bytes[4];read_exact(file,bytes,4);
    return uint32_t(bytes[0])|(uint32_t(bytes[1])<<8)|(uint32_t(bytes[2])<<16)|(uint32_t(bytes[3])<<24);
}
struct SourceHop { int source, dx, dy, cost; };

// 冻结源端口与Arc-Net组合；所有logic源的下一跳必须是canonical transit源。
inline const std::array<std::vector<SourceHop>,48> &logic_hops() {
    static const auto result=[] {
        std::array<int,TOTAL_SOURCES> inverse;
        inverse.fill(-1);
        for (int port=0; port<arch::NP; ++port) {
            int source=coredata::srcmap[port];
            if (source<0) continue;
            require(source<TOTAL_SOURCES && inverse[source]<0,"ambiguous source inverse");
            inverse[source]=port;
        }
        std::array<std::vector<SourceHop>,48> hops;
        for (int source=CANONICAL_SOURCES; source<TOTAL_SOURCES; ++source) {
            int port=inverse[source];
            require(port>=0,"missing logic port");
            for (int edge_index=arch::offset[port]; edge_index<arch::offset[port+1]; ++edge_index) {
                auto edge=arch::edges[edge_index];
                if (arch::net_to[edge.to]<0) continue;
                int target=coredata::srcmap[arch::net_to[edge.to]], type=arch::net_type[edge.to];
                require(target>=0 && target<CANONICAL_SOURCES,"logic hop not canonical");
                hops[source-CANONICAL_SOURCES].push_back({target,arch::dx[type],arch::dy[type],int(edge.delay)});
            }
            require(!hops[source-CANONICAL_SOURCES].empty(),"logic source has no hop");
        }
        return hops;
    }();
    return result;
}



// 计算原V/H的未截零corner基底；负基底必须在加入原q2残差后才能截零。
template<class Vertical,class Horizontal>
inline void uniform_basis(int source,int x,int y,const Vertical &v,const Horizontal &h,int *output) {
    require(std::abs(x)<=69 && std::abs(y)<=48,"fallback outside V/H asset");
    int ax=std::abs(x),ay=std::abs(y),xs=x<0,ys=y<0;
    const uint32_t *vertical=v.value[ys].data()+((size_t(source)*139+x+69)*12+ay%12)*TARGETS;
    const uint32_t *horizontal=h.value[xs].data()+((size_t(source)*97+y+48)*10+ax%10)*TARGETS;
    const auto ycosts=_mm256_load_si256(reinterpret_cast<const __m256i*>(cy[ys]));
    const auto xcosts=_mm256_load_si256(reinterpret_cast<const __m256i*>(cx[xs]));
    const auto zero=_mm256_setzero_si256(),mask4095=_mm256_set1_epi32(4095),mask255=_mm256_set1_epi32(255);
    const auto one=_mm256_set1_epi32(1),mask3=_mm256_set1_epi32(3),mask7=_mm256_set1_epi32(7),bias=_mm256_set1_epi32(64);
    const auto ky=_mm256_set1_epi32(ay/12),kx=_mm256_set1_epi32(ax/10);
    const auto yfast=_mm256_set1_epi32(ay/12*cy[ys][0]),xfast=_mm256_set1_epi32(ax/10*125);
    for(int target=0;target<TARGETS;target+=8) {
        auto a=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(vertical+target));
        auto b=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(horizontal+target));
        auto af=_mm256_sub_epi32(_mm256_and_si256(a,mask4095),bias);
        auto bf=_mm256_sub_epi32(_mm256_and_si256(b,mask4095),bias);
        auto ad=_mm256_and_si256(_mm256_srli_epi32(a,16),mask255);
        auto odd=_mm256_and_si256(_mm256_cmpeq_epi32(_mm256_and_si256(ad,mask3),mask3),one);
        auto twice_half=_mm256_slli_epi32(_mm256_add_epi32(_mm256_srli_epi32(ad,1),odd),2);
        auto yi=_mm256_and_si256(_mm256_srli_epi32(a,12),mask7),xi=_mm256_and_si256(_mm256_srli_epi32(b,12),mask7);
        auto av=_mm256_min_epi32(_mm256_add_epi32(af,yfast),_mm256_add_epi32(_mm256_sub_epi32(af,twice_half),
            _mm256_mullo_epi32(ky,_mm256_permutevar8x32_epi32(ycosts,yi))));
        auto bd=_mm256_and_si256(_mm256_srli_epi32(b,16),mask255);
        auto bv=_mm256_min_epi32(_mm256_add_epi32(bf,xfast),_mm256_add_epi32(_mm256_sub_epi32(bf,_mm256_slli_epi32(bd,1)),
            _mm256_mullo_epi32(kx,_mm256_permutevar8x32_epi32(xcosts,xi))));
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(output+target),_mm256_max_epi32(av,bv));
    }
}

// 将首跳真实corner距离预测转成原q2残差码的round-to-even预测。
template<class Vertical,class Horizontal>
inline void predict_q(int source,const std::vector<uint16_t> &canonical,const Vertical &v,const Horizontal &h,
                      std::vector<int16_t> &prediction) {
    require(source>=CANONICAL_SOURCES && source<TOTAL_SOURCES && canonical.size()==CANONICAL_SOURCES*S,"prediction shape");
    std::vector<uint16_t> values(S,30000);
    const auto &hops=logic_hops()[source-CANONICAL_SOURCES];
    for(auto hop:hops)
        for(int x=-RADIUS;x<=RADIUS;++x)
            for(int y=-RADIUS;y<=RADIUS;++y) {
                int sx=x-hop.dx,sy=y-hop.dy;
                auto *destination=values.data()+(size_t(x+RADIUS)*SIDE+y+RADIUS)*TARGETS;
                alignas(32) uint16_t fallback[TARGETS];
                const uint16_t *input;
                if(std::abs(sx)<=RADIUS && std::abs(sy)<=RADIUS)
                    input=canonical.data()+size_t(hop.source)*S+(size_t(sx+RADIUS)*SIDE+sy+RADIUS)*TARGETS;
                else {
                    int basis[TARGETS];uniform_basis(hop.source,sx,sy,v,h,basis);
                    for(int target=0;target<TARGETS;++target) fallback[target]=uint16_t(std::max(0,basis[target]));
                    input=fallback;
                }
                auto cost=_mm256_set1_epi16(hop.cost);
                for(int target=0;target<TARGETS;target+=16) {
                    auto candidate=_mm256_add_epi16(_mm256_loadu_si256(reinterpret_cast<const __m256i*>(input+target)),cost);
                    auto previous=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(destination+target));
                    _mm256_storeu_si256(reinterpret_cast<__m256i*>(destination+target),_mm256_min_epu16(previous,candidate));
                }
            }
    prediction.resize(S);
    for(int x=-RADIUS;x<=RADIUS;++x)
        for(int y=-RADIUS;y<=RADIUS;++y) {
            size_t point=size_t(x+RADIUS)*SIDE+y+RADIUS;
            int basis[TARGETS];uniform_basis(source,x,y,v,h,basis);
            for(int target=0;target<TARGETS;++target) {
                int numerator=int(values[point*TARGETS+target])-std::max(0,basis[target]);
                int floor_half=numerator>=0?numerator/2:-((-numerator+1)/2);
                int q=floor_half+((numerator%2!=0)&&(floor_half%2!=0));
                require(q>=-32768 && q<=32767,"predicted q overflow");
                prediction[point*TARGETS+target]=int16_t(q);
            }
        }
}


struct CanonicalShift {int dx=0,dy=0;bool used=false;};

// 同一canonical的Net位移在全部logic首跳中必须唯一，故只需预处理160个共享窗口。
inline const std::array<CanonicalShift,CANONICAL_SOURCES> &canonical_shifts() {
    static const auto result=[] {
        std::array<CanonicalShift,CANONICAL_SOURCES> shifts{};
        for(const auto &hops:logic_hops())for(auto hop:hops) {
            auto &shift=shifts[hop.source];
            require(!shift.used || (shift.dx==hop.dx && shift.dy==hop.dy),"canonical Net displacement ambiguous");
            shift={hop.dx,hop.dy,true};
        }
        return shifts;
    }();
    return result;
}

// canonical完成时立即保存其唯一平移窗口；越界V/H基底只计算一次，由全部logic源共享。
template<class Vertical,class Horizontal>
inline void prepare_canonical(int source,const uint16_t *original,const Vertical &v,const Horizontal &h,uint16_t *output) {
    auto shift=canonical_shifts()[source];
    for(int x=-RADIUS;x<=RADIUS;++x)for(int y=-RADIUS;y<=RADIUS;++y) {
        int sx=x-shift.dx,sy=y-shift.dy;
        auto *destination=output+(size_t(x+RADIUS)*SIDE+y+RADIUS)*TARGETS;
        if(std::abs(sx)<=RADIUS && std::abs(sy)<=RADIUS)
            std::memcpy(destination,original+(size_t(sx+RADIUS)*SIDE+sy+RADIUS)*TARGETS,TARGETS*2);
        else {
            alignas(32) int basis[TARGETS];uniform_basis(source,sx,sy,v,h,basis);
            for(int target=0;target<TARGETS;target+=8) {
                auto value=_mm256_max_epi32(_mm256_setzero_si256(),_mm256_load_si256(reinterpret_cast<const __m256i*>(basis+target)));
                auto packed=_mm_packus_epi32(_mm256_castsi256_si128(value),_mm256_extracti128_si256(value,1));
                _mm_storeu_si128(reinterpret_cast<__m128i*>(destination+target),packed);
            }
        }
    }
}

// 平移已在canonical层完成；48logic仅执行连续min-plus，并保存未截零基底供最终展开复用。
template<class Vertical,class Horizontal>
inline void predict_q_prepared(int source,const uint16_t *canonical,const Vertical &v,const Horizontal &h,
                               std::vector<int16_t> &prediction,std::vector<int16_t> &saved_basis) {
    std::vector<uint16_t> values(S,30000);
    for(auto hop:logic_hops()[source-CANONICAL_SOURCES]) {
        auto cost=_mm256_set1_epi16(hop.cost);
        const auto *input=canonical+size_t(hop.source)*S;
        for(size_t index=0;index<S;index+=16) {
            auto candidate=_mm256_add_epi16(_mm256_loadu_si256(reinterpret_cast<const __m256i*>(input+index)),cost);
            auto previous=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(values.data()+index));
            _mm256_storeu_si256(reinterpret_cast<__m256i*>(values.data()+index),_mm256_min_epu16(previous,candidate));
        }
    }
    prediction.resize(S);saved_basis.resize(S);
    const auto zero=_mm256_setzero_si256(),one=_mm256_set1_epi32(1);
    for(int x=-RADIUS;x<=RADIUS;++x)for(int y=-RADIUS;y<=RADIUS;++y) {
        size_t base=(size_t(x+RADIUS)*SIDE+y+RADIUS)*TARGETS;
        alignas(32) int basis[TARGETS];uniform_basis(source,x,y,v,h,basis);
        for(int target=0;target<TARGETS;target+=8) {
            auto raw=_mm256_load_si256(reinterpret_cast<const __m256i*>(basis+target));
            auto packed_basis=_mm_packs_epi32(_mm256_castsi256_si128(raw),_mm256_extracti128_si256(raw,1));
            _mm_storeu_si128(reinterpret_cast<__m128i*>(saved_basis.data()+base+target),packed_basis);
            auto value=_mm256_cvtepu16_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(values.data()+base+target)));
            auto numerator=_mm256_sub_epi32(value,_mm256_max_epi32(zero,raw));
            auto floor_half=_mm256_srai_epi32(numerator,1);
            auto q=_mm256_add_epi32(floor_half,_mm256_and_si256(_mm256_and_si256(numerator,floor_half),one));
            auto packed=_mm_packs_epi32(_mm256_castsi256_si128(q),_mm256_extracti128_si256(q,1));
            _mm_storeu_si128(reinterpret_cast<__m128i*>(prediction.data()+base+target),packed);
        }
    }
}

// 按冻结SIMD顺序恢复160输入；原q2基底round和clamp顺序逐项保持。
template<class Vertical,class Horizontal>
inline uint64_t expand_codes(int source,const std::vector<int8_t> &codes,const std::vector<int16_t> &residual,
                             const Vertical &v,const Horizontal &h,uint16_t *output,
                             std::vector<uint8_t> &xy_active,std::vector<int16_t> &xy_residual,
                             const std::vector<int16_t> *saved_basis=nullptr) {
    constexpr int quantum=2;
        // Tile the p-major plane before arithmetic. Each inner source read is
        // contiguous and each small destination tile stays in the L1 cache.
        constexpr size_t TILE = 32;
        for (size_t q0 = 0; q0 < POINTS; q0 += TILE) {
            const size_t end = std::min(POINTS, q0 + TILE);
            for (size_t p = 0; p < 160; ++p)
                for (size_t q = q0; q < end; ++q) {
                    const size_t j = p * POINTS + q, k = q * 160 + p;
                    const int c = codes[j];
                    const bool active = c != 127;
                    xy_active[k] = uint8_t(active);
                    xy_residual[k] = active ? int16_t(c == -128 ? residual[j] : c)
                                            : int16_t(32767);
                }
        }

        const auto mask4095 = _mm256_set1_epi32(4095);
        const auto mask255 = _mm256_set1_epi32(255);
        const auto mask7 = _mm256_set1_epi32(7);
        const auto mask3 = _mm256_set1_epi32(3);
        const auto one = _mm256_set1_epi32(1);
        const auto zero = _mm256_setzero_si256();
        const auto bias = _mm256_set1_epi32(64);
        const auto qv = _mm256_set1_epi32(int(quantum));
        const auto inactive_value = _mm256_set1_epi32(30000);
        uint64_t source_active = 0;
        for (int ix = 0; ix < 73; ++ix)
            for (int iy = 0; iy < 73; ++iy) {
                const int x = ix - 36, y = iy - 36, ax = std::abs(x), ay = std::abs(y);
                const int xs = x < 0, ys = y < 0;
                const auto *vp = v.value[ys].data() +
                    ((size_t(source) * 139 + x + 69) * 12 + ay % 12) * 160;
                const auto *hp = h.value[xs].data() +
                    ((size_t(source) * (h.radius * 2 + 1) + y + h.radius) * 10 + ax % 10) * 160;
                const size_t base = (size_t(ix) * 73 + iy) * 160;
                auto *dst = output + base;
                const auto ycosts = _mm256_load_si256(reinterpret_cast<const __m256i *>(cy[ys]));
                const auto xcosts = _mm256_load_si256(reinterpret_cast<const __m256i *>(cx[xs]));
                const auto ky = _mm256_set1_epi32(ay / 12);
                const auto kx = _mm256_set1_epi32(ax / 10);
                const auto yfast = _mm256_set1_epi32(ay / 12 * cy[ys][0]);
                const auto xfast = _mm256_set1_epi32(ax / 10 * 125);
                for (int p = 0; p < 160; p += 8) {
                    const auto ab = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(xy_active.data() + base + p));
                    const auto inactive = _mm256_cmpeq_epi32(_mm256_cvtepu8_epi32(ab), zero);
                    // Packed inputs are contiguous in p; the residual transpose
                    // removes the strided byte lookup from the arithmetic loop.
                    __m256i raw;
                    if(saved_basis) raw=_mm256_cvtepi16_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(saved_basis->data()+base+p)));
                    else {
                    const auto a = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(vp + p));
                    const auto b = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(hp + p));
                    const auto af = _mm256_sub_epi32(_mm256_and_si256(a, mask4095), bias);
                    const auto bf = _mm256_sub_epi32(_mm256_and_si256(b, mask4095), bias);
                    const auto ad = _mm256_and_si256(_mm256_srli_epi32(a, 16), mask255);
                    // Original fixed q4 basis: halfdelta=2*((ad>>1)+((ad&3)==3)).
                    const auto round = _mm256_and_si256(
                        _mm256_cmpeq_epi32(_mm256_and_si256(ad, mask3), mask3), one);
                    const auto twice_halfdelta = _mm256_slli_epi32(
                        _mm256_add_epi32(_mm256_srli_epi32(ad, 1), round), 2);
                    const auto yi = _mm256_and_si256(_mm256_srli_epi32(a, 12), mask7);
                    const auto xi = _mm256_and_si256(_mm256_srli_epi32(b, 12), mask7);
                    const auto av = _mm256_min_epi32(_mm256_add_epi32(af, yfast),
                        _mm256_add_epi32(_mm256_sub_epi32(af, twice_halfdelta),
                            _mm256_mullo_epi32(ky, _mm256_permutevar8x32_epi32(ycosts, yi))));
                    const auto bd = _mm256_and_si256(_mm256_srli_epi32(b, 16), mask255);
                    const auto bv = _mm256_min_epi32(_mm256_add_epi32(bf, xfast),
                        _mm256_add_epi32(_mm256_sub_epi32(bf, _mm256_slli_epi32(bd, 1)),
                            _mm256_mullo_epi32(kx, _mm256_permutevar8x32_epi32(xcosts, xi))));
                        raw=_mm256_max_epi32(av,bv);
                    }
                    const auto rb = _mm_loadu_si128(reinterpret_cast<const __m128i *>(xy_residual.data() + base + p));
                    const auto r = _mm256_cvtepi16_epi32(rb);
                    auto value = _mm256_max_epi32(zero,
                        _mm256_add_epi32(raw, _mm256_mullo_epi32(qv, r)));
                    const auto overflow = _mm256_andnot_si256(inactive,
                        _mm256_cmpgt_epi32(value, _mm256_set1_epi32(29999)));
                    if (_mm256_movemask_epi8(overflow))
                        throw std::runtime_error("corner precision value overflow");
                    value = _mm256_blendv_epi8(value, inactive_value, inactive);
                    const auto packed = _mm_packus_epi32(_mm256_castsi256_si128(value),
                                                        _mm256_extracti128_si256(value, 1));
                    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst + p), packed);
                    source_active += 8 - unsigned(__builtin_popcount(unsigned(
                        _mm256_movemask_ps(_mm256_castsi256_ps(inactive)))));
                }
            }

    return source_active;
}


// 缓存每页在canonical写入时才触碰；THP减少273MB连续缓存的4KB缺页开销。
class CanonicalStorage {
    uint16_t *pointer;
    static constexpr size_t BYTES=CANONICAL_SOURCES*S*sizeof(uint16_t);
  public:
    CanonicalStorage() {
        void *memory=mmap(nullptr,BYTES,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
        require(memory!=MAP_FAILED,"canonical cache allocation");
        pointer=static_cast<uint16_t*>(memory);
        madvise(pointer,BYTES,MADV_HUGEPAGE);
    }
    ~CanonicalStorage() {munmap(pointer,BYTES);}
    CanonicalStorage(const CanonicalStorage&)=delete;
    CanonicalStorage& operator=(const CanonicalStorage&)=delete;
    uint16_t *data() {return pointer;}
    const uint16_t *data() const {return pointer;}
};

// 逐源恢复canonical原码或logic严格码补丁，缓存只包含160 canonical输入。
class Reader {
    std::unique_ptr<FILE,int(*)(FILE*)> canonical_file,patch_file;
    CanonicalStorage canonical;
    std::vector<uint8_t> xy_active;
    std::vector<int16_t> xy_residual,saved_basis;
    int next_source=0;
  public:
    unsigned quantum=2;
    uint64_t active_count=0,escape_count=0;
    std::vector<int8_t> codes;
    std::vector<int16_t> residual;

    // 目录内恰好两项独立资产；禁止读208源旧QCOR代替新格式。
    explicit Reader(const std::string &directory)
      : canonical_file(fopen((directory+"/corner_core36_q2_r12_s160.pack").c_str(),"rb"),fclose),
        patch_file(fopen((directory+"/corner_core36_q2_r12_logic.cderive").c_str(),"rb"),fclose),
        canonical(),xy_active(S),xy_residual(S),saved_basis(S),codes(S),residual(S) {
        require(bool(canonical_file)&&bool(patch_file),"missing derived corner asset");
        char magic[8];read_exact(canonical_file.get(),magic,8);
        require(!std::memcmp(magic,"QCORv1\0\0",8) && read_u32(canonical_file.get())==2 &&
                read_u32(canonical_file.get())==CANONICAL_SOURCES && read_u32(canonical_file.get())==SIDE &&
                read_u32(canonical_file.get())==TARGETS,"canonical QCOR schema");
        read_exact(patch_file.get(),magic,8);
        require(!std::memcmp(magic,"CSDER1\0\0",8) && read_u32(patch_file.get())==1 &&
                read_u32(patch_file.get())==2 && read_u32(patch_file.get())==CANONICAL_SOURCES &&
                read_u32(patch_file.get())==TOTAL_SOURCES && read_u32(patch_file.get())==SIDE &&
                read_u32(patch_file.get())==TARGETS,"logic patch schema");
        uint8_t reserved[32];read_exact(patch_file.get(),reserved,32);
        for(auto byte:reserved) require(byte==0,"patch reserved bytes");
    }

    // 反构原q码，127始终只表示inactive；逃逸值自身可以等于127或32767。
    int code_at(size_t index) const {return codes[index]==-128?residual[index]:codes[index];}

    // 输出布局point-major×160，与冻结corner_precision_simd::Reader.source一致。
    template<class Vertical,class Horizontal>
    void source(int source,const Vertical &v,const Horizontal &h,uint16_t *output) {
        require(source==next_source++ && source<TOTAL_SOURCES,"source order");
        if(source<CANONICAL_SOURCES) {
            uint32_t escapes=read_u32(canonical_file.get());require(escapes<=S,"canonical escape count");
            read_exact(canonical_file.get(),codes.data(),S);
            std::vector<int16_t> escaped(escapes);read_exact(canonical_file.get(),escaped.data(),escapes*2);
            size_t used=0;
            size_t begin=0;
            while(begin<S) {
                const auto *found=static_cast<const int8_t*>(std::memchr(codes.data()+begin,0x80,S-begin));
                if(!found)break;
                size_t index=found-codes.data();
                require(used<escaped.size(),"missing canonical escape");
                int q=escaped[used++];require(q<-127 || q>126,"noncanonical escape");residual[index]=q;
                begin=index+1;
            }
            require(used==escaped.size(),"unused canonical escape");escape_count+=escapes;
        } else {
            uint32_t active=read_u32(patch_file.get()),escapes=read_u32(patch_file.get()),code_bytes=read_u32(patch_file.get());
            require(active<=S && escapes<=active && code_bytes==(active+3)/4,"logic block dimensions");
            std::vector<uint8_t> mask(MASK_BYTES),bits(code_bytes);
            std::vector<int16_t> escaped(escapes),prediction;
            read_exact(patch_file.get(),mask.data(),mask.size());read_exact(patch_file.get(),bits.data(),bits.size());
            read_exact(patch_file.get(),escaped.data(),escapes*2);
            predict_q_prepared(source,canonical.data(),v,h,prediction,saved_basis);
            size_t used=0,used_escapes=0;
            std::fill(codes.begin(),codes.end(),int8_t(127));
            for(size_t byte=0;byte<MASK_BYTES;++byte) {
              unsigned active_bits=mask[byte];
              while(active_bits) {
                unsigned lane=__builtin_ctz(active_bits);active_bits&=active_bits-1;
                size_t index=byte*8+lane;
                require(index<S,"logic mask padding");
                require(used<active,"active rank exhausted");
                unsigned token=(bits[used>>2]>>(2*(used&3)))&3;++used;
                int delta=token==1?-1:token==2?1:0;
                if(token==3) {require(used_escapes<escapes,"logic escape exhausted");delta=escaped[used_escapes++];}
                size_t target=index/POINTS,point=index%POINTS;
                int q=int(prediction[point*TARGETS+target])+delta;
                require(q>=-32768 && q<=32767,"restored q overflow");
                codes[index]=(q>=-127 && q<=126)?int8_t(q):int8_t(-128);
                residual[index]=int16_t(q);escape_count+=codes[index]==-128;
              }
            }
            require(used==active && used_escapes==escapes,"logic terminal counts");
        }
        active_count+=expand_codes(source,codes,residual,v,h,output,xy_active,xy_residual,source>=CANONICAL_SOURCES?&saved_basis:nullptr);
        if(source<CANONICAL_SOURCES) prepare_canonical(source,output,v,h,canonical.data()+size_t(source)*S);
    }

    // 全208源读取后两项文件都必须恰好EOF，拒绝未用尾部或I/O错误。
    void finish() {
        require(next_source==TOTAL_SOURCES && fgetc(canonical_file.get())==EOF && !ferror(canonical_file.get()) &&
                fgetc(patch_file.get())==EOF && !ferror(patch_file.get()),"asset terminal length");
    }
};

// 生产入口：逐源展开最终288目标，不额外保存完整638MB副本。
template<class Vertical,class Horizontal>
inline void load_expand(const std::string &directory,const Vertical &v,const Horizontal &h,uint16_t *output) {
    Reader reader(directory);std::vector<uint16_t> one(S);
    for(int source=0;source<TOTAL_SOURCES;++source) {
        reader.source(source,v,h,one.data());
        corner_expand::source(one.data(),output+size_t(source)*POINTS*288,source);
    }
    reader.finish();
}
} // namespace corner_source
