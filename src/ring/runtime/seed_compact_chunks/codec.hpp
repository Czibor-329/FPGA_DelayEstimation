#include "../../../tables/sprint_core_words.hpp"
#pragma once
// SBMAP1/schema1：由prefix/seed后缀、firstwinner集合位图、严格残差恢复Vfast。
// canonical160 fast直接写运行word，合并原meta后复用source-derived补齐logic48；
// 不生成旧fast byteplanes，不读标签，不改变冻结模型的任何整数值。
#include "../../../components/source-derived/decoder.hpp"
#include "../seed_reader/uninitialized_bytes.hpp"
#include "chunks.hpp"
#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#if defined(__AVX2__)
#include <immintrin.h>
#endif

namespace seed_compact_chunks {
inline constexpr int SOURCES=160,SEEDS=2,X_COUNT=139,PHASES=12,TARGETS=160,X_RADIUS=69;
inline constexpr size_t POINTS=size_t(X_COUNT)*PHASES,CODES=SEEDS*POINTS;
inline constexpr size_t CANONICAL_RECORDS=size_t(SOURCES)*POINTS*TARGETS;
inline constexpr size_t HEADER_BYTES=64,BITMAP_BYTES=size_t(SOURCES)*CODES*POINTS/8;
inline constexpr uint8_t MAGIC[8]={'S','B','M','A','P','1',0,0};

struct Part {seed_reader_storage::Bytes bytes;uint32_t flags=0;size_t payload_bytes=0;};
struct ReplayPrefix {int32_t offset;int16_t cost;uint8_t phase;uint8_t x;};

// 独立资产边界：拒绝未来schema、错角色/sign/模型维度或截断/追加内容。
inline Part read_part(const std::string& path,int sign,int role,size_t expected=0) {
    Part part;
    std::ifstream stream(path,std::ios::binary|std::ios::ate);
    source_derived::require(bool(stream),"missing seed asset");
    auto measured=stream.tellg();source_derived::require(measured>=0,"seed asset length");
    size_t length=size_t(measured);
    // 位图保留guard容量，后续resize不会复制111MB的原位图。
    part.bytes.resize(length+8);
    std::fill_n(part.bytes.data()+length,8,uint8_t(0));stream.seekg(0);
    source_derived::require(bool(stream.read(reinterpret_cast<char*>(part.bytes.data()),length)),"short seed asset");
    part.bytes.resize(length);
    const auto *header=part.bytes.data();
    source_derived::require(part.bytes.size()>=HEADER_BYTES && std::memcmp(header,MAGIC,8)==0,"seed bitmap magic");
    source_derived::require(source_derived::read32(header+8)==1 && source_derived::read32(header+12)==unsigned(role) &&
        source_derived::read32(header+16)==unsigned(sign) && source_derived::read32(header+20)==SOURCES &&
        source_derived::read32(header+24)==SEEDS && source_derived::read32(header+28)==X_COUNT &&
        source_derived::read32(header+32)==PHASES && source_derived::read32(header+36)==TARGETS &&
        source_derived::read32(header+40)==64,"seed bitmap schema/configuration");
    part.flags=source_derived::read32(header+44);part.payload_bytes=source_derived::read64(header+48);
    source_derived::require(part.bytes.size()==HEADER_BYTES+part.payload_bytes && (!expected || part.payload_bytes==expected),"seed bitmap payload size");
    return part;
}

// 原fast x10有符号差分byteplanes恢复到source/x/r/target连续uint16。
inline std::vector<uint16_t> decode_planes(const Part& part,int sources,int targets) {
    size_t count=size_t(sources)*POINTS*targets;
    source_derived::require(part.flags==1 && part.payload_bytes==2*count,"seed plane shape/codec");
    const uint8_t *bytes=part.bytes.data()+HEADER_BYTES;
    std::vector<uint16_t> values(count);
    for(int source=0;source<sources;++source)for(int target=0;target<targets;++target)
        for(int x=0;x<X_COUNT;++x)for(int r=0;r<PHASES;++r) {
            size_t disk=(((size_t(source)*targets+target)*X_COUNT+x)*PHASES+r);
            size_t runtime=(((size_t(source)*X_COUNT+x)*PHASES+r)*targets+target);
            int value=int16_t(uint16_t(bytes[disk])|(uint16_t(bytes[count+disk])<<8));
            if(x>=10)value+=values[runtime-size_t(10)*PHASES*targets];
            source_derived::require(value>=0 && value<4096,"seed decoded fast range");
            values[runtime]=uint16_t(value);
        }
    return values;
}

// 遍历一个source全部选中(prefixcode,point)，按64bit块跳过零位，不扫描890M逐bit。
template<class Visitor>
inline void selected_prefixes(const uint8_t* source_words,const uint8_t* source_summary,Visitor visit) {
    for(size_t code=0;code<CODES;++code) {
        uint32_t chunks=source_derived::read32(source_summary+code*4);
        while(chunks) {
            unsigned chunk=unsigned(__builtin_ctz(chunks));chunks&=chunks-1;
            const size_t point=size_t(chunk)*64;
            uint64_t word=source_derived::read64(source_words);source_words+=8;
            while(word) {
                unsigned selected=unsigned(__builtin_ctzll(word));word&=word-1;
                visit(unsigned(point+selected),uint16_t(code));
            }
        }
    }
}

// 仅重放位图选中的prefix集合；两遍按位枚举制作单source CSR，避免逐point扫3336码。
inline void replay_fast(int sign,const std::vector<uint16_t>& prefix,const std::vector<uint16_t>& suffix,
                         const seed_compact_chunk_asset::Part& compact,const Part& residual,sprint_storage::CoreWords& output) {
    source_derived::require(compact.payload.size()==seed_compact_chunk_asset::payload_bytes(sign),"compact replay shape");
    source_derived::require((residual.flags==1 && residual.payload_bytes==CANONICAL_RECORDS) ||
        (residual.flags==2 && residual.payload_bytes==2*CANONICAL_RECORDS) ||
        (residual.flags==3 && residual.payload_bytes>=4),"residual codec/shape");
    const uint8_t *errors=residual.bytes.data()+HEADER_BYTES;
    output.clear();output.resize(source_derived::FULL_RECORDS);
    const int cy=sign?125:127;
#if !defined(SEED_BITMAP_TWO_PASS)
    std::vector<uint16_t> choices(POINTS*TARGETS);
#endif
    for(int source=0;source<SOURCES;++source) {
        const uint8_t* source_words=compact.source_words(source);
        const uint8_t* source_summary=compact.source_summary(source);
        std::array<uint16_t,POINTS> counts{};
#if !defined(SEED_BITMAP_TWO_PASS)
        // 每point最多160个firstwinner，单次置位枚举直接写固定槽，避免第二遍位图扫描。
        selected_prefixes(source_words,source_summary,[&](unsigned point,uint16_t code){
            auto &count=counts[point];
            source_derived::require(count<TARGETS,"selected prefix count overflow");
            choices[size_t(point)*TARGETS+count++]=code;
        });
        for(auto count:counts)source_derived::require(count>0,"empty selected prefix set");
#else
        selected_prefixes(source_words,source_summary,[&](unsigned point,uint16_t){++counts[point];});
        std::array<uint32_t,POINTS+1> offsets{};
        for(size_t point=0;point<POINTS;++point) {
            source_derived::require(counts[point]>0 && counts[point]<=TARGETS,"selected prefix count");
            offsets[point+1]=offsets[point]+counts[point];
        }
        std::vector<uint16_t> choices(offsets[POINTS]);
        std::array<uint32_t,POINTS> cursor;
        std::copy_n(offsets.begin(),POINTS,cursor.begin());
        selected_prefixes(source_words,source_summary,[&](unsigned point,uint16_t code){choices[cursor[point]++]=code;});
#endif
        std::array<ReplayPrefix,CODES> replay_prefix;
        for(size_t code=0;code<CODES;++code) {
            int seed=int(code/POINTS),prefix_x=int(code/PHASES)%X_COUNT,phase=int(code%PHASES);
            size_t point=code%POINTS;
            replay_prefix[code]={((seed*X_COUNT-prefix_x+X_RADIUS)*PHASES-phase)*TARGETS,
                int16_t(int(prefix[(size_t(source)*POINTS+point)*SEEDS+seed])-64),uint8_t(phase),uint8_t(prefix_x)};
        }
        for(size_t point=0;point<POINTS;++point) {
            int x=int(point/PHASES),r=int(point%PHASES);
#if defined(__AVX2__)
            auto b0=_mm256_set1_epi16(16000),b1=b0,b2=b0,b3=b0,b4=b0,b5=b0,b6=b0,b7=b0,b8=b0,b9=b0;
#else
            alignas(32) int16_t best[TARGETS];std::fill(std::begin(best),std::end(best),int16_t(16000));
#endif
#if !defined(SEED_BITMAP_TWO_PASS)
            size_t begin=point*TARGETS,end=begin+counts[point];
#else
            size_t begin=offsets[point],end=offsets[point+1];
#endif
            for(size_t choice=begin;choice<end;++choice) {
                const auto info=replay_prefix[choices[choice]];
                int suffix_x=x-int(info.x)+X_RADIUS;
                source_derived::require(suffix_x>=0 && suffix_x<X_COUNT,"selected prefix suffix bound");
                bool carry=r<info.phase;
                int extra=int(info.cost)-(carry?cy:0);
                const uint16_t *from=suffix.data()+int(point*TARGETS)+info.offset+(carry?PHASES*TARGETS:0);
#if defined(__AVX2__)
                auto addition=_mm256_set1_epi16(int16_t(extra));
                // 十组目标的min跨全部choice常驻YMM寄存器，避免每条prefix往返stack。
                b0=_mm256_min_epi16(b0,_mm256_add_epi16(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(from+0)),addition));
                b1=_mm256_min_epi16(b1,_mm256_add_epi16(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(from+16)),addition));
                b2=_mm256_min_epi16(b2,_mm256_add_epi16(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(from+32)),addition));
                b3=_mm256_min_epi16(b3,_mm256_add_epi16(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(from+48)),addition));
                b4=_mm256_min_epi16(b4,_mm256_add_epi16(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(from+64)),addition));
                b5=_mm256_min_epi16(b5,_mm256_add_epi16(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(from+80)),addition));
                b6=_mm256_min_epi16(b6,_mm256_add_epi16(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(from+96)),addition));
                b7=_mm256_min_epi16(b7,_mm256_add_epi16(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(from+112)),addition));
                b8=_mm256_min_epi16(b8,_mm256_add_epi16(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(from+128)),addition));
                b9=_mm256_min_epi16(b9,_mm256_add_epi16(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(from+144)),addition));
#else
                for(int target=0;target<TARGETS;++target)best[target]=int16_t(std::min(int(best[target]),int(from[target])+extra));
#endif
            }
            size_t at=(size_t(source)*POINTS+point)*TARGETS;
#if defined(__AVX2__)
            // 合并16个u8残差，再一次性扩成两组uint32；不逐record扫描和存储。
            auto store=[&](__m256i value,int target) {
                size_t record=at+target;
                if(residual.flags==1) {
                    auto magnitude=_mm256_cvtepu8_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(errors+record)));
                    value=_mm256_sub_epi16(value,magnitude);
                } else if(residual.flags==2) {
                    auto low=_mm256_cvtepu8_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(errors+record)));
                    auto high=_mm256_cvtepu8_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(errors+CANONICAL_RECORDS+record)));
                    value=_mm256_add_epi16(value,_mm256_or_si256(low,_mm256_slli_epi16(high,8)));
                }
                auto bad=_mm256_or_si256(_mm256_cmpgt_epi16(_mm256_setzero_si256(),value),_mm256_cmpgt_epi16(value,_mm256_set1_epi16(residual.flags==3?4350:4095)));
                source_derived::require(!_mm256_movemask_epi8(bad),"restored SIMD fast range");
                _mm256_storeu_si256(reinterpret_cast<__m256i *>(output.data()+record),_mm256_cvtepu16_epi32(_mm256_castsi256_si128(value)));
                _mm256_storeu_si256(reinterpret_cast<__m256i *>(output.data()+record+8),_mm256_cvtepu16_epi32(_mm256_extracti128_si256(value,1)));
            };
            store(b0,0);store(b1,16);store(b2,32);store(b3,48);store(b4,64);
            store(b5,80);store(b6,96);store(b7,112);store(b8,128);store(b9,144);
#else
            for(int target=0;target<TARGETS;++target) {
                size_t record=at+target;
                int error=residual.flags==1?-int(errors[record]):residual.flags==2?int16_t(uint16_t(errors[record])|(uint16_t(errors[CANONICAL_RECORDS+record])<<8)):0;
                int value=int(best[target])+error;
                source_derived::require(value>=0 && value<(residual.flags==3?4351:4096),"restored canonical fast range");
                output[record]=uint32_t(value);
            }
#endif
        }
    }
    if(residual.flags==3) {
        // 稀疏残差按递增索引gap-varint和u8幅度保存，只访问确实变化的位置。
        const uint8_t *cursor=errors+4,*limit=errors+residual.payload_bytes;
        uint32_t count=source_derived::read32(errors),index=0;
        for(uint32_t item=0;item<count;++item) {
            uint32_t gap=0;unsigned shift=0;
            for(;;) {
                source_derived::require(cursor<limit && shift<=28,"sparse residual gap");
                uint8_t byte=*cursor++;gap|=uint32_t(byte&127)<<shift;
                if(!(byte&128))break;shift+=7;
            }
            source_derived::require(gap>0 && gap<=CANONICAL_RECORDS-index && cursor<limit,"sparse residual index");
            index+=gap;uint8_t magnitude=*cursor++;
            source_derived::require(magnitude>0 && output[index-1]>=magnitude,"sparse residual magnitude");
            output[index-1]-=magnitude;
            source_derived::require(output[index-1]<4096,"sparse residual restored range");
        }
        source_derived::require(cursor==limit,"sparse residual trailing bytes");
    }
}

// 读取四项seed资产，仅恢复canonical160低12位fast，不制造旧packed中间文件。
inline void decode_canonical_fast(int sign,const std::string& directory,sprint_storage::CoreWords& output,
                                  const std::string& compact_directory="") {
    source_derived::require(sign>=0 && sign<2,"seed sign");
    std::string stem=directory+"/core69b_s"+std::to_string(sign)+"_seed-";
    auto prefix_part=read_part(stem+"prefix.sbm",sign,1,size_t(SOURCES)*POINTS*SEEDS*2);
    auto suffix_part=read_part(stem+"suffix.sbm",sign,2,size_t(SEEDS)*POINTS*TARGETS*2);
    auto prefix=decode_planes(prefix_part,SOURCES,SEEDS),suffix=decode_planes(suffix_part,SEEDS,TARGETS);
    auto compact=seed_compact_chunk_asset::load((compact_directory.empty()?directory:compact_directory)+"/"+seed_compact_chunk_asset::filename(sign),sign);
    auto residual=read_part(stem+"residual.sbm",sign,4);
    replay_fast(sign,prefix,suffix,compact,residual,output);
}

// 合并现有canonical160原meta；磁盘结构和所有d/c字节保持原source-derived契约。
inline void merge_canonical_meta(const std::vector<uint8_t>& meta,sprint_storage::CoreWords& output) {
    source_derived::require(meta.size()==2*CANONICAL_RECORDS && output.size()==source_derived::FULL_RECORDS,"seed merge meta shape");
#if defined(__AVX2__)
    // 8target×8point转置，将磁盘连续字节平面直接并入运行时连续目标word。
    for(int source=0;source<SOURCES;++source)for(int target=0;target<TARGETS;target+=8) {
        size_t point=0;
        for(;point+8<=POINTS;point+=8) {
            __m128i row[8],a[8],b[8],column[8];
            for(int lane=0;lane<8;++lane) {
                size_t disk=(size_t(source)*TARGETS+target+lane)*POINTS+point;
                auto delta=_mm_loadl_epi64(reinterpret_cast<const __m128i*>(meta.data()+disk));
                auto category=_mm_loadl_epi64(reinterpret_cast<const __m128i*>(meta.data()+CANONICAL_RECORDS+disk));
                source_derived::require(!_mm_movemask_epi8(_mm_cmpgt_epi8(_mm_min_epu8(category,_mm_set1_epi8(127)),_mm_set1_epi8(5))),"seed merge SIMD category");
                row[lane]=_mm_unpacklo_epi8(delta,category);
            }
            for(int lane=0;lane<4;++lane) {
                a[2*lane]=_mm_unpacklo_epi16(row[2*lane],row[2*lane+1]);
                a[2*lane+1]=_mm_unpackhi_epi16(row[2*lane],row[2*lane+1]);
            }
            for(int half=0;half<2;++half) {
                int at=half*4;
                b[at]=_mm_unpacklo_epi32(a[at],a[at+2]);b[at+1]=_mm_unpackhi_epi32(a[at],a[at+2]);
                b[at+2]=_mm_unpacklo_epi32(a[at+1],a[at+3]);b[at+3]=_mm_unpackhi_epi32(a[at+1],a[at+3]);
            }
            for(int lane=0;lane<4;++lane) {
                column[2*lane]=_mm_unpacklo_epi64(b[lane],b[lane+4]);
                column[2*lane+1]=_mm_unpackhi_epi64(b[lane],b[lane+4]);
            }
            for(int lane=0;lane<8;++lane) {
                auto token=_mm256_cvtepu16_epi32(column[lane]);
                auto fields=_mm256_or_si256(_mm256_slli_epi32(_mm256_and_si256(token,_mm256_set1_epi32(255)),16),
                    _mm256_slli_epi32(_mm256_srli_epi32(token,8),12));
                auto *to=reinterpret_cast<__m256i*>(output.data()+(size_t(source)*POINTS+point+lane)*TARGETS+target);
                _mm256_storeu_si256(to,_mm256_or_si256(_mm256_loadu_si256(to),fields));
            }
        }
        for(;point<POINTS;++point)for(int lane=0;lane<8;++lane) {
            size_t disk=(size_t(source)*TARGETS+target+lane)*POINTS+point;
            uint8_t category=meta[CANONICAL_RECORDS+disk];source_derived::require(category<6,"seed merge tail category");
            output[(size_t(source)*POINTS+point)*TARGETS+target+lane]|=(uint32_t(category)<<12)|(uint32_t(meta[disk])<<16);
        }
    }
#else
    size_t packed=0;
    for(int source=0;source<SOURCES;++source)for(int target=0;target<TARGETS;++target)
        for(int x=0;x<X_COUNT;++x)for(int r=0;r<PHASES;++r,++packed) {
            uint8_t category=meta[CANONICAL_RECORDS+packed],delta=meta[packed];
            source_derived::require(category<6,"seed merge category");
            size_t at=source_derived::runtime_index(source,x,r,target);
            output[at]|=(uint32_t(category)<<12)|(uint32_t(delta)<<16);
        }
#endif
}

// 完整运行边界：seed恢复canonicalfast，合并原meta，再严格补齐48logic源。
inline void load_vertical(int sign,const std::string& directory,sprint_storage::CoreWords& output) {
    decode_canonical_fast(sign,directory,output);
    std::string stem=directory+"/core69b_s"+std::to_string(sign);
    auto meta=source_derived::read_file(stem+"_s160_meta_q2.pack",2*CANONICAL_RECORDS);
    merge_canonical_meta(meta,output);std::vector<uint8_t>().swap(meta);
    source_derived::predict_logic_sources(sign,output);
    auto patch=source_derived::read_file(stem+"_derived.sderive");
    source_derived::apply_vertical_patch(sign,patch,output);
}
}
