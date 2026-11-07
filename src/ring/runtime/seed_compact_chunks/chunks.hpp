#pragma once
#include "../../../components/source-derived/decoder.hpp"
#include "../seed_reader/uninitialized_bytes.hpp"
#include <array>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace seed_compact_chunk_asset {
inline constexpr size_t SOURCES=160,CODES=3336,POINTS=1668,CHUNKS=27,ENTRIES=SOURCES*CODES;
inline constexpr size_t HEADER_BYTES=64,SUMMARY_BYTES=ENTRIES*4;
inline constexpr uint32_t VALID_BITS=(uint32_t(1)<<CHUNKS)-1;
inline constexpr uint32_t WORDS[2]={1294781,1335836};
inline constexpr uint8_t MAGIC[8]={'S','C','H','P','K','1',0,0};
static_assert(POINTS==26*64+4 && ENTRIES==533760,"frozen compact shape");
inline void check_sign(int sign) {source_derived::require(sign==0||sign==1,"compact chunk sign");}
inline size_t payload_bytes(int sign) {check_sign(sign);return SUMMARY_BYTES+size_t(WORDS[sign])*8;}
inline std::string filename(int sign) {check_sign(sign);return "seed-chunks-s"+std::to_string(sign)+".scp";}
inline void put32(uint8_t* to,uint32_t value) {for(unsigned b=0;b<4;++b)to[b]=uint8_t(value>>(8*b));}
inline void put64(uint8_t* to,uint64_t value) {for(unsigned b=0;b<8;++b)to[b]=uint8_t(value>>(8*b));}
inline std::array<uint8_t,HEADER_BYTES> header(int sign) {
    check_sign(sign);std::array<uint8_t,HEADER_BYTES> h{};std::memcpy(h.data(),MAGIC,8);
    put32(h.data()+8,1);put32(h.data()+12,unsigned(sign));put32(h.data()+16,SOURCES);
    put32(h.data()+20,CODES);put32(h.data()+24,POINTS);put32(h.data()+28,CHUNKS);
    put32(h.data()+32,64);put32(h.data()+36,32);put32(h.data()+40,HEADER_BYTES);
    put32(h.data()+44,VALID_BITS);put32(h.data()+48,ENTRIES);put32(h.data()+52,WORDS[sign]);
    put64(h.data()+56,payload_bytes(sign));return h;
}
struct Part {
    seed_reader_storage::Bytes payload;
    std::array<uint32_t,SOURCES+1> source_word_offsets{};
    const uint8_t* source_summary(size_t source) const {return payload.data()+source*CODES*4;}
    const uint8_t* source_words(size_t source) const {return payload.data()+SUMMARY_BYTES+size_t(source_word_offsets[source])*8;}
};
inline void validate(Part& part,int sign) {
    source_derived::require(part.payload.size()==payload_bytes(sign),"compact payload shape");
    const auto* summaries=part.payload.data();const auto* words=summaries+SUMMARY_BYTES;
    uint32_t offset=0;
    for(size_t source=0;source<SOURCES;++source) {
        part.source_word_offsets[source]=offset;
        for(size_t code=0;code<CODES;++code) {
            uint32_t mask=source_derived::read32(summaries+(source*CODES+code)*4);
            source_derived::require(!(mask&~VALID_BITS),"compact invalid summary high bit");
            unsigned count=unsigned(__builtin_popcount(mask));
            source_derived::require(offset<=WORDS[sign] && count<=WORDS[sign]-offset,"compact word count overflow");
            for(unsigned item=0;item<count;++item) {
                const uint64_t word=source_derived::read64(words+size_t(offset+item)*8);
                source_derived::require(word!=0,"compact represented zero word");
                if(item+1==count && (mask&(uint32_t(1)<<26)))
                    source_derived::require(!(word&~uint64_t(15)),"compact partial chunk high bit");
            }
            offset+=count;
        }
    }
    part.source_word_offsets[SOURCES]=offset;
    source_derived::require(offset==WORDS[sign],"compact trailing/unreferenced word");
}
inline Part load(const std::string& path,int sign) {
    check_sign(sign);
    std::ifstream stream(path,std::ios::binary|std::ios::ate);
    source_derived::require(bool(stream),"missing compact chunk asset");
    source_derived::require(stream.tellg()==std::streamoff(HEADER_BYTES+payload_bytes(sign)),"compact exact file length");
    stream.seekg(0);std::array<uint8_t,HEADER_BYTES> h{};
    source_derived::require(bool(stream.read(reinterpret_cast<char*>(h.data()),h.size())),"short compact header");
    source_derived::require(h==header(sign),"compact magic/schema/sign/shape/count/validbits");
    Part part;part.payload.resize(payload_bytes(sign)); // Live bytes, all overwritten by the following read.
    source_derived::require(bool(stream.read(reinterpret_cast<char*>(part.payload.data()),part.payload.size())),"short compact payload");
    source_derived::require(stream.peek()==std::char_traits<char>::eof() && !stream.bad(),"compact trailing bytes/read error");
    validate(part,sign);return part;
}
inline void save(const std::string& path,int sign,const std::vector<uint32_t>& summaries,const std::vector<uint64_t>& words) {
    check_sign(sign);
    source_derived::require(summaries.size()==ENTRIES && words.size()==WORDS[sign],"compact save shape/count");
    std::ifstream existing(path,std::ios::binary);source_derived::require(!existing,"refuse overwrite compact asset");
    std::ofstream stream(path,std::ios::binary);source_derived::require(bool(stream),"compact output open");
    const auto h=header(sign);stream.write(reinterpret_cast<const char*>(h.data()),h.size());
    // Explicit little-endian bytes keep the file contract independent of aliases/lifetimes.
    std::array<uint8_t,8192> buffer{};
    for(size_t at=0;at<summaries.size();) {
        const size_t count=std::min(size_t(2048),summaries.size()-at);
        for(size_t n=0;n<count;++n)put32(buffer.data()+4*n,summaries[at+n]);
        stream.write(reinterpret_cast<const char*>(buffer.data()),count*4);at+=count;
    }
    for(size_t at=0;at<words.size();) {
        const size_t count=std::min(size_t(1024),words.size()-at);
        for(size_t n=0;n<count;++n)put64(buffer.data()+8*n,words[at+n]);
        stream.write(reinterpret_cast<const char*>(buffer.data()),count*8);at+=count;
    }
    stream.close();source_derived::require(bool(stream),"compact output write");
}
}
