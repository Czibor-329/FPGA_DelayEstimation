#pragma once
#include "runtime/ring12.hpp"
#include "sprint_u12.hpp"
#include "runtime/hcore_load_fast/hdecoder.hpp"

namespace ring12_packed_c {
// Exact original phase12 loader; only the predictor C access changes format.
inline void load(const std::string& path,const uint8_t* core12,uint8_t* packed){
    using namespace ring_codec_separate;
    std::unique_ptr<FILE,decltype(&fclose)> f(fopen(path.c_str(),"rb"),&fclose);
    require(bool(f),"missing ring edge codec");
    char magic[8];read(f.get(),magic,8);require(!memcmp(magic,"RPHAv1\0\0",8),"bad ring phase magic");
    require(u32(f.get())==208&&u32(f.get())==73&&u32(f.get())==24&&u32(f.get())==288&&u32(f.get())==2,"ring phase dimensions/predictor mismatch");
    std::vector<int8_t> codes(ring_codec_separate::VALUES);
    std::vector<int16_t> escapes, wide(VALUES);
    for(size_t source=0;source<ring_codec_separate::SOURCES;++source){
        require(u32(f.get())==source,"ring source order mismatch");
        uint32_t count=u32(f.get());require(count<=ring_codec_separate::VALUES,"ring escape count overflow");
        read(f.get(),codes.data(),codes.size());escapes.resize(count);read(f.get(),escapes.data(),count*2);
        size_t escape=0;
        for(size_t j=0;j<VALUES;j+=16){
            const auto raw=_mm_loadu_si128(reinterpret_cast<const __m128i*>(codes.data()+j));
            _mm256_storeu_si256(reinterpret_cast<__m256i*>(wide.data()+j),_mm256_cvtepi8_epi16(raw));
            unsigned mask=unsigned(_mm_movemask_epi8(_mm_cmpeq_epi8(raw,_mm_set1_epi8(-128))));
            while(mask){const unsigned k=__builtin_ctz(mask);mask&=mask-1;
                require(escape<escapes.size(),"missing ring escape");
                const int16_t value=escapes[escape++];require(value<-127||value>127,"noncanonical ring escape");
                wide[j+k]=value;
            }
        }
        require(escape==escapes.size(),"unused ring escapes");
        constexpr size_t points=X*Y;
        static_assert(points%8==0 && T%16==0);
        for(size_t xy=0;xy<points;xy+=8) for(size_t t=0;t<T;t+=16){
            __m128i first[8],last[8],left[8],right[8];
            for(unsigned j=0;j<8;++j){
                first[j]=_mm_loadu_si128(reinterpret_cast<const __m128i*>(wide.data()+(t+j)*points+xy));
                last[j]=_mm_loadu_si128(reinterpret_cast<const __m128i*>(wide.data()+(t+j+8)*points+xy));
            }
            hcore_load_kernel::transpose16(first,left);hcore_load_kernel::transpose16(last,right);
            for(unsigned j=0;j<8;++j){
                const size_t x=(xy+j)/Y, yi=(xy+j)%Y;
                const size_t ci=(((source*X+x)*73+size_t(reference_dy(yi)+36))*T+t)/2*3;
                const auto baseline=sprint_u12::get(core12+ci);
                const auto residual=_mm256_inserti128_si256(_mm256_castsi128_si256(left[j]),right[j],1);
                const auto result=_mm256_add_epi16(_mm256_add_epi16(baseline,_mm256_set1_epi16(yi<12?125:127)),residual);
                sprint_u12::put(packed+((source*points+xy+j)*T+t)/2*3,result);
            }
        }
    }
    require(fgetc(f.get())==EOF&&!ferror(f.get()),"trailing ring edge data");
    std::memset(packed+ring12::PACKED_BYTES,0,ring12::PADDING_BYTES);
}
}
