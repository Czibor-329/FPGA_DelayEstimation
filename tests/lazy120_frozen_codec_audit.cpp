// Independent byte/negative-test audit. No C construction or model inference.
#include "../src/components/endpoint/lazy120_frozen_winners.hpp"
#include <algorithm>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace frozen = endpoint_lazy120_frozen;
static constexpr size_t EXPECTED = size_t(120)*208*288, GUARD = 32;
static constexpr uint8_t POISON = 0xa5;

static void require(bool ok, const char* message) {
    if(!ok) throw std::runtime_error(message);
}
static std::vector<uint8_t> read_file(const char* path) {
    std::ifstream in(path,std::ios::binary|std::ios::ate);
    require(bool(in),"audit input open failed");
    auto n=in.tellg();require(n>=0,"audit input size failed");
    std::vector<uint8_t> data(size_t(n),uint8_t(0));in.seekg(0);
    require(bool(in.read(reinterpret_cast<char*>(data.data()),data.size())),"audit short input");
    return data;
}
static void guards(const std::vector<uint8_t>& output) {
    require(std::all_of(output.begin(),output.begin()+GUARD,[](uint8_t x){return x==POISON;}),"prefix guard changed");
    require(std::all_of(output.end()-GUARD,output.end(),[](uint8_t x){return x==POISON;}),"suffix guard changed");
}

int main(int argc,char** argv) {
    try {
        require(argc==4 && std::string(argv[1])=="-in","usage: audit -in original-winner.u8 shape-last.xz");
        const auto expected=read_file(argv[2]), encoded=read_file(argv[3]);
        require(expected.size()==EXPECTED && frozen::DECODED_BYTES==EXPECTED,"oracle shape mismatch");
        require(encoded.size()==frozen::ENCODED_BYTES,"encoded oracle size mismatch");
        require(std::string(frozen::RAW_SHA256)=="d6b6da776ea8ee3f19f3e507df3a1af1ccc5fc4fbdc19fdb22cea9868e0647d6","wrong raw identity contract");
        require(std::string(frozen::ENCODED_SHA256)=="c5ee8aa1766f5d5324fcef8c3a0d2762ee9e8a25d7b481cccce3e263df97f159","wrong encoded identity contract");
        std::vector<uint8_t> output(EXPECTED+2*GUARD,POISON);
        frozen::decode(output.data()+GUARD,EXPECTED);
        guards(output);
        require(std::equal(expected.begin(),expected.end(),output.begin()+GUARD),"embedded decode differs from full oracle");
        std::fill(output.begin(),output.end(),POISON);
        frozen::decode_bytes(encoded.data(),encoded.size(),output.data()+GUARD,EXPECTED);
        guards(output);
        require(std::equal(expected.begin(),expected.end(),output.begin()+GUARD),"external decode differs from full oracle");
        size_t rejected=0;
        auto reject=[&](const std::vector<uint8_t>& input,size_t output_size) {
            std::fill(output.begin(),output.end(),POISON);
            bool failed=false;
            try {frozen::decode_bytes(input.data(),input.size(),output.data()+GUARD,output_size);}
            catch(const std::exception&) {failed=true;}
            require(failed,"corruption accepted");
            require(std::all_of(output.begin(),output.end(),[](uint8_t x){return x==POISON;}),"rejected decode wrote output");
            ++rejected;
        };
        for(size_t n: {size_t(0),size_t(1),size_t(7),size_t(12),size_t(32),encoded.size()/2,encoded.size()-1})
            reject(std::vector<uint8_t>(encoded.begin(),encoded.begin()+n),EXPECTED);
        for(size_t p: {size_t(0),size_t(6),size_t(12),size_t(32),size_t(64),encoded.size()/2,encoded.size()-13,encoded.size()-1}) {
            auto changed=encoded;changed[p]^=1;reject(changed,EXPECTED);
        }
        for(uint8_t extra: {uint8_t(0),uint8_t(0xa5)}) {
            auto appended=encoded;appended.push_back(extra);reject(appended,EXPECTED);
        }
        auto concatenated=encoded;concatenated.insert(concatenated.end(),encoded.begin(),encoded.end());
        reject(concatenated,EXPECTED);
        for(size_t n: {size_t(0),size_t(1),EXPECTED-1,EXPECTED+1})reject(encoded,n);
        // A valid XZ stream with the correct uncompressed length, but a
        // different winner. Container CRC alone must not authorize this model.
        std::vector<uint8_t> different(EXPECTED);
        for(size_t h=0;h<120;++h)for(size_t pair=0;pair<208*288;++pair)
            different[pair*120+h]=expected[h*(208*288)+pair];
        different[0]^=1;
        std::vector<uint8_t> valid_wrong(lzma_stream_buffer_bound(different.size()));
        size_t encoded_length=0;
        require(lzma_easy_buffer_encode(0,LZMA_CHECK_CRC64,nullptr,different.data(),different.size(),
                                       valid_wrong.data(),&encoded_length,valid_wrong.size())==LZMA_OK,
                "negative fixture encoding failed");
        valid_wrong.resize(encoded_length);
        std::vector<uint8_t> check(EXPECTED);size_t ip=0,op=0;uint64_t limit=32ULL*1024*1024;
        require(lzma_stream_buffer_decode(&limit,0,nullptr,valid_wrong.data(),&ip,valid_wrong.size(),
                                         check.data(),&op,check.size())==LZMA_OK &&
                ip==valid_wrong.size()&&op==EXPECTED&&check==different,
                "negative fixture is not a valid same-output-length XZ stream");
        reject(valid_wrong,EXPECTED);
        std::cout<<"{\"status\":\"passed\",\"decoded_bytes_checked_per_path\":"<<EXPECTED
                 <<",\"valid_decode_paths\":2,\"negative_cases\":"<<rejected
                 <<",\"negative_output_unchanged\":true,\"scope\":\"codec only, no model inference\"}\n";
        return 0;
    } catch(const std::exception& e) {
        std::cerr<<"codec audit failed: "<<e.what()<<'\n';return 1;
    }
}
