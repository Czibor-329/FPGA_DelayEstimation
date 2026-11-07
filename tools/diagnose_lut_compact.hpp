#pragma once
// Offline-only substitute for tools/diagnose_accuracy.hpp in a frozen source
// snapshot. It writes no labels and is never included by a shipping build.
#include <array>
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <string>

namespace accuracy_diagnostics {
class Writer {
    FILE* file_ = nullptr;
    struct Record {
        uint32_t key; int32_t plus_median, prediction; uint32_t flags;
        uint16_t x1,y1,portid1,x2,y2,portid2;
    };
    static_assert(sizeof(Record) == 28, "Compact record layout changed");
    static uint32_t key(const float* r) {
        const int dx=int(r[10]), ax=int(r[12]), ay=int(r[13]);
        const int minimum=int(r[33]), maximum=int(r[34]), slope=int(r[60]);
        int k=(ax>37)+(ax>=50)+(ax>=70)+2*(ax>=80)+(dx<=-70);
        k=k*6+(ay>47)+(ay>81)+(ay>83)+(ay>85)+(ay>107);
        k=k*6+(maximum>75)+(maximum>84)+2*(minimum>82)+(minimum>88);
        k=k*6+(slope>127)+(slope>128)+(slope>132)+(slope>133)+(slope>134);
        k=k*2+(r[1]>0); k=k*2+(r[59]>0); k=k*2+(r[0]>2141);
        k=k*2+(r[62]>0); k=k*3+(r[61]>22)+(r[61]>42);
        if (k<0 || k>=72576) throw std::runtime_error("Compact LUT key out of range");
        return uint32_t(k);
    }
    static bool train_pair(const float* r) {
        const uint64_t source=uint64_t(int64_t(r[24]))*120+uint64_t(int64_t(r[23]));
        const uint64_t target=uint64_t(int64_t(r[26]))*120+uint64_t(int64_t(r[25]));
        uint64_t h=(source*66000+target)^UINT64_C(0x202611040001);
        h=(h^(h>>30))*UINT64_C(0xbf58476d1ce4e5b9);
        h=(h^(h>>27))*UINT64_C(0x94d049bb133111eb);
        h^=h>>31;
        return h%10<7;
    }
public:
    explicit Writer(const std::string& path) {
        if (path.empty()) return;
        file_=std::fopen(path.c_str(), "wbx");
        if (!file_) throw std::runtime_error("Cannot create compact diagnostics: "+path);
        const char magic[8]={'R','D','L','U','T','C','0','2'};
        const uint32_t layout[2]={7,4};
        if (std::fwrite(magic,1,8,file_)!=8 || std::fwrite(layout,4,2,file_)!=2)
            throw std::runtime_error("Compact diagnostics header write failed");
    }
    Writer(const Writer&)=delete;
    ~Writer() { if(file_) std::fclose(file_); }
    explicit operator bool() const { return file_!=nullptr; }
    template<class Normalized,class Offsets,class Row>
    void append(const dual150::Context& ctx,const Normalized& n,
                const Offsets& offsets,size_t count,const char* arena,
                const int* direct,const int* any,const uint32_t* source,
                const uint32_t* target,const uint8_t* corrections,
                const int* values,const Row* rows) {
        static_assert(dual150::NF==64,"Feature contract changed");
        if(count>256) throw std::runtime_error("Compact diagnostics batch overflow");
        std::array<Record,256> records{};
        for(size_t i=0;i<count;++i) {
            float r[64];
            const auto d=ring12_details::core_details(offsets,i,arena,direct);
            const int sm=any[i]?int(corrections[source[i]]):0;
            const int tm=any[i]?int(corrections[target[i]]):0;
            const int median=sm>tm?sm:tm;
            ctx.extract(r,n,i,d.core_plus_geo+median,median,d);
            const uint32_t flags=(n.valid[i]!=0) | ((n.zero[i]!=0)<<1) | (train_pair(r)<<2);
            const auto& q=rows[i].query;
            records[i]={key(r),int32_t(r[0]),int32_t(values[i]),flags,
                        q.x1,q.y1,q.portid1,q.x2,q.y2,q.portid2};
        }
        if(std::fwrite(records.data(),sizeof(Record),count,file_)!=count)
            throw std::runtime_error("Compact diagnostics data write failed");
    }
    void flush() {
        if(file_ && std::fflush(file_)) throw std::runtime_error("Compact diagnostics flush failed");
    }
};
}
