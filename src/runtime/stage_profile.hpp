#pragma once
// Diagnostic-only. Include and use only with RING_STAGE_PROFILE defined.
// Sampled CPU intervals include their clock overhead; they are not rankings.
#ifdef RING_STAGE_PROFILE
#include <array>
#include <cstdint>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <ostream>
#include <sstream>
#include <string>
#include <algorithm>

namespace ring_stage_profile {
enum Stage { Read,Normalize,Derive,CorrectionAddresses,Prefetch,Evaluate,Endpoint,Write,
             VDecode,VPropagate,VSelect,VStore,HDecode,HPropagate,HSelect,HStore,VResize,HResize,Count };
inline constexpr const char* names[Count]={"read_parse","normalize","derive","correction_addresses",
    "prefetch","fused_evaluate_and_tail","endpoint","write_copy_format",
    "v_decode","v_propagate","v_select","v_store","h_decode","h_propagate","h_select","h_store",
    "v_resize_zero_fill","h_resize_zero_fill"};
struct Record {uint64_t calls=0,units=0,sampled_calls=0,sampled_units=0,cpu_ns=0,io_cpu_ns=0;};
struct IORecord {uint64_t calls=0,bytes=0,cpu_ns=0;};
inline std::array<Record,Count> records{};
inline IORecord reads{},writes{};
inline uint64_t now() {
    timespec t{};clock_gettime(CLOCK_PROCESS_CPUTIME_ID,&t);
    return uint64_t(t.tv_sec)*1000000000ULL+uint64_t(t.tv_nsec);
}
inline uint64_t mix(uint64_t x) {
    x+=0x9e3779b97f4a7c15ULL;x=(x^(x>>30))*0xbf58476d1ce4e5b9ULL;
    x=(x^(x>>27))*0x94d049bb133111ebULL;return x^(x>>31);
}
class Probe {
    bool sampled_;uint64_t previous_=0,previous_io_=0;
  public:
    Probe(uint64_t key,uint64_t mask):sampled_((mix(key)&mask)==0) {
        if(sampled_){previous_io_=reads.cpu_ns+writes.cpu_ns;previous_=now();}
    }
    void mark(Stage stage,uint64_t units) {
        auto& r=records[stage];++r.calls;r.units+=units;
        if(sampled_){const auto tick=now(),io=reads.cpu_ns+writes.cpu_ns;
            ++r.sampled_calls;r.sampled_units+=units;r.cpu_ns+=tick-previous_;r.io_cpu_ns+=io-previous_io_;
            previous_=tick;previous_io_=io;
        }
    }
};
class IOProbe {
    IORecord& record_;uint64_t start_;
  public:
    explicit IOProbe(IORecord& record):record_(record),start_(now()){}
    void finish(uint64_t bytes){const auto stop=now();++record_.calls;record_.bytes+=bytes;record_.cpu_ns+=stop-start_;}
};
struct Memory {bool readable=false;uint64_t rss_kb=0,anonymous_kb=0,anon_huge_kb=0;};
inline Memory memory_start{},memory_end{};
inline std::string thp_enabled,thp_defrag;
inline Memory read_memory() {
    Memory result;std::ifstream f("/proc/self/smaps_rollup");std::string line;
    if(!f)return result;result.readable=true;
    while(std::getline(f,line)){std::istringstream fields(line);std::string key;uint64_t value;
        if(!(fields>>key>>value))continue;
        if(key=="Rss:")result.rss_kb=value;
        else if(key=="Anonymous:")result.anonymous_kb=value;
        else if(key=="AnonHugePages:")result.anon_huge_kb=value;
    }
    return result;
}
inline void capture_start() {
    memory_start=read_memory();
    std::ifstream e("/sys/kernel/mm/transparent_hugepage/enabled");std::getline(e,thp_enabled);
    std::ifstream d("/sys/kernel/mm/transparent_hugepage/defrag");std::getline(d,thp_defrag);
}
inline void report(std::ostream& out) {
    memory_end=read_memory();
    std::array<uint64_t,1024> overhead{};
    for(auto& n:overhead){auto a=now();auto b=now();n=b-a;}
    std::sort(overhead.begin(),overhead.end());
    out<<"RING_STAGE_PROFILE {\"schema\":1,\"scope\":\"sampled diagnostic only; not performance ranking\","
       <<"\"query_sample_hash_mask\":31,\"startup_tile_sample_hash_mask\":63,"
       <<"\"units\":\"query stages=rows; startup tile stages=output entries; resize and IO=bytes\","
       <<"\"clock_pair_min_ns\":"<<overhead.front()<<",\"clock_pair_median_ns\":"<<overhead[512]
       <<",\"clock_pair_max_ns\":"<<overhead.back()<<",\"stages\":{";
    for(int s=0;s<Count;++s){if(s)out<<',';const auto& r=records[s];
        out<<std::quoted(names[s])<<":{\"calls\":"<<r.calls<<",\"units\":"<<r.units
           <<",\"sampled_calls\":"<<r.sampled_calls<<",\"sampled_units\":"<<r.sampled_units
           <<",\"sampled_cpu_ns\":"<<r.cpu_ns<<",\"sampled_nested_io_cpu_ns\":"<<r.io_cpu_ns<<'}';
    }
    auto io=[&](const char* name,const IORecord& r){out<<','<<std::quoted(name)<<":{\"calls\":"<<r.calls<<",\"bytes\":"<<r.bytes<<",\"cpu_ns\":"<<r.cpu_ns<<'}';};
    out<<'}';io("read_io",reads);io("write_io",writes);
    auto memory=[&](const char* name,const Memory& m){out<<','<<std::quoted(name)<<":{\"readable\":"<<(m.readable?"true":"false")<<",\"rss_kb\":"<<m.rss_kb<<",\"anonymous_kb\":"<<m.anonymous_kb<<",\"anon_huge_kb\":"<<m.anon_huge_kb<<'}';};
    memory("memory_after_init",memory_start);memory("memory_after_query",memory_end);
    out<<",\"thp_enabled\":"<<std::quoted(thp_enabled)<<",\"thp_defrag\":"<<std::quoted(thp_defrag)<<"}\n";
}
}
#endif
