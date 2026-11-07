#include "sprint_horizontal_masks.hpp"
#include "../../../tables/sprint_core_words.hpp"
#pragma once
#include "../../../components/source-derived/hdecoder.hpp"
#include "../seed_reader/uninitialized_bytes.hpp"
#include "../far_expand/transpose32.hpp"

namespace hcore_load_kernel {
inline void transpose16(const __m128i (&r)[8],__m128i (&c)[8]) {
    const auto t0=_mm_unpacklo_epi16(r[0],r[1]),t1=_mm_unpackhi_epi16(r[0],r[1]);
    const auto t2=_mm_unpacklo_epi16(r[2],r[3]),t3=_mm_unpackhi_epi16(r[2],r[3]);
    const auto t4=_mm_unpacklo_epi16(r[4],r[5]),t5=_mm_unpackhi_epi16(r[4],r[5]);
    const auto t6=_mm_unpacklo_epi16(r[6],r[7]),t7=_mm_unpackhi_epi16(r[6],r[7]);
    const auto u0=_mm_unpacklo_epi32(t0,t2),u1=_mm_unpackhi_epi32(t0,t2);
    const auto u2=_mm_unpacklo_epi32(t1,t3),u3=_mm_unpackhi_epi32(t1,t3);
    const auto u4=_mm_unpacklo_epi32(t4,t6),u5=_mm_unpackhi_epi32(t4,t6);
    const auto u6=_mm_unpacklo_epi32(t5,t7),u7=_mm_unpackhi_epi32(t5,t7);
    c[0]=_mm_unpacklo_epi64(u0,u4);c[1]=_mm_unpackhi_epi64(u0,u4);
    c[2]=_mm_unpacklo_epi64(u1,u5);c[3]=_mm_unpackhi_epi64(u1,u5);
    c[4]=_mm_unpacklo_epi64(u2,u6);c[5]=_mm_unpackhi_epi64(u2,u6);
    c[6]=_mm_unpacklo_epi64(u3,u7);c[7]=_mm_unpackhi_epi64(u3,u7);
}
// Fast is an independent first pass. Every recurrence reads a previously
// range-checked fast-only word, never a word containing metadata fields.
inline void fast(const uint8_t* bytes,size_t records,int sources,size_t points,
                 uint32_t* output,int quant) {
    hsource_derived::require(quant==4 && records==size_t(sources)*points*160,"SIMD H fast shape/q4");
    const auto zero=_mm256_setzero_si256(),maximum=_mm256_set1_epi32(4095);
    for(int source=0;source<sources;++source) {
        size_t point=0;
        for(;point+8<=points;point+=8)for(int target=0;target<160;target+=8) {
            __m128i rows[8],columns[8];
            for(int lane=0;lane<8;++lane) {
                const size_t disk=(size_t(source)*160+target+lane)*points+point;
                const auto lo=_mm_loadl_epi64(reinterpret_cast<const __m128i*>(bytes+disk));
                const auto hi=_mm_loadl_epi64(reinterpret_cast<const __m128i*>(bytes+records+disk));
                rows[lane]=_mm_unpacklo_epi8(lo,hi);
            }
            transpose16(rows,columns);
            for(int lane=0;lane<8;++lane) {
                const size_t runtime=(size_t(source)*points+point+lane)*160+target;
                auto value=_mm256_cvtepi16_epi32(columns[lane]);
                if(point>=120) {
                    const auto previous=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(output+runtime-120*160));
                    value=_mm256_add_epi32(value,_mm256_srli_epi32(previous,2));
                }
                value=_mm256_slli_epi32(value,2);
                const auto bad=_mm256_or_si256(_mm256_cmpgt_epi32(zero,value),_mm256_cmpgt_epi32(value,maximum));
                hsource_derived::require(!_mm256_movemask_epi8(bad),"SIMD H base overflow");
                _mm256_storeu_si256(reinterpret_cast<__m256i*>(output+runtime),value);
            }
        }
        // points=970: only point968 and969, with no overread of either plane.
        for(;point<points;++point)for(int target=0;target<160;++target) {
            const size_t disk=(size_t(source)*160+target)*points+point;
            const size_t runtime=(size_t(source)*points+point)*160+target;
            int value=int16_t(uint16_t(bytes[disk])|(uint16_t(bytes[records+disk])<<8));
            if(point>=120)value+=int(output[runtime-120*160])/4;
            value*=4;hsource_derived::require(value>=0 && value<4096,"tail H base overflow");
            output[runtime]=uint32_t(value);
        }
    }
}
inline void meta_or(const uint8_t* ranks,const uint32_t* dictionary,unsigned count,
                    int sources,size_t points,uint32_t* output) {
    hsource_derived::require(count>=1 && count<=255,"SIMD H dictionary count");
    const auto maximum=_mm256_set1_epi32(int(count)-1);
    for(int source=0;source<sources;++source) {
        size_t point=0;
        for(;point+8<=points;point+=8)for(int target=0;target<160;target+=8) {
            __m256i rows[8],columns[8];
            for(int lane=0;lane<8;++lane) {
                const size_t disk=(size_t(source)*160+target+lane)*points+point;
                rows[lane]=_mm256_cvtepu8_epi32(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(ranks+disk)));
            }
            far_expand_tiles::transpose8x8(rows,columns);
            for(int lane=0;lane<8;++lane) {
                hsource_derived::require(!_mm256_movemask_epi8(_mm256_cmpgt_epi32(columns[lane],maximum)),"SIMD H dictionary rank overflow");
                const auto fields=_mm256_i32gather_epi32(reinterpret_cast<const int*>(dictionary),columns[lane],4);
                auto* to=reinterpret_cast<__m256i*>(output+(size_t(source)*points+point+lane)*160+target);
                _mm256_storeu_si256(to,_mm256_or_si256(_mm256_loadu_si256(to),fields));
            }
        }
        for(;point<points;++point)for(int target=0;target<160;++target) {
            const size_t disk=(size_t(source)*160+target)*points+point;
            const unsigned rank=ranks[disk];hsource_derived::require(rank<count,"tail H dictionary rank overflow");
            output[(size_t(source)*points+point)*160+target]|=dictionary[rank];
        }
    }
}
}
#pragma once
// H48q4n canonical160 + logic48严格补丁schema1；仅依赖冻结arch/srcmap。
// 内部保留原磁盘d/c，最后执行原dominant归一化，恢复完整208*97*10*160 uint32。
#include "../../../architecture/arch_data.hpp"
#include "../../../architecture/core_data.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>
#if defined(__AVX2__)
#include <immintrin.h>
#endif

namespace hsource_derived_fast {
inline constexpr int CANONICAL_SOURCES=160, TOTAL_SOURCES=208, TARGETS=160;
inline constexpr int COORDINATES=97, REMAINDERS=10, Y_RADIUS=48, Y_PERIOD=12;
inline constexpr size_t RECORDS_PER_SOURCE=size_t(COORDINATES)*REMAINDERS*TARGETS;
inline constexpr size_t CANONICAL_RECORDS=size_t(CANONICAL_SOURCES)*RECORDS_PER_SOURCE;
inline constexpr size_t DERIVED_RECORDS=size_t(TOTAL_SOURCES-CANONICAL_SOURCES)*RECORDS_PER_SOURCE;
inline constexpr size_t FULL_RECORDS=size_t(TOTAL_SOURCES)*RECORDS_PER_SOURCE;
inline constexpr size_t HEADER_BYTES=128, MASK_BYTES=(DERIVED_RECORDS+7)/8;
inline constexpr int COSTS[2][7]={{125,126,127,128,133,134,134},{125,129,131,132,133,134,135}};
inline constexpr uint8_t MAGIC[8]={'H','S','D','E','R','1',0,0};
// 统一报告格式边界错误，不允许未验证数据静默变成预测偏差。
inline void require(bool condition, const char *message) {
    if (!condition) throw std::runtime_error(std::string("hsource-derived: ")+message);
}

// 从固定小端字段取整数，避免未对齐读与宿主结构体padding改变持久格式。
inline uint32_t read32(const uint8_t *data) {
    return uint32_t(data[0]) | (uint32_t(data[1])<<8) | (uint32_t(data[2])<<16) | (uint32_t(data[3])<<24);
}

// 解码64位小端计数，文件大小计算始终保留64位。
inline uint64_t read64(const uint8_t *data) {
    return uint64_t(read32(data)) | (uint64_t(read32(data+4))<<32);
}

// 读取独立资产，已知长度时同时拒绝截断和追加内容。
inline seed_reader_storage::Bytes read_file(const std::string &path, size_t expected=0) {
    std::ifstream stream(path, std::ios::binary | std::ios::ate);
    require(bool(stream), "missing asset");
    auto measured = stream.tellg();
    require(measured >= 0, "asset length unavailable");
    size_t length = size_t(measured);
    require(!expected || length == expected, "asset length mismatch");
    seed_reader_storage::Bytes bytes(length);
    stream.seekg(0);
    require(bool(stream.read(reinterpret_cast<char *>(bytes.data()), length)), "short asset");
    require(stream.peek()==std::char_traits<char>::eof() && !stream.bad(),"asset trailing/read error");
    return bytes;
}

// 对应运行表逐source/coord/remainder/target的唯一索引。
inline size_t runtime_index(int source, int coordinate, int remainder, int target=0) {
    return (((size_t(source)*COORDINATES+coordinate)*REMAINDERS+remainder)*TARGETS+target);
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


// 对任意正周期作数学floor分解，负位移余数同样非负。
inline std::pair<int,int> divide(int value,int period) {
    int remainder=(value%period+period)%period;
    return {remainder,(value-remainder)/period};
}

// 整数round-to-even，保证与原q4生成器的负数及半整数语义一致。
inline int round_even(int value,int quantum) {
    auto [remainder,quotient]=divide(value,quantum);
    if(remainder*2>quantum || (remainder*2==quantum && (quotient&1))) ++quotient;
    return quotient*quantum;
}

// 将原磁盘d恢复成生产runtime半delta，包括dominant=255的特殊码。
inline int runtime_delta(int sign,int category,int disk_delta) {
    require(category>=0 && category<(sign?7:6),"category overflow");
    int delta=disk_delta==255 ? 6*(COSTS[sign][category]-125) : 2*disk_delta;
    require(delta>=0 && delta<=255,"runtime delta overflow");
    return delta;
}

#if defined(__AVX2__) && !defined(HSOURCE_DERIVED_SCALAR)
// canonical同一几何点仅解包一次；160入口的7类小块由所有48logic源共同复用。
struct alignas(32) PreparedCanonical {
    int value[7][TARGETS];
    uint8_t active[TARGETS/8];
};

// SIMD整数round-to-even(q4)，二补码低位实现同时覆盖负截距。
inline __m256i round_four_even(__m256i value) {
    auto odd=_mm256_and_si256(_mm256_srai_epi32(value,2),_mm256_set1_epi32(1));
    return _mm256_and_si256(_mm256_add_epi32(value,_mm256_add_epi32(_mm256_set1_epi32(1),odd)),_mm256_set1_epi32(-4));
}

// 共享canonical chosen慢线，再对每logic源加Arc/minpool；输出仍是原磁盘d/c预测码。
inline void predict_logic_sources_shared(int sign,sprint_storage::CoreWords& output) {
    require(sign>=0 && sign<2 && output.size()==FULL_RECORDS,"shared prediction shape/sign");
    const auto &hops=logic_hops();
    std::array<SourceHop,CANONICAL_SOURCES> identity{};
    std::array<bool,CANONICAL_SOURCES> present{};
    std::vector<int> used;
    for(const auto &source:hops) for(auto hop:source) {
        if(!present[hop.source]) {present[hop.source]=true;identity[hop.source]=hop;used.push_back(hop.source);}
        else require(identity[hop.source].dx==hop.dx && identity[hop.source].dy==hop.dy,"canonical net displacement ambiguity");
    }
    struct alignas(32) Narrow { int16_t value[7][TARGETS]; uint8_t active[TARGETS/16]; };
    const auto pack=[](__m256i a,__m256i b){return _mm256_permute4x64_epi64(_mm256_packs_epi32(a,b),0xd8);};
    std::vector<Narrow> prepared(CANONICAL_SOURCES);
    int gain[10][7][1024]{};
    const int categories=sign?7:6;
    for(int remainder=0;remainder<10;++remainder)
        for(int category=1;category<categories;++category)
            for(int delta=1;delta<1024;++delta)
                for(int kx=3;kx<12;++kx) {
                    int displacement=10*kx+remainder;
                    if(displacement>36) gain[remainder][category][delta]+=(120-displacement)*
                        std::max(0,delta-kx*(COSTS[sign][category]-125));
                }
    const auto cost_difference=sign?_mm256_setr_epi32(0,4,6,7,8,9,10,0):_mm256_setr_epi32(0,1,2,3,8,9,9,0);
    for(int coordinate=0;coordinate<COORDINATES;++coordinate)
        for(int remainder=0;remainder<REMAINDERS;++remainder) {
            // canonical word保留磁盘delta255，此处只转换一次用于全部源的一跳代价。
            for(int source:used) {
                auto hop=identity[source];
                auto [shifted_r,shift]=divide(remainder-hop.dx*(sign?-1:1),REMAINDERS);
                int shifted_y=coordinate-Y_RADIUS-hop.dy,extrapolation=0;
                while(shifted_y>Y_RADIUS) {shifted_y-=Y_PERIOD;extrapolation+=127;}
                while(shifted_y<-Y_RADIUS) {shifted_y+=Y_PERIOD;extrapolation+=125;}
                const uint32_t *input=output.data()+runtime_index(source,shifted_y+Y_RADIUS,shifted_r);
                auto &entry=prepared[source];
                for(int target=0;target<TARGETS;target+=16){
                    auto lo=_mm256_loadu_si256((const __m256i*)(input+target)),hi=_mm256_loadu_si256((const __m256i*)(input+target+8));
                    auto lit=[](int a){return _mm256_set1_epi16(short(a));};
                    auto fast=pack(_mm256_and_si256(lo,_mm256_set1_epi32(4095)),_mm256_and_si256(hi,_mm256_set1_epi32(4095)));
                    auto category=_mm256_and_si256(pack(_mm256_srli_epi32(_mm256_slli_epi32(lo,17),29),_mm256_srli_epi32(_mm256_slli_epi32(hi,17),29)),lit(7));
                    auto delta=pack(_mm256_srli_epi32(lo,16),_mm256_srli_epi32(hi,16));
                    auto is255=_mm256_cmpeq_epi16(delta,lit(255));
                    auto cost=_mm256_and_si256(_mm256_shuffle_epi8(_mm256_broadcastsi128_si256(
                        sign?_mm_setr_epi8(0,4,6,7,8,9,10,0,0,0,0,0,0,0,0,0):_mm_setr_epi8(0,1,2,3,8,9,9,0,0,0,0,0,0,0,0,0)),category),lit(255));
                    delta=_mm256_blendv_epi8(_mm256_slli_epi16(delta,1),_mm256_mullo_epi16(cost,lit(6)),is255);
                    const auto slow=_mm256_sub_epi16(fast,_mm256_slli_epi16(delta,1));
                    _mm256_store_si256((__m256i*)(entry.value[0]+target),_mm256_add_epi16(fast,lit(extrapolation+shift*COSTS[sign][0])));
                    unsigned active=0;
                    #pragma GCC unroll 6
                    for(int c=1;c<7;++c){
                        auto matching=_mm256_cmpeq_epi16(category,lit(c));
                        if(_mm256_testz_si256(matching,matching))continue;
                        active|=1u<<c;
                        auto candidate=_mm256_add_epi16(slow,lit(extrapolation+shift*COSTS[sign][c]));
                        _mm256_store_si256((__m256i*)(entry.value[c]+target),_mm256_blendv_epi8(lit(16000),candidate,matching));
                    }
                    entry.active[target/16]=uint8_t(active);
                }
            }
            for(int source=CANONICAL_SOURCES;source<TOTAL_SOURCES;++source) {
                alignas(32) int16_t minimum[7][TARGETS];
                for(auto &category:minimum) std::fill(std::begin(category),std::end(category),16000);
                unsigned selected=sprint_horizontal_masks::masks[(source-CANONICAL_SOURCES)*122+(coordinate*REMAINDERS+remainder)/8];
                while(selected){
                    const unsigned j=__builtin_ctz(selected);selected&=selected-1;
                    const auto hop=hops[source-CANONICAL_SOURCES][j];
                    const auto &entry=prepared[hop.source];
                    auto cost=_mm256_set1_epi16(hop.cost);
                    for(int target=0;target<TARGETS;target+=16) {
                        auto fast=_mm256_load_si256(reinterpret_cast<const __m256i *>(entry.value[0]+target));
                        auto old=_mm256_load_si256(reinterpret_cast<const __m256i *>(minimum[0]+target));
                        _mm256_store_si256(reinterpret_cast<__m256i *>(minimum[0]+target),_mm256_min_epi16(old,_mm256_add_epi16(fast,cost)));
                        unsigned active=entry.active[target/16];
                        while(active) {
                            int code=__builtin_ctz(active);active&=active-1;
                            auto value=_mm256_load_si256(reinterpret_cast<const __m256i *>(entry.value[code]+target));
                            auto previous=_mm256_load_si256(reinterpret_cast<const __m256i *>(minimum[code]+target));
                            _mm256_store_si256(reinterpret_cast<__m256i *>(minimum[code]+target),_mm256_min_epi16(previous,_mm256_add_epi16(value,cost)));
                        }
                    }
                }
                auto *destination=output.data()+runtime_index(source,coordinate,remainder);
                for(int target=0;target<TARGETS;target+=8) {
                    auto fast=_mm256_cvtepi16_epi32(_mm_load_si128(reinterpret_cast<const __m128i *>(minimum[0]+target)));
                    auto best_gain=_mm256_setzero_si256(),best_category=best_gain,best_delta=best_gain;
                    #pragma GCC unroll 6
                    for(int category=1;category<7;++category) {
                        auto slow=_mm256_cvtepi16_epi32(_mm_load_si128(reinterpret_cast<const __m128i *>(minimum[category]+target)));
                        auto delta=_mm256_sub_epi32(fast,slow);
                        auto index=_mm256_min_epi32(_mm256_max_epi32(delta,_mm256_setzero_si256()),_mm256_set1_epi32(1023));
                        auto benefit=_mm256_i32gather_epi32(gain[remainder][category],index,4);
                        auto wins=_mm256_cmpgt_epi32(benefit,best_gain);
                        best_gain=_mm256_max_epi32(best_gain,benefit);
                        best_category=_mm256_blendv_epi8(best_category,_mm256_set1_epi32(category),wins);
                        best_delta=_mm256_blendv_epi8(best_delta,delta,wins);
                    }
                    // scalar先做q2半delta，再独立q4截距与dominant，全部步骤保持原顺序。
                    auto odd=_mm256_and_si256(_mm256_cmpeq_epi32(_mm256_and_si256(best_delta,_mm256_set1_epi32(3)),
                        _mm256_set1_epi32(3)),_mm256_set1_epi32(1));
                    auto half=_mm256_min_epi32(_mm256_add_epi32(_mm256_srli_epi32(best_delta,1),odd),_mm256_set1_epi32(255));
                    auto slow=_mm256_sub_epi32(fast,_mm256_slli_epi32(half,1));
                    auto fast_quantized=round_four_even(fast),slow_quantized=round_four_even(slow);
                    auto difference=_mm256_sub_epi32(fast_quantized,slow_quantized);
                    auto cost=_mm256_permutevar8x32_epi32(cost_difference,best_category);
                    auto eleven=_mm256_add_epi32(cost,_mm256_add_epi32(_mm256_slli_epi32(cost,3),_mm256_slli_epi32(cost,1)));
                    auto dominant=_mm256_and_si256(_mm256_cmpgt_epi32(cost,_mm256_setzero_si256()),_mm256_cmpgt_epi32(difference,eleven));
                    auto twelve=_mm256_add_epi32(_mm256_slli_epi32(cost,3),_mm256_slli_epi32(cost,2));
                    fast_quantized=_mm256_blendv_epi8(fast_quantized,_mm256_add_epi32(slow_quantized,twelve),dominant);
                    auto disk_delta=_mm256_blendv_epi8(_mm256_srli_epi32(difference,2),_mm256_set1_epi32(255),dominant);
                    auto bad=_mm256_or_si256(_mm256_cmpgt_epi32(_mm256_setzero_si256(),fast_quantized),
                        _mm256_or_si256(_mm256_cmpgt_epi32(fast_quantized,_mm256_set1_epi32(4095)),_mm256_cmpgt_epi32(disk_delta,_mm256_set1_epi32(255))));
                    require(!_mm256_movemask_epi8(bad),"shared predicted field overflow");
                    auto word=_mm256_or_si256(fast_quantized,_mm256_or_si256(_mm256_slli_epi32(best_category,12),_mm256_slli_epi32(disk_delta,16)));
                    _mm256_storeu_si256(reinterpret_cast<__m256i *>(destination+target),word);
                }
            }
        }
}
#endif

// 用canonical160原磁盘word一跳预测48源；所有预测误差随后严格补回。
inline void predict_logic_sources(int sign,sprint_storage::CoreWords& output) {
#if defined(__AVX2__) && !defined(HSOURCE_DERIVED_SCALAR)
    predict_logic_sources_shared(sign,output);
    return;
#endif
    require(sign>=0 && sign<2 && output.size()==FULL_RECORDS,"prediction shape/sign");
    int gain[10][7][1024]{};
    int categories=sign?7:6;
    for(int remainder=0;remainder<10;++remainder)
        for(int category=1;category<categories;++category)
            for(int delta=1;delta<1024;++delta)
                for(int kx=3;kx<12;++kx) {
                    int displacement=10*kx+remainder;
                    if(displacement>36) gain[remainder][category][delta]+=(120-displacement)*
                        std::max(0,delta-kx*(COSTS[sign][category]-125));
                }
    const auto &hops=logic_hops();
    for(int source=CANONICAL_SOURCES;source<TOTAL_SOURCES;++source)
        for(int coordinate=0;coordinate<COORDINATES;++coordinate)
            for(int remainder=0;remainder<REMAINDERS;++remainder) {
                int minimum[7][TARGETS];
                for(auto &category:minimum) std::fill(std::begin(category),std::end(category),100000000);
                for(auto hop:hops[source-CANONICAL_SOURCES]) {
                    auto [shifted_r,shift]=divide(remainder-hop.dx*(sign?-1:1),REMAINDERS);
                    int shifted_y=coordinate-Y_RADIUS-hop.dy,extrapolation=0;
                    while(shifted_y>Y_RADIUS) {shifted_y-=Y_PERIOD;extrapolation+=127;}
                    while(shifted_y<-Y_RADIUS) {shifted_y+=Y_PERIOD;extrapolation+=125;}
                    const auto *input=output.data()+runtime_index(hop.source,shifted_y+Y_RADIUS,shifted_r);
                    for(int target=0;target<TARGETS;++target) {
                        uint32_t word=input[target];
                        int fast=int(word&4095)-64+extrapolation,category=(word>>12)&7;
                        int delta=runtime_delta(sign,category,(word>>16)&255);
                        minimum[0][target]=std::min(minimum[0][target],hop.cost+fast+shift*125);
                        if(category) minimum[category][target]=std::min(minimum[category][target],
                            hop.cost+fast-2*delta+shift*COSTS[sign][category]);
                    }
                }
                auto *destination=output.data()+runtime_index(source,coordinate,remainder);
                for(int target=0;target<TARGETS;++target) {
                    int fast=minimum[0][target],best_category=0,best_delta=0,best_gain=0;
                    for(int category=1;category<categories;++category) {
                        int delta=fast-minimum[category][target];
                        if(delta>0 && gain[remainder][category][std::min(delta,1023)]>best_gain) {
                            best_gain=gain[remainder][category][std::min(delta,1023)];
                            best_category=category;best_delta=delta;
                        }
                    }
                    int half_delta=std::clamp(round_even(best_delta,2)/2,0,255);
                    int slow=fast-2*half_delta;
                    int fast_quantized=round_even(fast,4),slow_quantized=round_even(slow,4);
                    int difference=fast_quantized-slow_quantized;
                    int cost_difference=COSTS[sign][best_category]-125;
                    bool dominant=cost_difference>0 && difference>11*cost_difference;
                    if(dominant) {fast_quantized=slow_quantized+12*cost_difference;difference=12*cost_difference;}
                    int disk_delta=dominant?255:difference/4,fast_code=fast_quantized+64;
                    require(fast_code>=0 && fast_code<4096 && disk_delta>=0 && disk_delta<=255,"predicted field overflow");
                    destination[target]=uint32_t(fast_code)|(uint32_t(best_category)<<12)|(uint32_t(disk_delta)<<16);
                }
            }
}

// 恢复canonical160 fast的dy12 q4差分，联合meta字典直接保存原磁盘码。
inline void decode_horizontal_canonical(int sign,const seed_reader_storage::Bytes &fast,
                                        const seed_reader_storage::Bytes &meta,sprint_storage::CoreWords& output) {
    require(sign>=0 && sign<2 && fast.size()==2*CANONICAL_RECORDS,"canonical fast shape");
    require(meta.size()>=64 && std::memcmp(meta.data(),"HMDICT1\0",8)==0 && read32(meta.data()+8)==1,"canonical meta schema");
    unsigned count=read32(meta.data()+12);
    require(count>=1 && count<=255 && read64(meta.data()+16)==CANONICAL_RECORDS &&
            read64(meta.data()+24)==0 && meta.size()==64+2*count+CANONICAL_RECORDS,"canonical meta size");
    uint32_t dictionary[256]{};
    for(unsigned token=0;token<count;++token) {
        unsigned d=meta[64+2*token],c=meta[65+2*token];
        runtime_delta(sign,c,d);
        dictionary[token]=(uint32_t(c)<<12)|(uint32_t(d)<<16);
    }
    const uint8_t *ranks=meta.data()+64+2*count;
    output.clear();output.resize(FULL_RECORDS);
    hcore_load_kernel::fast(fast.data(),CANONICAL_RECORDS,CANONICAL_SOURCES,
                            size_t(COORDINATES)*REMAINDERS,output.data(),4);
    hcore_load_kernel::meta_or(ranks,dictionary,count,CANONICAL_SOURCES,
                             size_t(COORDINATES)*REMAINDERS,output.data());
}

// 应用逻辑48源严格补丁；长度、计数、类别和q4范围全部验证后才返回。
inline void apply_horizontal_patch(int sign,const seed_reader_storage::Bytes &bytes,sprint_storage::CoreWords& output) {
    require(bytes.size()>=HEADER_BYTES && std::memcmp(bytes.data(),MAGIC,8)==0,"patch magic");
    const auto *header=bytes.data();
    require(read32(header+8)==1 && read32(header+12)==2 && read32(header+16)==unsigned(sign) &&
            read32(header+20)==CANONICAL_SOURCES && read32(header+24)==TOTAL_SOURCES &&
            read32(header+28)==COORDINATES && read32(header+32)==REMAINDERS && read32(header+36)==4 &&
            read64(header+40)==DERIVED_RECORDS && read64(header+72)==2*CANONICAL_RECORDS &&
            read64(header+80)==CANONICAL_RECORDS && read64(header+88)==MASK_BYTES &&
            read32(header+96)==HEADER_BYTES,"patch schema/dimensions");
    size_t fast_count=read64(header+48),dictionary_count=read32(header+56),escape_count=read64(header+64);
    require(fast_count<=DERIVED_RECORDS && dictionary_count>0 && dictionary_count<=255 && escape_count<=DERIVED_RECORDS,"patch counts");
    size_t expected=HEADER_BYTES+MASK_BYTES+2*fast_count+2*dictionary_count+DERIVED_RECORDS+2*escape_count;
    require(bytes.size()==expected,"patch total size");
    const uint8_t *mask=header+HEADER_BYTES,*fast=mask+MASK_BYTES,*dictionary=fast+2*fast_count;
    const uint8_t *ranks=dictionary+2*dictionary_count,*escapes=ranks+DERIVED_RECORDS;
    size_t packed=0,fast_index=0,escape_index=0;
    require(dictionary[0]==0 && dictionary[1]==0,"sparse patch requires a zero first token");
    for (int source=CANONICAL_SOURCES;source<TOTAL_SOURCES;++source) {
        constexpr size_t plane=REMAINDERS*COORDINATES,block=plane*TARGETS;
        static_assert(block % 32==0);
        for(size_t linear=0;linear<block;linear+=32) {
            const size_t start=(source-CANONICAL_SOURCES)*block+linear;
            uint32_t fastbits;
            std::memcpy(&fastbits,mask+start/8,4);
            const auto encoded=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(ranks+start));
            unsigned active=~unsigned(_mm256_movemask_epi8(_mm256_cmpeq_epi8(encoded,_mm256_setzero_si256())))|fastbits;
            while(active) {
                unsigned lane=__builtin_ctz(active);active&=active-1;
                packed=start+lane;
                const auto off=linear+lane;
                const int target=int(off/plane),point=int(off%plane),coordinate=point/REMAINDERS,remainder=point%REMAINDERS;
                size_t index=runtime_index(source,coordinate,remainder,target);
                    uint32_t predicted=output[index];
                    int value=predicted&4095;
                    if(mask[packed>>3]&(1u<<(packed&7))) {
                        require(fast_index<fast_count,"fast patch exhausted");
                        value+=4*int16_t(uint16_t(fast[2*fast_index])|(uint16_t(fast[2*fast_index+1])<<8));
                        ++fast_index;
                    }
                    unsigned rank=ranks[packed],token;
                    if(rank==255) {
                        require(escape_index<escape_count,"meta escape exhausted");
                        token=unsigned(escapes[2*escape_index])|(unsigned(escapes[2*escape_index+1])<<8);
                        ++escape_index;
                    } else {
                        require(rank<dictionary_count,"meta dictionary rank");
                        token=unsigned(dictionary[2*rank])|(unsigned(dictionary[2*rank+1])<<8);
                    }
                    unsigned d=uint8_t((predicted>>16)+uint8_t(token));
                    unsigned c=uint8_t(((predicted>>12)&7)+uint8_t(token>>8));
                    require(value>=0 && value<4096 && !(value&3),"patched fast overflow");
                    runtime_delta(sign,c,d);
                    output[index]=uint32_t(value)|(uint32_t(c)<<12)|(uint32_t(d)<<16);
                
            }
        }
    }
    packed=DERIVED_RECORDS;
    require(packed==DERIVED_RECORDS && fast_index==fast_count && escape_index==escape_count,"patch terminal counts");
}

// 将完整磁盘word原地转为生产runtime半delta；包含255特例并检查类别/范围。
inline void normalize_runtime(int sign,sprint_storage::CoreWords& output) {
    require(sign>=0 && sign<2 && output.size()==FULL_RECORDS,"normalization shape/sign");
#if defined(__AVX2__) && !defined(HSOURCE_DERIVED_SCALAR)
    const auto cost_difference=sign?_mm256_setr_epi32(0,4,6,7,8,9,10,0):_mm256_setr_epi32(0,1,2,3,8,9,9,0);
    const auto maximum_category=_mm256_set1_epi32(sign?6:5);
    static_assert(FULL_RECORDS%8==0,"H normalization uses complete eight-word groups");
    for(size_t index=0;index<FULL_RECORDS;index+=8) {
        auto word=_mm256_loadu_si256(reinterpret_cast<const __m256i *>(output.data()+index));
        auto category=_mm256_and_si256(_mm256_srli_epi32(word,12),_mm256_set1_epi32(7));
        auto disk_delta=_mm256_and_si256(_mm256_srli_epi32(word,16),_mm256_set1_epi32(255));
        auto cost=_mm256_permutevar8x32_epi32(cost_difference,category);
        auto dominant_delta=_mm256_add_epi32(_mm256_slli_epi32(cost,2),_mm256_slli_epi32(cost,1));
        auto dominant=_mm256_cmpeq_epi32(disk_delta,_mm256_set1_epi32(255));
        auto delta=_mm256_blendv_epi8(_mm256_slli_epi32(disk_delta,1),dominant_delta,dominant);
        auto invalid=_mm256_or_si256(_mm256_cmpgt_epi32(category,maximum_category),_mm256_cmpgt_epi32(delta,_mm256_set1_epi32(255)));
        require(!_mm256_movemask_epi8(invalid),"normalization field overflow");
        auto runtime=_mm256_or_si256(_mm256_and_si256(word,_mm256_set1_epi32(65535)),_mm256_slli_epi32(delta,16));
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(output.data()+index),runtime);
    }
#else
    for(auto &word:output) {
        int category=(word>>12)&7,delta=runtime_delta(sign,category,(word>>16)&255);
        word=(word&65535)|(uint32_t(delta)<<16);
    }
#endif
}

// 从独立H三项文件恢复原208源runtime；返回数组布局和原hcorepack完全相同。
inline void load_horizontal(int sign,const std::string &directory,sprint_storage::CoreWords& output) {
    std::string stem=directory+"/hcore48q4n_s"+std::to_string(sign);
    auto fast=read_file(stem+"_s160_fast.pack",2*CANONICAL_RECORDS);
    auto meta=read_file(stem+"_s160_meta0.hmdict");
    decode_horizontal_canonical(sign,fast,meta,output);
    seed_reader_storage::Bytes().swap(fast);seed_reader_storage::Bytes().swap(meta);
    predict_logic_sources(sign,output);
    auto patch=read_file(stem+"_derived.hsderive");
    apply_horizontal_patch(sign,patch,output);
    normalize_runtime(sign,output);
}
} // namespace hsource_derived
