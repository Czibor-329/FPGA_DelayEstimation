#include "../../../tables/sprint_core_words.hpp"
#pragma once
#include "../seed_reader/codec.hpp"
#include <fstream>
#include <string>
#include <vector>
namespace seed_meta_tile {
using seed_reader_nozero::SOURCES;
using seed_reader_nozero::POINTS;
using seed_reader_nozero::TARGETS;
using seed_reader_nozero::X_COUNT;
using seed_reader_nozero::PHASES;
using seed_reader_nozero::CANONICAL_RECORDS;
using Bytes=seed_reader_storage::Bytes;
inline Bytes read_meta(const std::string& path,size_t expected) {
    source_derived::require(expected==2*CANONICAL_RECORDS,"meta expected shape");
    std::ifstream stream(path,std::ios::binary|std::ios::ate);
    source_derived::require(bool(stream),"missing canonical meta");
    auto measured=stream.tellg();
    source_derived::require(measured>=0 && size_t(measured)==expected,"canonical meta exact length");
    Bytes bytes;bytes.resize(expected); // Live uint8_t objects, no initial payload write.
    stream.seekg(0);
    source_derived::require(bool(stream.read(reinterpret_cast<char*>(bytes.data()),std::streamsize(expected))),"short canonical meta");
    source_derived::require(stream.peek()==std::char_traits<char>::eof() && !stream.bad(),"canonical meta trailing bytes/read error");
    return bytes;
}
template<class Meta>
inline void merge(const Meta& meta,sprint_storage::CoreWords& output) {
    source_derived::require(meta.size()==2*CANONICAL_RECORDS && output.size()==source_derived::FULL_RECORDS,"seed merge meta shape");
#if defined(__AVX2__)
    // 8target×8point转置，将磁盘连续字节平面直接并入运行时连续目标word。
    for(int source=0;source<SOURCES;++source) {
        size_t point=0;
        for(;point+8<=POINTS;point+=8)for(int target=0;target<TARGETS;target+=8) {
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
        for(;point<POINTS;++point)for(int target=0;target<TARGETS;target+=8)for(int lane=0;lane<8;++lane) {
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
}
