#include "../../tables/sprint_core_words.hpp"
#pragma once
// H48q4n canonical160 + logic48严格补丁schema1；仅依赖冻结arch/srcmap。
// 内部保留原磁盘d/c，最后执行原dominant归一化，恢复完整208*97*10*160 uint32。
#include "../../architecture/arch_data.hpp"
#include "../../architecture/core_data.hpp"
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

namespace hsource_derived {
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
inline std::vector<uint8_t> read_file(const std::string &path, size_t expected=0) {
    std::ifstream stream(path, std::ios::binary | std::ios::ate);
    require(bool(stream), "missing asset");
    auto measured = stream.tellg();
    require(measured >= 0, "asset length unavailable");
    size_t length = size_t(measured);
    require(!expected || length == expected, "asset length mismatch");
    std::vector<uint8_t> bytes(length);
    stream.seekg(0);
    require(bool(stream.read(reinterpret_cast<char *>(bytes.data()), length)), "short asset");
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
    std::vector<PreparedCanonical> prepared(CANONICAL_SOURCES);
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
                for(int target=0;target<TARGETS;target+=8) {
                    auto word=_mm256_loadu_si256(reinterpret_cast<const __m256i *>(input+target));
                    auto fast=_mm256_and_si256(word,_mm256_set1_epi32(4095));
                    auto category=_mm256_and_si256(_mm256_srli_epi32(word,12),_mm256_set1_epi32(7));
                    auto disk_delta=_mm256_and_si256(_mm256_srli_epi32(word,16),_mm256_set1_epi32(255));
                    auto dominant=_mm256_cmpeq_epi32(disk_delta,_mm256_set1_epi32(255));
                    auto cost=_mm256_permutevar8x32_epi32(cost_difference,category);
                    auto normalized=_mm256_add_epi32(_mm256_slli_epi32(cost,2),_mm256_slli_epi32(cost,1));
                    auto delta=_mm256_blendv_epi8(_mm256_slli_epi32(disk_delta,1),normalized,dominant);
                    auto base=_mm256_add_epi32(fast,_mm256_set1_epi32(extrapolation+shift*125));
                    _mm256_store_si256(reinterpret_cast<__m256i *>(entry.value[0]+target),base);
                    auto slow=_mm256_sub_epi32(fast,_mm256_slli_epi32(delta,1));
                    uint8_t active=0;
                    #pragma GCC unroll 6
                    for(int code=1;code<7;++code) {
                        auto matching=_mm256_cmpeq_epi32(category,_mm256_set1_epi32(code));
                        if(!_mm256_movemask_epi8(matching)) continue;
                        active|=uint8_t(1u<<code);
                        auto candidate=_mm256_add_epi32(slow,_mm256_set1_epi32(extrapolation+shift*COSTS[sign][code]));
                        auto selected=_mm256_blendv_epi8(_mm256_set1_epi32(100000000),candidate,matching);
                        _mm256_store_si256(reinterpret_cast<__m256i *>(entry.value[code]+target),selected);
                    }
                    entry.active[target/8]=active;
                }
            }
            for(int source=CANONICAL_SOURCES;source<TOTAL_SOURCES;++source) {
                alignas(32) int minimum[7][TARGETS];
                for(auto &category:minimum) std::fill(std::begin(category),std::end(category),100000000);
                for(auto hop:hops[source-CANONICAL_SOURCES]) {
                    const auto &entry=prepared[hop.source];
                    auto cost=_mm256_set1_epi32(hop.cost);
                    for(int target=0;target<TARGETS;target+=8) {
                        auto fast=_mm256_load_si256(reinterpret_cast<const __m256i *>(entry.value[0]+target));
                        auto old=_mm256_load_si256(reinterpret_cast<const __m256i *>(minimum[0]+target));
                        _mm256_store_si256(reinterpret_cast<__m256i *>(minimum[0]+target),_mm256_min_epi32(old,_mm256_add_epi32(fast,cost)));
                        unsigned active=entry.active[target/8];
                        while(active) {
                            int code=__builtin_ctz(active);active&=active-1;
                            auto value=_mm256_load_si256(reinterpret_cast<const __m256i *>(entry.value[code]+target));
                            auto previous=_mm256_load_si256(reinterpret_cast<const __m256i *>(minimum[code]+target));
                            _mm256_store_si256(reinterpret_cast<__m256i *>(minimum[code]+target),_mm256_min_epi32(previous,_mm256_add_epi32(value,cost)));
                        }
                    }
                }
                auto *destination=output.data()+runtime_index(source,coordinate,remainder);
                for(int target=0;target<TARGETS;target+=8) {
                    auto fast=_mm256_load_si256(reinterpret_cast<const __m256i *>(minimum[0]+target));
                    auto best_gain=_mm256_setzero_si256(),best_category=best_gain,best_delta=best_gain;
                    #pragma GCC unroll 6
                    for(int category=1;category<7;++category) {
                        auto slow=_mm256_load_si256(reinterpret_cast<const __m256i *>(minimum[category]+target));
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
inline void decode_horizontal_canonical(int sign,const std::vector<uint8_t> &fast,
                                        const std::vector<uint8_t> &meta,sprint_storage::CoreWords& output) {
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
    output.assign(FULL_RECORDS,0);
    size_t packed=0;
    for(int source=0;source<CANONICAL_SOURCES;++source)
        for(int target=0;target<TARGETS;++target)
            for(int coordinate=0;coordinate<COORDINATES;++coordinate)
                for(int remainder=0;remainder<REMAINDERS;++remainder,++packed) {
                    size_t index=runtime_index(source,coordinate,remainder,target);
                    int value=int16_t(uint16_t(fast[packed])|(uint16_t(fast[CANONICAL_RECORDS+packed])<<8));
                    if(coordinate>=Y_PERIOD) value+=int(output[index-Y_PERIOD*REMAINDERS*TARGETS]&4095)/4;
                    value*=4;
                    require(value>=0 && value<4096 && ranks[packed]<count,"canonical record overflow");
                    output[index]=uint32_t(value)|dictionary[ranks[packed]];
                }
}

// 应用逻辑48源严格补丁；长度、计数、类别和q4范围全部验证后才返回。
inline void apply_horizontal_patch(int sign,const std::vector<uint8_t> &bytes,sprint_storage::CoreWords& output) {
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
    for(int source=CANONICAL_SOURCES;source<TOTAL_SOURCES;++source)
        for(int target=0;target<TARGETS;++target)
            for(int coordinate=0;coordinate<COORDINATES;++coordinate)
                for(int remainder=0;remainder<REMAINDERS;++remainder,++packed) {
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
    std::vector<uint8_t>().swap(fast);std::vector<uint8_t>().swap(meta);
    predict_logic_sources(sign,output);
    auto patch=read_file(stem+"_derived.hsderive");
    apply_horizontal_patch(sign,patch,output);
    normalize_runtime(sign,output);
}
} // namespace hsource_derived
