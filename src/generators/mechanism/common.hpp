#pragma once
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#include <psapi.h>
#include <io.h>
#include "../shared/sampling.hpp"
#include "../shared/fast_search.hpp"
#include <filesystem>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <iomanip>
#include <unordered_map>
#include <unordered_set>
#include <cmath>
#include <thread>
#include <atomic>
#include <mutex>
#include <exception>
#include <string_view>
#include <limits>

// Internal build source. The distributable contains no source or build tools.
namespace fs = std::filesystem;
using data_sampling::Pair;
using Clock = std::chrono::steady_clock;
static constexpr char VERSION[] = "rd_eda_exact_win64_mechanism_100m_v6";
static constexpr char ARCH_SHA256[] = "65c8be05169d2270317293d60c7da4f556b4e63bf803ef56237363f4559abd58";
static uint64_t RAM_LIMIT = 20000000000ULL;
static double seconds(Clock::time_point t) { return std::chrono::duration<double>(Clock::now()-t).count(); }
static double cpu() {
    FILETIME a,b,k,u;
    if (!GetProcessTimes(GetCurrentProcess(),&a,&b,&k,&u)) throw std::runtime_error("GetProcessTimes failed");
    ULARGE_INTEGER x{},y{}; x.LowPart=k.dwLowDateTime; x.HighPart=k.dwHighDateTime;
    y.LowPart=u.dwLowDateTime; y.HighPart=u.dwHighDateTime; return (x.QuadPart+y.QuadPart)*1e-7;
}
static uint64_t peak_rss() {
    PROCESS_MEMORY_COUNTERS p{}; p.cb=sizeof(p);
    if (!GetProcessMemoryInfo(GetCurrentProcess(),&p,sizeof(p))) throw std::runtime_error("GetProcessMemoryInfo failed");
    return uint64_t(p.PeakWorkingSetSize);
}
static void memory_guard() { if (peak_rss()>RAM_LIMIT) throw std::runtime_error("configured process memory limit exceeded"); }
struct MemoryJob {
    HANDLE handle=nullptr;
    MemoryJob() {
        handle=CreateJobObjectW(nullptr,nullptr);
        if (!handle) throw std::runtime_error("cannot create the memory-limit job");
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit{};
        limit.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_PROCESS_MEMORY;
        limit.ProcessMemoryLimit=SIZE_T(RAM_LIMIT);
        if (!SetInformationJobObject(handle,JobObjectExtendedLimitInformation,&limit,sizeof(limit)) ||
            !AssignProcessToJobObject(handle,GetCurrentProcess())) {
            DWORD code=GetLastError(); CloseHandle(handle); handle=nullptr;
            throw std::runtime_error("cannot enforce the configured process-allocation cap, Windows error "+std::to_string(code));
        }
    }
    ~MemoryJob() { if (handle) CloseHandle(handle); }
};
static uint64_t number(std::string_view s, bool zero=false) {
    uint64_t v=0; auto r=std::from_chars(s.data(),s.data()+s.size(),v);
    if (s.empty() || r.ec!=std::errc() || r.ptr!=s.data()+s.size() || (!zero && !v))
        throw std::runtime_error("expected an unsigned decimal integer"+(zero?std::string():" greater than zero"));
    return v;
}
static std::string ascii(const std::wstring& s) {
    std::string r; for (wchar_t c:s) { if (c>127) throw std::runtime_error("option value must use ASCII"); r+=char(c); } return r;
}
static std::string filename(uint64_t i, bool part=false) {
    std::ostringstream s; s<<"data_"<<std::setw(2)<<std::setfill('0')<<i<<(part?".part":".csv"); return s.str();
}
static fs::path exe_directory() {
    std::vector<wchar_t> s(32768); DWORD n=GetModuleFileNameW(nullptr,s.data(),DWORD(s.size()));
    if (!n || n>=s.size()) throw std::runtime_error("cannot locate executable directory");
    return fs::path(std::wstring(s.data(),n)).parent_path();
}
struct RunLock {
    HANDLE h=INVALID_HANDLE_VALUE;
    explicit RunLock(const fs::path& p) {
        // The filesystem, rather than a spelling of the path, owns this lock.
        // CREATE_NEW also preserves any unrelated pre-existing reserved file.
        const fs::path file=p/L".rd_eda_generator.lock";
        h=CreateFileW(file.c_str(),GENERIC_READ|GENERIC_WRITE|DELETE,0,nullptr,CREATE_NEW,
                      FILE_ATTRIBUTE_HIDDEN|FILE_FLAG_DELETE_ON_CLOSE,nullptr);
        if (h==INVALID_HANDLE_VALUE) throw std::runtime_error("output directory is locked or contains an existing reserved lock file, Windows error "+std::to_string(GetLastError()));
    }
    ~RunLock() { if (h!=INVALID_HANDLE_VALUE) CloseHandle(h); }
};
struct Sha256 {
    BCRYPT_ALG_HANDLE alg=nullptr; BCRYPT_HASH_HANDLE hash=nullptr; std::vector<unsigned char> object;
    Sha256() {
        if (BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0) throw std::runtime_error("SHA256 provider failed");
        DWORD bytes=0,n=0;
        if (BCryptGetProperty(alg,BCRYPT_OBJECT_LENGTH,reinterpret_cast<PUCHAR>(&bytes),sizeof(bytes),&n,0)<0) throw std::runtime_error("SHA256 properties failed");
        object.resize(bytes);
        if (BCryptCreateHash(alg,&hash,object.data(),bytes,nullptr,0,0)<0) throw std::runtime_error("SHA256 creation failed");
    }
    ~Sha256() { if (hash) BCryptDestroyHash(hash); if (alg) BCryptCloseAlgorithmProvider(alg,0); }
    Sha256(const Sha256&)=delete; Sha256& operator=(const Sha256&)=delete;
    void update(const void* p,size_t n) {
        const auto* b=static_cast<const unsigned char*>(p);
        while (n) { ULONG k=ULONG(std::min<size_t>(n,1U<<30)); if (BCryptHashData(hash,const_cast<PUCHAR>(b),k,0)<0) throw std::runtime_error("SHA256 update failed"); b+=k; n-=k; }
    }
    std::string finish() {
        unsigned char digest[32]; if (BCryptFinishHash(hash,digest,32,0)<0) throw std::runtime_error("SHA256 finish failed");
        static constexpr char hex[]="0123456789abcdef"; std::string s; s.reserve(64);
        for (unsigned char v:digest) { s+=hex[v>>4]; s+=hex[v&15]; } return s;
    }
};
static void commit_rename(const fs::path& from,const fs::path& to,bool replace) {
    DWORD flags=MOVEFILE_WRITE_THROUGH|(replace?MOVEFILE_REPLACE_EXISTING:0);
    if (!MoveFileExW(from.c_str(),to.c_str(),flags)) throw std::runtime_error("atomic file commit failed, Windows error "+std::to_string(GetLastError()));
}
static void atomic_text(const fs::path& path,const std::string& content) {
    fs::path tmp=path; tmp+=L".tmp"; FILE* f=_wfopen(tmp.c_str(),L"wb");
    if (!f) throw std::runtime_error("cannot open metadata temporary file");
    bool ok=std::fwrite(content.data(),1,content.size(),f)==content.size();
    if (std::fflush(f)!=0 || _commit(_fileno(f))!=0) ok=false;
    if (std::fclose(f)!=0) ok=false;
    if (!ok) throw std::runtime_error("metadata write failed; temporary file retained");
    commit_rename(tmp,path,true);
}

struct Formatter {
    std::vector<std::string> prefix;
    Formatter():prefix(arch::W*arch::H) {
        for (int y=0;y<arch::H;++y) for (int x=0;x<arch::W;++x) prefix[y*arch::W+x]="SRB_"+std::to_string(x)+"_"+std::to_string(y)+"/";
    }
    char* pin(char* p,const routing::Endpoint& q) const {
        const auto& s=prefix[q.y*arch::W+q.x]; std::memcpy(p,s.data(),s.size()); p+=s.size();
        size_t n=std::strlen(arch::names[q.p]); std::memcpy(p,arch::names[q.p],n); return p+n;
    }
};
struct CsvWriter {
    FILE* file=nullptr; Sha256 sha; std::vector<char> buffer; size_t used=0; uint64_t rows=0,bytes=0;
    explicit CsvWriter(const fs::path& path):buffer(4U<<20) {
        file=_wfopen(path.c_str(),L"wb"); if (!file) throw std::runtime_error("cannot create owned partial CSV");
        std::setvbuf(file,nullptr,_IONBF,0); append("From,To,delay\n",14);
    }
    ~CsvWriter() { if (file) std::fclose(file); }
    void flush() {
        if (!used) return; if (std::fwrite(buffer.data(),1,used,file)!=used) throw std::runtime_error("CSV write failed; partial file retained");
        sha.update(buffer.data(),used); bytes+=used; used=0;
    }
    void append(const char* p,size_t n) { if (used+n>buffer.size()) flush(); std::memcpy(buffer.data()+used,p,n); used+=n; }
    void row(const Formatter& fmt,const Pair& q,int answer) {
        char line[128]; char* p=fmt.pin(line,q.from); *p++=','; p=fmt.pin(p,q.to); *p++=',';
        auto result=std::to_chars(p,line+sizeof(line)-1,answer); if (result.ec!=std::errc()) throw std::runtime_error("delay formatting failed");
        p=result.ptr; *p++='\n'; append(line,size_t(p-line)); ++rows;
    }
    std::string finish() {
        flush(); bool ok=std::fflush(file)==0; if (_commit(_fileno(file))!=0) ok=false;
        if (std::fclose(file)!=0) ok=false; file=nullptr;
        if (!ok) throw std::runtime_error("CSV durable flush failed; partial file retained"); return sha.finish();
    }
};
template<class F> static void parallel_indices(size_t count,unsigned threads,F&& task) {
    if (!count) return;
    if (threads==1) { for (size_t i=0;i<count;++i) task(0,i); return; }
    std::atomic<size_t> next{0}; std::atomic<bool> stop{false}; std::mutex error_mutex;
    std::exception_ptr error; std::vector<std::thread> workers; workers.reserve(threads);
    try {
        for (unsigned worker=0;worker<threads;++worker) workers.emplace_back([&,worker] {
            try {
                while (!stop.load(std::memory_order_relaxed)) {
                    size_t i=next.fetch_add(1,std::memory_order_relaxed); if (i>=count) break; task(worker,i);
                }
            } catch (...) {
                std::lock_guard<std::mutex> guard(error_mutex); if (!error) error=std::current_exception();
                stop.store(true,std::memory_order_relaxed);
            }
        });
    } catch (...) { stop.store(true,std::memory_order_relaxed); for (auto& worker:workers) worker.join(); throw; }
    for (auto& worker:workers) worker.join(); if (error) std::rethrow_exception(error);
}
