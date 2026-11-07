#include "../../tables/sprint_core_words.hpp"
#pragma once
// V160 canonical + 48 logic源严格补丁格式schema1。
// 仅依赖冻结架构与srcmap；恢复与原corepack完全相同的208*139*12*160 uint32。
// 三项资产分别保存canonical fast/meta byteplanes和带SDERIV1头的派生补丁，
// 允许后续替换canonical fast的磁盘编码而保留相同已解码canonical语义。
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

namespace source_derived {
inline constexpr int CANONICAL_SOURCES = 160, TOTAL_SOURCES = 208, TARGETS = 160;
inline constexpr int COORDINATES = 139, REMAINDERS = 12, X_RADIUS = 69, PERIOD = 10;
inline constexpr size_t RECORDS_PER_SOURCE = size_t(COORDINATES) * REMAINDERS * TARGETS;
inline constexpr size_t CANONICAL_RECORDS = size_t(CANONICAL_SOURCES) * RECORDS_PER_SOURCE;
inline constexpr size_t DERIVED_RECORDS = size_t(TOTAL_SOURCES-CANONICAL_SOURCES) * RECORDS_PER_SOURCE;
inline constexpr size_t FULL_RECORDS = size_t(TOTAL_SOURCES) * RECORDS_PER_SOURCE;
inline constexpr size_t HEADER_BYTES = 128, MASK_BYTES = (DERIVED_RECORDS+7)/8;
inline constexpr int V_COSTS[2][6] = {{127,128,129,132,134,135},{125,130,132,133,134,135}};
inline constexpr uint8_t MAGIC[8] = {'S','D','E','R','I','V','1',0};

// 统一报告格式边界错误，不允许未验证数据静默变成预测偏差。
inline void require(bool condition, const char *message) {
    if (!condition) throw std::runtime_error(std::string("source-derived: ")+message);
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

// 数学floor拆分，负向dy跨周期时余数仍处于0..11。
inline std::pair<int,int> split_remainder(int value) {
    int remainder = (value%REMAINDERS+REMAINDERS)%REMAINDERS;
    return {remainder,(value-remainder)/REMAINDERS};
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

#if defined(__AVX2__) && !defined(SOURCE_DERIVED_SCALAR)
// 每个canonical入口的同一小块只解包一次；active标识实际存在的chosen慢线类别。
struct alignas(32) PreparedCanonical {
    int value[6][TARGETS];
    uint8_t active[TARGETS/8];
};

// 相同几何点上的canonical field解包由48个logic源共享，避免每条Arc重复类别比较。
inline void predict_logic_sources_shared(int sign,sprint_storage::CoreWords& output) {
    require(sign>=0 && sign<2 && output.size()==FULL_RECORDS,"shared prediction shape/sign");
    const auto &hops=logic_hops();
    std::array<SourceHop,CANONICAL_SOURCES> identity{};
    std::array<bool,CANONICAL_SOURCES> present{};
    std::vector<int> used;
    for (const auto &source:hops) for (auto hop:source) {
        if (!present[hop.source]) {
            present[hop.source]=true;identity[hop.source]=hop;used.push_back(hop.source);
        } else require(identity[hop.source].dx==hop.dx && identity[hop.source].dy==hop.dy,"canonical net displacement ambiguity");
    }
    std::vector<PreparedCanonical> prepared(CANONICAL_SOURCES);
    std::array<std::array<int,1024>,6> gain{};
    for (int category=1;category<6;++category)
        for (int delta=1;delta<1024;++delta)
            for (int ky=4;ky<=45;++ky)
                gain[category][delta]+=(46-ky)*std::max(0,delta-ky*(V_COSTS[sign][category]-V_COSTS[sign][0]));
    for (int coordinate=0;coordinate<COORDINATES;++coordinate)
        for (int remainder=0;remainder<REMAINDERS;++remainder) {
            // canonical代价已含投影周期与125外推，logic源只需再加各自Arc delay。
            for (int source:used) {
                auto hop=identity[source];
                int shifted_x=coordinate-X_RADIUS-hop.dx,extrapolation=0;
                while (shifted_x>X_RADIUS) { shifted_x-=PERIOD;extrapolation+=125; }
                while (shifted_x<-X_RADIUS) { shifted_x+=PERIOD;extrapolation+=125; }
                auto [shifted_r,shift]=split_remainder(remainder-hop.dy*(sign ? -1 : 1));
                const uint32_t *input=output.data()+runtime_index(source,shifted_x+X_RADIUS,shifted_r);
                auto &entry=prepared[source];
                for (int target=0;target<TARGETS;target+=8) {
                    auto word=_mm256_loadu_si256(reinterpret_cast<const __m256i *>(input+target));
                    auto fast=_mm256_and_si256(word,_mm256_set1_epi32(4095));
                    auto category=_mm256_and_si256(_mm256_srli_epi32(word,12),_mm256_set1_epi32(7));
                    auto delta=_mm256_and_si256(_mm256_srli_epi32(word,16),_mm256_set1_epi32(255));
                    auto base=_mm256_add_epi32(fast,_mm256_set1_epi32(extrapolation+shift*V_COSTS[sign][0]));
                    _mm256_store_si256(reinterpret_cast<__m256i *>(entry.value[0]+target),base);
                    auto slow=_mm256_sub_epi32(fast,_mm256_slli_epi32(delta,1));
                    uint8_t active=0;
                    #pragma GCC unroll 5
                    for (int code=1;code<6;++code) {
                        auto matching=_mm256_cmpeq_epi32(category,_mm256_set1_epi32(code));
                        if (!_mm256_movemask_epi8(matching)) continue;
                        active|=uint8_t(1u<<code);
                        auto candidate=_mm256_add_epi32(slow,_mm256_set1_epi32(extrapolation+shift*V_COSTS[sign][code]));
                        auto selected=_mm256_blendv_epi8(_mm256_set1_epi32(100000000),candidate,matching);
                        _mm256_store_si256(reinterpret_cast<__m256i *>(entry.value[code]+target),selected);
                    }
                    entry.active[target/8]=active;
                }
            }
            for (int source=CANONICAL_SOURCES;source<TOTAL_SOURCES;++source) {
                alignas(32) int minimum[6][TARGETS];
                for (auto &category:minimum) std::fill(std::begin(category),std::end(category),100000000);
                for (auto hop:hops[source-CANONICAL_SOURCES]) {
                    const auto &entry=prepared[hop.source];
                    auto cost=_mm256_set1_epi32(hop.cost);
                    for (int target=0;target<TARGETS;target+=8) {
                        auto fast=_mm256_load_si256(reinterpret_cast<const __m256i *>(entry.value[0]+target));
                        auto old=_mm256_load_si256(reinterpret_cast<const __m256i *>(minimum[0]+target));
                        _mm256_store_si256(reinterpret_cast<__m256i *>(minimum[0]+target),_mm256_min_epi32(old,_mm256_add_epi32(fast,cost)));
                        unsigned active=entry.active[target/8];
                        while (active) {
                            int code=__builtin_ctz(active);active&=active-1;
                            auto value=_mm256_load_si256(reinterpret_cast<const __m256i *>(entry.value[code]+target));
                            auto previous=_mm256_load_si256(reinterpret_cast<const __m256i *>(minimum[code]+target));
                            _mm256_store_si256(reinterpret_cast<__m256i *>(minimum[code]+target),
                                _mm256_min_epi32(previous,_mm256_add_epi32(value,cost)));
                        }
                    }
                }
                // 选择规则与逐源直接算法完全一致，严格比较保留相同首个最大gain。
                uint32_t *destination=output.data()+runtime_index(source,coordinate,remainder);
                for (int target=0;target<TARGETS;target+=8) {
                    auto fast=_mm256_load_si256(reinterpret_cast<const __m256i *>(minimum[0]+target));
                    auto best_gain=_mm256_setzero_si256(),best_category=best_gain,best_delta=best_gain;
                    #pragma GCC unroll 5
                    for (int category=1;category<6;++category) {
                        auto slow=_mm256_load_si256(reinterpret_cast<const __m256i *>(minimum[category]+target));
                        auto delta=_mm256_sub_epi32(fast,slow);
                        auto index=_mm256_min_epi32(_mm256_max_epi32(delta,_mm256_setzero_si256()),_mm256_set1_epi32(1023));
                        auto benefit=_mm256_i32gather_epi32(gain[category].data(),index,4);
                        auto wins=_mm256_cmpgt_epi32(benefit,best_gain);
                        best_gain=_mm256_max_epi32(best_gain,benefit);
                        best_category=_mm256_blendv_epi8(best_category,_mm256_set1_epi32(category),wins);
                        best_delta=_mm256_blendv_epi8(best_delta,delta,wins);
                    }
                    auto odd=_mm256_and_si256(_mm256_cmpeq_epi32(_mm256_and_si256(best_delta,_mm256_set1_epi32(3)),
                        _mm256_set1_epi32(3)),_mm256_set1_epi32(1));
                    auto quantized=_mm256_add_epi32(_mm256_srli_epi32(best_delta,1),odd);
                    auto bad=_mm256_or_si256(_mm256_cmpgt_epi32(_mm256_setzero_si256(),fast),
                        _mm256_or_si256(_mm256_cmpgt_epi32(fast,_mm256_set1_epi32(4095)),
                                         _mm256_cmpgt_epi32(quantized,_mm256_set1_epi32(255))));
                    require(!_mm256_movemask_epi8(bad),"shared prediction field overflow");
                    auto word=_mm256_or_si256(fast,_mm256_or_si256(_mm256_slli_epi32(best_category,12),_mm256_slli_epi32(quantized,16)));
                    _mm256_storeu_si256(reinterpret_cast<__m256i *>(destination+target),word);
                }
            }
        }
}
#endif

// 给定已恢复的canonical160 word，预测完整logic48 word；源间无逻辑依赖。
// 外域越过±69时只作同相位125外推，全部差异由严格补丁恢复。
inline void predict_logic_sources(int sign, sprint_storage::CoreWords& output) {
#if defined(__AVX2__) && !defined(SOURCE_DERIVED_SCALAR) && !defined(SOURCE_DERIVED_DIRECT_SIMD)
    predict_logic_sources_shared(sign,output);
    return;
#endif
    require(sign>=0 && sign<2 && output.size()==FULL_RECORDS,"prediction shape/sign");
    std::array<std::array<int,1024>,6> gain{};
    for (int category=1; category<6; ++category)
        for (int delta=1; delta<1024; ++delta)
            for (int ky=4; ky<=45; ++ky)
                gain[category][delta]+=(46-ky)*std::max(0,delta-ky*(V_COSTS[sign][category]-V_COSTS[sign][0]));
    const auto &hops=logic_hops();
    for (int source=CANONICAL_SOURCES; source<TOTAL_SOURCES; ++source)
        for (int coordinate=0; coordinate<COORDINATES; ++coordinate)
            for (int remainder=0; remainder<REMAINDERS; ++remainder) {
                alignas(32) int minimum[6][TARGETS];
                for (auto &category:minimum) std::fill(std::begin(category),std::end(category),100000000);
                for (auto hop:hops[source-CANONICAL_SOURCES]) {
                    int shifted_x=coordinate-X_RADIUS-hop.dx, extrapolation=0;
                    while (shifted_x>X_RADIUS) { shifted_x-=PERIOD; extrapolation+=125; }
                    while (shifted_x<-X_RADIUS) { shifted_x+=PERIOD; extrapolation+=125; }
                    auto [shifted_r,shift]=split_remainder(remainder-hop.dy*(sign ? -1 : 1));
                    const uint32_t *input=output.data()+runtime_index(hop.source,shifted_x+X_RADIUS,shifted_r);
                    int arc_and_shift=hop.cost+extrapolation;
#if defined(__AVX2__) && !defined(SOURCE_DERIVED_SCALAR)
                    // 160目标天然连续；八目标共用Arc/位移常数，以SIMD避免逐word类别分支。
                    const auto fast_add=_mm256_set1_epi32(arc_and_shift+shift*V_COSTS[sign][0]);
                    const auto arc_add=_mm256_set1_epi32(arc_and_shift);
                    for (int target=0;target<TARGETS;target+=8) {
                        auto word=_mm256_loadu_si256(reinterpret_cast<const __m256i *>(input+target));
                        auto fast=_mm256_and_si256(word,_mm256_set1_epi32(4095));
                        auto category=_mm256_and_si256(_mm256_srli_epi32(word,12),_mm256_set1_epi32(7));
                        auto delta=_mm256_and_si256(_mm256_srli_epi32(word,16),_mm256_set1_epi32(255));
                        auto fast_min=_mm256_load_si256(reinterpret_cast<const __m256i *>(minimum[0]+target));
                        fast_min=_mm256_min_epi32(fast_min,_mm256_add_epi32(fast,fast_add));
                        _mm256_store_si256(reinterpret_cast<__m256i *>(minimum[0]+target),fast_min);
                        auto slow=_mm256_add_epi32(_mm256_sub_epi32(fast,_mm256_slli_epi32(delta,1)),arc_add);
                        #pragma GCC unroll 5
                        for (int code=1;code<6;++code) {
                            auto matching=_mm256_cmpeq_epi32(category,_mm256_set1_epi32(code));
                            if (!_mm256_movemask_epi8(matching)) continue;
                            auto previous=_mm256_load_si256(reinterpret_cast<const __m256i *>(minimum[code]+target));
                            auto candidate=_mm256_add_epi32(slow,_mm256_set1_epi32(shift*V_COSTS[sign][code]));
                            auto chosen=_mm256_blendv_epi8(previous,_mm256_min_epi32(previous,candidate),matching);
                            _mm256_store_si256(reinterpret_cast<__m256i *>(minimum[code]+target),chosen);
                        }
                    }
#else
                    for (int target=0; target<TARGETS; ++target) {
                        uint32_t word=input[target];
                        int fast=int(word&4095), category=(word>>12)&7, delta=(word>>16)&255;
                        minimum[0][target]=std::min(minimum[0][target],arc_and_shift+fast+shift*V_COSTS[sign][0]);
                        if (category) minimum[category][target]=std::min(minimum[category][target],
                            arc_and_shift+fast-2*delta+shift*V_COSTS[sign][category]);
                    }
#endif
                }
                uint32_t *destination=output.data()+runtime_index(source,coordinate,remainder);
#if defined(__AVX2__) && !defined(SOURCE_DERIVED_SCALAR)
                // weightedGain严格使用同一查表与首个最大值顺序，量化仍是整数ties-even。
                for (int target=0;target<TARGETS;target+=8) {
                    auto fast=_mm256_load_si256(reinterpret_cast<const __m256i *>(minimum[0]+target));
                    auto best_gain=_mm256_setzero_si256(),best_category=best_gain,best_delta=best_gain;
                    #pragma GCC unroll 5
                    for (int category=1;category<6;++category) {
                        auto slow=_mm256_load_si256(reinterpret_cast<const __m256i *>(minimum[category]+target));
                        auto delta=_mm256_sub_epi32(fast,slow);
                        auto index=_mm256_min_epi32(_mm256_max_epi32(delta,_mm256_setzero_si256()),_mm256_set1_epi32(1023));
                        auto benefit=_mm256_i32gather_epi32(gain[category].data(),index,4);
                        auto wins=_mm256_cmpgt_epi32(benefit,best_gain);
                        best_gain=_mm256_max_epi32(best_gain,benefit);
                        best_category=_mm256_blendv_epi8(best_category,_mm256_set1_epi32(category),wins);
                        best_delta=_mm256_blendv_epi8(best_delta,delta,wins);
                    }
                    auto odd=_mm256_and_si256(_mm256_cmpeq_epi32(_mm256_and_si256(best_delta,_mm256_set1_epi32(3)),
                        _mm256_set1_epi32(3)),_mm256_set1_epi32(1));
                    auto quantized=_mm256_add_epi32(_mm256_srli_epi32(best_delta,1),odd);
                    auto bad=_mm256_or_si256(_mm256_cmpgt_epi32(_mm256_setzero_si256(),fast),
                        _mm256_or_si256(_mm256_cmpgt_epi32(fast,_mm256_set1_epi32(4095)),
                                         _mm256_cmpgt_epi32(quantized,_mm256_set1_epi32(255))));
                    require(!_mm256_movemask_epi8(bad),"prediction SIMD field overflow");
                    auto word=_mm256_or_si256(fast,_mm256_or_si256(_mm256_slli_epi32(best_category,12),_mm256_slli_epi32(quantized,16)));
                    _mm256_storeu_si256(reinterpret_cast<__m256i *>(destination+target),word);
                }
#else
                for (int target=0; target<TARGETS; ++target) {
                    int fast=minimum[0][target], best_gain=0, best_category=0, best_delta=0;
                    for (int category=1; category<6; ++category) {
                        int delta=fast-minimum[category][target];
                        if (delta<=0) continue;
                        int benefit=gain[category][std::min(delta,1023)];
                        if (benefit>best_gain) { best_gain=benefit; best_category=category; best_delta=delta; }
                    }
                    int quantized=(best_delta>>1)+((best_delta&3)==3);
                    require(fast>=0 && fast<4096 && quantized<256,"prediction field overflow");
                    destination[target]=uint32_t(fast)|(uint32_t(best_category)<<12)|(uint32_t(quantized)<<16);
                }
#endif
            }
}

// 恢复canonical160原byteplanes；fast可由后续专用codec先转成相同字节再调用。
inline void decode_vertical_canonical(const std::vector<uint8_t> &fast,
                                      const std::vector<uint8_t> &meta,
                                      sprint_storage::CoreWords& output) {
    require(fast.size()==2*CANONICAL_RECORDS && meta.size()==2*CANONICAL_RECORDS,"canonical plane size");
    output.assign(FULL_RECORDS,0);
    for (int source=0; source<CANONICAL_SOURCES; ++source)
        for (int target=0; target<TARGETS; ++target)
            for (int coordinate=0; coordinate<COORDINATES; ++coordinate)
                for (int remainder=0; remainder<REMAINDERS; ++remainder) {
                    size_t packed=(((size_t(source)*TARGETS+target)*COORDINATES+coordinate)*REMAINDERS+remainder);
                    size_t runtime=runtime_index(source,coordinate,remainder,target);
                    int value=int16_t(uint16_t(fast[packed])|(uint16_t(fast[CANONICAL_RECORDS+packed])<<8));
                    if (coordinate>=PERIOD) value+=int(output[runtime-size_t(PERIOD)*REMAINDERS*TARGETS]&4095);
                    require(value>=0 && value<4096 && meta[CANONICAL_RECORDS+packed]<6,"canonical field overflow");
                    output[runtime]=uint32_t(value)|(uint32_t(meta[CANONICAL_RECORDS+packed])<<12)|(uint32_t(meta[packed])<<16);
                }
}

// 对预测word应用schema1稀疏fast/Top255联合meta残差；遍历顺序对应磁盘target-first。
inline void apply_vertical_patch(int sign, const std::vector<uint8_t> &bytes,
                                  sprint_storage::CoreWords& output) {
    require(bytes.size()>=HEADER_BYTES && std::memcmp(bytes.data(),MAGIC,8)==0,"patch magic");
    const uint8_t *header=bytes.data();
    require(read32(header+8)==1 && read32(header+12)==1 && read32(header+16)==uint32_t(sign),"patch schema/family/sign");
    require(read32(header+20)==CANONICAL_SOURCES && read32(header+24)==TOTAL_SOURCES &&
            read32(header+28)==COORDINATES && read32(header+32)==REMAINDERS && read32(header+36)==1,"patch model shape");
    uint64_t count=read64(header+40), fast_count=read64(header+48), escape_count=read64(header+64);
    uint32_t dictionary_count=read32(header+56);
    require(count==DERIVED_RECORDS && fast_count<=count && escape_count<=count && dictionary_count>0 && dictionary_count<=255,"patch counts");
    require(read64(header+72)==2*CANONICAL_RECORDS && read64(header+80)==2*CANONICAL_RECORDS &&
            read64(header+88)==MASK_BYTES && read32(header+96)==HEADER_BYTES,"patch plane metadata");
    size_t expected=HEADER_BYTES+MASK_BYTES+2*fast_count+2*dictionary_count+count+2*escape_count;
    require(bytes.size()==expected && output.size()==FULL_RECORDS,"patch length/output");
    const uint8_t *mask=header+HEADER_BYTES, *fast=mask+MASK_BYTES;
    const uint8_t *dictionary=fast+2*fast_count, *rank=dictionary+2*dictionary_count, *escapes=rank+count;
    size_t patch_index=0, fast_index=0, escape_index=0;
    require(dictionary[0]==0 && dictionary[1]==0,"sparse patch requires a zero first token");
    for (int source=CANONICAL_SOURCES;source<TOTAL_SOURCES;++source) {
        constexpr size_t plane=REMAINDERS*COORDINATES,block=plane*TARGETS;
        static_assert(block % 32==0);
        for(size_t linear=0;linear<block;linear+=32) {
            const size_t start=(source-CANONICAL_SOURCES)*block+linear;
            uint32_t fastbits;
            std::memcpy(&fastbits,mask+start/8,4);
            const auto encoded=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(rank+start));
            unsigned active=~unsigned(_mm256_movemask_epi8(_mm256_cmpeq_epi8(encoded,_mm256_setzero_si256())))|fastbits;
            while(active) {
                unsigned lane=__builtin_ctz(active);active&=active-1;
                patch_index=start+lane;
                const auto off=linear+lane;
                const int target=int(off/plane),point=int(off%plane),coordinate=point/REMAINDERS,remainder=point%REMAINDERS;
                uint8_t code=rank[patch_index];
                    uint16_t token;
                    if (code==255) {
                        require(escape_index<escape_count,"meta escape cursor");
                        token=uint16_t(escapes[2*escape_index])|(uint16_t(escapes[2*escape_index+1])<<8);
                        ++escape_index;
                    } else {
                        require(code<dictionary_count,"meta dictionary rank");
                        token=uint16_t(dictionary[2*code])|(uint16_t(dictionary[2*code+1])<<8);
                    }
                    bool has_fast=mask[patch_index>>3]&(1u<<(patch_index&7));

                    size_t runtime=runtime_index(source,coordinate,remainder,target);
                    uint32_t word=output[runtime];
                    int fast_value=int(word&4095);
                    if (has_fast) {
                        require(fast_index<fast_count,"fast patch cursor");
                        fast_value+=int16_t(uint16_t(fast[2*fast_index])|(uint16_t(fast[2*fast_index+1])<<8));
                        ++fast_index;
                    }
                    uint8_t delta=uint8_t((word>>16)+uint8_t(token));
                    uint8_t category=uint8_t(((word>>12)&7)+uint8_t(token>>8));
                    require(fast_value>=0 && fast_value<4096 && category<6,"restored field overflow");
                    output[runtime]=uint32_t(fast_value)|(uint32_t(category)<<12)|(uint32_t(delta)<<16);
                
            }
        }
    }
    patch_index=DERIVED_RECORDS;
    require(patch_index==count && fast_index==fast_count && escape_index==escape_count,"patch terminal cursors");
}

// 完整运行边界：读取canonical160及严格补丁，输出与原V208 word逐字节相同。
inline void load_vertical(int sign, const std::string &directory, sprint_storage::CoreWords& output) {
    require(sign>=0 && sign<2,"vertical sign");
    std::string stem=directory+"/core69b_s"+std::to_string(sign);
    {
        auto fast=read_file(stem+"_s160_fast.pack",2*CANONICAL_RECORDS);
        auto meta=read_file(stem+"_s160_meta_q2.pack",2*CANONICAL_RECORDS);
        decode_vertical_canonical(fast,meta,output);
    }
    predict_logic_sources(sign,output);
    auto patch=read_file(stem+"_derived.sderive");
    apply_vertical_patch(sign,patch,output);
}
}
