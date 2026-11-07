#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#include <psapi.h>
#include <io.h>
#include "uniform_sampling.hpp"
#include "exact_set.hpp"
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
static constexpr char VERSION[] = "rd_eda_exact_win64_uniform_1b_v7";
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
struct Config {
    fs::path out; uint64_t rows=1000000000,per_file=10000000,seed=2026110307000ULL;
    unsigned threads=std::max(1U,std::thread::hardware_concurrency());
    uint64_t memory_bytes=20000000000ULL,capacity_rows=0;
    data_sampling::Mode mode=data_sampling::Mode::UniformAll;
    bool benchmark=false,plan=false;
    std::string mode_name() const { return "uniform"; }
};
static uint64_t row_number(std::wstring v) {
    uint64_t multiplier=1;
    if (!v.empty()) {
        wchar_t suffix=v.back();
        if(suffix==L'B'||suffix==L'b') multiplier=1000000000ULL;
        else if(suffix==L'M'||suffix==L'm') multiplier=1000000ULL;
        else if(suffix==L'K'||suffix==L'k') multiplier=1000ULL;
        if(multiplier!=1) v.pop_back();
    }
    uint64_t n=number(ascii(v));
    if(n>data_generation::DOMAIN/multiplier) throw std::runtime_error("row count exceeds50bit query domain");
    return n*multiplier;
}
static void help() {
    std::cout<<"RD_EDA exact uniform data generator (Windows x64) "<<VERSION<<"\n"
      "Default: 1B labeled unique canonical directed queries on distinctSRBs, CURRENT_WORKING_DIRECTORY/out.\n"
      "--rows N (alias --count N): positive integer, optional K/M/B suffix; e.g. --rows 2B.\n"
      "--threads N: positive worker count, no20-thread cap; default hardware logical CPUs.\n"
      "--out PATH --per-file N --seed N --mode uniform --memory-gb N --resume --plan --help\n"
      "--benchmark N --capacity-rows N: generate N labels with full target set capacity.\n"
      "Default --per-file 10000000; --rows 2B produces200 files, data_01.csv..data_200.csv.\n"
      "Uniform canonical208x288 roles;distinct validSRBs;complete directed query sampling without replacement.\n"
      "No public weights,distance/terrain quotas,fixed coordinate blocks or within-task repeated queries.\n"
      "Default memory cap20GB; --memory-gb changes hardware budget, not sampling or labels.\n"
      "--plan reports settings without creating files or allocating large tables.\n"
      "Completed file boundaries resume with matching seed/mode/rows/per-file/capacity.\n"
      "Worker count and memory budget may change on resume. Existing0.3B is not excluded.\n"
      "CSV: From,To,delay. Labels: audited_graph_exact, not official hidden golden.\n";
}
static Config options(int argc,wchar_t** argv) {
    Config c; bool have_rows=false; uint64_t bench_rows=0;
    for(int i=1;i<argc;++i) {
        std::wstring a=argv[i];
        if(a==L"--help"||a==L"-h") { help();std::exit(0); }
        if(a==L"--resume") continue;
        if(a==L"--plan") { c.plan=true;continue; }
        if(i+1>=argc) throw std::runtime_error("missing option value");
        std::wstring v=argv[++i];
        if(a==L"--out") { if(v.empty()) throw std::runtime_error("empty output path");c.out=v; }
        else if(a==L"--rows"||a==L"--count") {c.rows=row_number(v);have_rows=true;}
        else if(a==L"--per-file") c.per_file=row_number(v);
        else if(a==L"--seed") c.seed=number(ascii(v));
        else if(a==L"--threads") {
            uint64_t n=number(ascii(v));
            if(n>(std::numeric_limits<unsigned>::max)()) throw std::runtime_error("thread count exceeds platform integer range");
            c.threads=unsigned(n);
        }
        else if(a==L"--memory-gb") {
            uint64_t n=number(ascii(v));
            if(n>(std::numeric_limits<SIZE_T>::max)()/1000000000ULL) throw std::runtime_error("memory budget overflows platform range");
            c.memory_bytes=n*1000000000ULL;
        }
        else if(a==L"--capacity-rows") c.capacity_rows=row_number(v);
        else if(a==L"--benchmark") { bench_rows=row_number(v);c.benchmark=true; }
        else if(a==L"--mode") {
            if(v==L"uniform") c.mode=data_sampling::Mode::UniformAll;
            else throw std::runtime_error("only --mode uniform supported;public weights removed");
        }
        else throw std::runtime_error("unknown option: "+ascii(a));
    }
    if(c.benchmark) {
        if(have_rows&&c.rows!=bench_rows) throw std::runtime_error("--rows and --benchmark disagree");
        c.rows=bench_rows;
    }
    if(c.per_file>10000000ULL) throw std::runtime_error("--per-file must not exceed10M");
    if(!c.capacity_rows) c.capacity_rows=c.benchmark?std::max(c.rows,1000000000ULL):c.rows;
    if(c.capacity_rows<c.rows) throw std::runtime_error("--capacity-rows must be at least rows");
    if(c.out.empty()) c.out=fs::current_path()/L"out";
    c.out=fs::absolute(c.out).lexically_normal();
    return c;
}
struct FileRecord { uint64_t index=0,rows=0; std::string sha; };
struct Totals {
    uint64_t proposals=0,duplicates=0,unreachable=0,expanded=0;
    double init_cpu=0,init_wall=0,query_cpu=0,query_wall=0,generation_cpu=0,generation_wall=0;
};
struct State { std::array<uint64_t,4> rng{}; std::vector<FileRecord> files; Totals totals; };
static uint64_t completed_rows(const State& s) { uint64_t n=0; for (const auto& f:s.files) n+=f.rows; return n; }
static void save_state(const Config& c,const State& s) {
    std::ostringstream o; o<<std::setprecision(17)<<"RD_EDA_DATA_GENERATOR_STATE 1\nversion "<<VERSION
      <<"\narchitecture "<<ARCH_SHA256<<"\nprofile "<<data_sampling::SAMPLING_ID
      <<"\ncapacity_rows "<<c.capacity_rows<<"\nseed "<<c.seed<<"\nmode "<<c.mode_name()<<"\nrows "<<c.rows<<"\nper_file "<<c.per_file<<"\nbenchmark "<<c.benchmark<<"\nthreads "<<c.threads<<"\nrng";
    for (uint64_t x:s.rng) o<<' '<<x;
    const auto& t=s.totals;
    o<<"\ntotals "<<t.proposals<<' '<<t.duplicates<<' '<<t.unreachable<<' '<<t.expanded<<' '
     <<t.init_cpu<<' '<<t.init_wall<<' '<<t.query_cpu<<' '<<t.query_wall<<' '<<t.generation_cpu<<' '<<t.generation_wall
     <<"\nfiles "<<s.files.size()<<'\n';
    for (const auto& f:s.files) o<<"file "<<f.index<<' '<<f.rows<<' '<<f.sha<<'\n';
    o<<"end\n"; atomic_text(c.out/"state.txt",o.str());
}
static State load_state(const Config& c) {
    std::ifstream in(c.out/"state.txt",std::ios::binary); if (!in) throw std::runtime_error("cannot read checkpoint");
    auto token=[&]() { std::string s; if (!(in>>s)) throw std::runtime_error("truncated checkpoint"); return s; };
    auto expect=[&](const std::string& s) { if (token()!=s) throw std::runtime_error("checkpoint schema/configuration mismatch: "+s); };
    auto integer=[&](bool z=true) { return number(token(),z); };
    auto real=[&]() { std::string s=token(); size_t n=0; double d=std::stod(s,&n); if (n!=s.size()||!std::isfinite(d)||d<0) throw std::runtime_error("invalid checkpoint timing"); return d; };
    expect("RD_EDA_DATA_GENERATOR_STATE"); expect("1"); expect("version"); expect(VERSION);
    expect("architecture"); expect(ARCH_SHA256); expect("profile"); expect(data_sampling::SAMPLING_ID);
    expect("capacity_rows"); if(integer(false)!=c.capacity_rows) throw std::runtime_error("checkpoint capacity mismatch");
    expect("seed"); if (integer(false)!=c.seed) throw std::runtime_error("checkpoint seed mismatch");
    expect("mode"); expect(c.mode_name()); expect("rows"); if (integer(false)!=c.rows) throw std::runtime_error("checkpoint rows mismatch");
    expect("per_file"); if (integer(false)!=c.per_file) throw std::runtime_error("checkpoint per-file mismatch");
    expect("benchmark"); if (integer()!=uint64_t(c.benchmark)) throw std::runtime_error("checkpoint benchmark mismatch");
    expect("threads"); if (integer(false)>(std::numeric_limits<unsigned>::max)()) throw std::runtime_error("invalid checkpoint worker count"); // Worker count may change when resuming.
    State s; expect("rng"); for (auto& x:s.rng) x=integer();
    if (!(s.rng[0]|s.rng[1]|s.rng[2]|s.rng[3])) throw std::runtime_error("invalid checkpoint RNG");
    expect("totals"); auto& t=s.totals; t.proposals=integer(); t.duplicates=integer(); t.unreachable=integer(); t.expanded=integer();
    t.init_cpu=real(); t.init_wall=real(); t.query_cpu=real(); t.query_wall=real(); t.generation_cpu=real(); t.generation_wall=real();
    expect("files"); uint64_t count=integer(); uint64_t file_count=(c.rows-1)/c.per_file+1;
    if (count>file_count) throw std::runtime_error("too many checkpoint files");
    uint64_t done=0;
    for (uint64_t i=1;i<=count;++i) {
        expect("file"); FileRecord f; f.index=integer(false); f.rows=integer(false); f.sha=token();
        if (f.index!=i || f.rows!=std::min(c.per_file,c.rows-done) || f.sha.size()!=64 || f.sha.find_first_not_of("0123456789abcdef")!=std::string::npos)
            throw std::runtime_error("invalid checkpoint file record");
        done+=f.rows; s.files.push_back(std::move(f));
    }
    expect("end"); std::string extra; if (in>>extra) throw std::runtime_error("extra checkpoint data"); return s;
}
static void check_directory(const Config& c,const State& s,bool resumed) {
    std::unordered_set<std::string> allowed;
    allowed.insert(".rd_eda_generator.lock");
    if (resumed) {
        for (const char* n:{"state.txt","state.txt.tmp","summary.json","summary.json.tmp","done.json","done.json.tmp"}) allowed.insert(n);
        for (const auto& f:s.files) { allowed.insert(filename(f.index)); allowed.insert(filename(f.index,true)); }
        if (completed_rows(s)<c.rows) allowed.insert(filename(s.files.size()+1,true));
    }
    for (const auto& e:fs::directory_iterator(c.out)) {
        DWORD a=GetFileAttributesW(e.path().c_str());
        if (!e.is_regular_file() || a==INVALID_FILE_ATTRIBUTES || (a&FILE_ATTRIBUTE_REPARSE_POINT) || !allowed.count(e.path().filename().string()))
            throw std::runtime_error("output directory has an unrecognized file; nothing will be overwritten");
    }
}
struct Distribution {
    uint64_t rows=0,sx=0,sy=0,tx=0,ty=0,dx=0,dy=0;
    std::array<uint64_t,arch::NP> from_ports{},to_ports{};
    std::array<uint64_t,3> dy_bins{};
    void add(const Pair& q) {
        ++rows; sx+=q.from.x; sy+=q.from.y; tx+=q.to.x; ty+=q.to.y;
        int x=std::abs(q.from.x-q.to.x),y=std::abs(q.from.y-q.to.y); dx+=x; dy+=y;
        ++from_ports[q.from.p]; ++to_ports[q.to.p]; ++dy_bins[y<=48?0:y<=60?1:2];
    }
};
static const std::unordered_map<std::string_view,int>& port_map() {
    static const auto m=[] { std::unordered_map<std::string_view,int> a; for (int p=0;p<arch::NP;++p) a.emplace(arch::names[p],p); return a; }(); return m;
}
static routing::Endpoint parse_endpoint(std::string_view s) {
    if (s.size()<9 || s.substr(0,4)!="SRB_") throw std::runtime_error("invalid checkpoint CSV pin");
    const char *p=s.data()+4,*end=s.data()+s.size(); unsigned x=0,y=0;
    auto a=std::from_chars(p,end,x); if (a.ec!=std::errc()||a.ptr==end||*a.ptr!='_') throw std::runtime_error("invalid pin x");
    auto b=std::from_chars(a.ptr+1,end,y); if (b.ec!=std::errc()||b.ptr==end||*b.ptr!='/') throw std::runtime_error("invalid pin y");
    auto it=port_map().find(std::string_view(b.ptr+1,size_t(end-b.ptr-1)));
    if (it==port_map().end() || x>=arch::W || y>=arch::H || !routing::exists(int(x),int(y))) throw std::runtime_error("unknown pin or nonexistent site");
    return {int(x),int(y),it->second};
}
static uint64_t parse_key(std::string_view line) {
    size_t a=line.find(','),b=a==std::string_view::npos?a:line.find(',',a+1);
    if (a==std::string_view::npos || b==std::string_view::npos || line.find(',',b+1)!=std::string_view::npos) throw std::runtime_error("invalid labeled CSV row");
    auto from=parse_endpoint(line.substr(0,a)),to=parse_endpoint(line.substr(a+1,b-a-1));
    if (number(line.substr(b+1),true)>=FastExact::INF) throw std::runtime_error("invalid nonfinite delay in checkpoint CSV");
    if (!(coredata::srcmap[from.p]>=0||arch::net_to[from.p]>=0) || !(coredata::dstmap[to.p]>=0||arch::net_from[to.p]>=0)) throw std::runtime_error("invalid endpoint role");
    if(from.x==to.x && from.y==to.y)throw std::runtime_error("sameSRB query outside uniform population");
    if(coredata::srcmap[from.p]<0||arch::net_to[from.p]>=0||coredata::dstmap[to.p]<0||arch::net_from[to.p]>=0)throw std::runtime_error("noncanonical endpoint outside uniform population");
    auto ns=from,nt=to; int extra=0;
    if (!routing::normalize(ns,nt,extra) || coredata::srcmap[ns.p]<0 || coredata::dstmap[nt.p]<0 || extra!=0) throw std::runtime_error("invalid endpoint normalization");
    return data_sampling::pair_key(from,to);
}
static void restore_file(const Config& c,const FileRecord& record,data_generation::ExactSet& set,Distribution& d) {
    fs::path final=c.out/filename(record.index),part=c.out/filename(record.index,true);
    bool have_final=fs::exists(final),have_part=fs::exists(part);
    if (have_final==have_part) throw std::runtime_error("checkpoint needs exactly one matching CSV or committed part per file");
    fs::path source=have_final?final:part; FILE* f=_wfopen(source.c_str(),L"rb"); if (!f) throw std::runtime_error("cannot read checkpoint CSV");
    std::unique_ptr<FILE,decltype(&std::fclose)> file(f,&std::fclose);
    Sha256 sha; std::vector<char> block(8U<<20); std::string carry; bool header=false;
    std::vector<uint64_t> keys; keys.reserve(size_t(record.rows));
    auto line=[&](std::string_view s) {
        if (!header) { if (s!="From,To,delay") throw std::runtime_error("checkpoint CSV header mismatch"); header=true; return; }
        if (keys.size()>=record.rows) throw std::runtime_error("too many rows in checkpoint CSV"); keys.push_back(parse_key(s));
    };
    for (;;) {
        size_t n=std::fread(block.data(),1,block.size(),f); if (!n) { if (std::ferror(f)) throw std::runtime_error("checkpoint CSV read failed"); break; }
        sha.update(block.data(),n); const char* p=block.data(); const char* end=p+n;
        while (p<end) {
            const char* nl=static_cast<const char*>(std::memchr(p,'\n',size_t(end-p)));
            if (!nl) { carry.append(p,end); if (carry.size()>192) throw std::runtime_error("oversized checkpoint CSV line"); break; }
            if (carry.empty()) line(std::string_view(p,size_t(nl-p)));
            else { carry.append(p,nl); line(carry); carry.clear(); }
            p=nl+1;
        }
    }
    if (!header || !carry.empty() || keys.size()!=record.rows || sha.finish()!=record.sha) throw std::runtime_error("checkpoint CSV rows/SHA256 mismatch; refusing to resume");
    file.reset(); // Do not use parsed keys until the complete file hash passes.
    for (uint64_t key:keys) {
        if (!set.insert(key)) throw std::runtime_error("duplicate ordered pair in completed CSV files"); d.add(data_sampling::pair_from_key(key));
    }
    if (!have_final) commit_rename(part,final,false);
    std::cout<<"resume verified "<<filename(record.index)<<" rows="<<record.rows<<std::endl;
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
// Only this function runs query workers. Sampler, global deduplication, ordered
// output and checkpoints remain on the owner thread. Each solver is private.
static void solve_batch(std::vector<std::unique_ptr<FastExact>>& exact,const std::vector<Pair>& pairs,std::vector<int>& answers,uint64_t& expanded) {
    answers.resize(pairs.size()); std::vector<uint64_t> counts(exact.size());
    // Locality affects computation order only. Results remain at their original
    // random-stream indices, so no endpoint or file distribution is changed.
    std::vector<size_t> order(pairs.size());
    for(size_t i=0;i<order.size();++i)order[i]=i;
    auto normalized_target=[&](size_t i){int p=pairs[i].to.p;return arch::net_from[p]>=0?arch::net_from[p]:p;};
    std::stable_sort(order.begin(),order.end(),[&](size_t a,size_t b){return normalized_target(a)<normalized_target(b);});
    parallel_indices(pairs.size(),unsigned(exact.size()),[&](unsigned worker,size_t j) {
        const size_t i=order[j];
        auto& solver=*exact[worker]; answers[i]=solver.solve(pairs[i].from,pairs[i].to); counts[worker]+=solver.expanded;
    });
    for (uint64_t count:counts) expanded+=count;
}
template<class A> static void json_array(std::ostream& o,const A& a) {
    o<<'['; bool first=true; for (auto v:a) { if (!first) o<<','; first=false; o<<v; } o<<']';
}
static void summary(const Config& c,const State& s,const Distribution& d,const data_generation::ExactSet& set,double resume_cpu,double resume_wall,uint64_t run_rows,double run_wall,double init_wall_this_run,double generation_wall_this_run) {
    std::ostringstream o; o<<std::setprecision(12); const auto& t=s.totals;
    Sha256 manifest; for (const auto& f:s.files) { std::string line=filename(f.index)+" "+std::to_string(f.rows)+" "+f.sha+"\n"; manifest.update(line.data(),line.size()); }
    o<<"{\n  \"schema\":1,\n  \"exe_version\":\""<<VERSION<<"\",\n  \"architecture_header_sha256\":\""<<ARCH_SHA256<<"\",\n  \"sampling_identity\":\""<<data_sampling::SAMPLING_ID<<"\",\n  \"label_type\":\"audited_graph_exact\",\n  \"rows\":"<<d.rows<<",\n  \"requested_rows\":"<<c.rows<<",\n  \"per_file\":"<<c.per_file<<",\n  \"seed\":"<<c.seed<<",\n  \"mode\":\""<<c.mode_name()<<"\",\n  \"benchmark\":"<<(c.benchmark?"true":"false")<<",\n"
      <<"  \"capacity_rows\":"<<c.capacity_rows<<",\n"
      <<"  \"population_queries_before_reachability\":217090885939200,\n  \"valid_srbs\":60200,\n  \"canonical_source_ports\":208,\n  \"canonical_target_ports\":288,\n  \"include_same_srb\":false,\n  \"public_port_weights_used\":false,\n  \"distance_or_terrain_quotas\":false,\n  \"prng\":\"xoshiro256**;unbiased bounded rejection;fixed seed reproducible\",\n"
      <<"  \"torus_x\":"<<PhysicalTorus::TX<<",\n  \"torus_y\":"<<PhysicalTorus::TY<<",\n"
      <<"  \"threads_this_run\":"<<c.threads<<",\n  \"lower_table_prewarm_scope\":\"all transit-reachable target ports, once before starting query workers\",\n  \"process_allocation_cap_bytes\":"<<RAM_LIMIT<<",\n"
      <<"  \"unique_hashset\":{\"type\":\"exact_bijective50_bucket18_suffix32_with_fullkey_overflow\",\"entries\":"<<set.size()<<",\"slots\":"<<set.capacity()<<",\"bytes\":"<<set.bytes()<<",\"overflow_entries\":"<<set.overflow_size()<<",\"duplicate_proposals\":"<<t.duplicates<<"},\n"
      <<"  \"proposed_pairs\":"<<t.proposals<<",\n  \"rejected_unreachable\":"<<t.unreachable<<",\n  \"rejected_key_policy\":\"unreachable keys are not retained; accepted pairs alone populate the global set\",\n"
      <<"  \"expanded_states\":"<<t.expanded<<",\n  \"init_cpu_s\":"<<t.init_cpu<<",\n  \"init_wall_s\":"<<t.init_wall<<",\n  \"query_cpu_s\":"<<t.query_cpu<<",\n  \"query_wall_s\":"<<t.query_wall<<",\n"
      <<"  \"generation_cpu_s\":"<<t.generation_cpu<<",\n  \"generation_wall_s\":"<<t.generation_wall<<",\n  \"resume_validation_cpu_s_this_run\":"<<resume_cpu<<",\n  \"resume_validation_wall_s_this_run\":"<<resume_wall<<",\n"
      <<"  \"peak_process_rss_bytes_this_run\":"<<peak_rss()<<",\n  \"new_rows_this_run\":"<<run_rows<<",\n  \"run_wall_s\":"<<run_wall<<",\n  \"initialization_wall_s_this_run\":"<<init_wall_this_run<<",\n  \"full_output_generation_wall_s_this_run\":"<<generation_wall_this_run<<",\n  \"measured_full_output_rows_per_s_this_run\":";
    if (run_rows && generation_wall_this_run>0) o<<double(run_rows)/generation_wall_this_run; else o<<"null";
    o<<",\n  \"extrapolated_target_wall_s\":";
    if (run_rows && generation_wall_this_run>0) o<<init_wall_this_run+double(c.capacity_rows)*generation_wall_this_run/double(run_rows); else o<<"null";
    o<<",\n  \"extrapolation_scope\":\"initialization once plus measured full-output generation wall time per new row times target capacity; not a target-size measurement or a 10-hour guarantee; benchmark allocates the target hash capacity but has lower occupancy\",\n"
      <<"  \"timing_scope\":\"init includes sampler, set allocation and all lower tables; query is exact batch solve only; generation includes sampling, dedup, solve, durable CSV and SHA, excludes per-file checkpoint/rename/summary writes; run_wall includes the complete process; prior interrupted uncommitted work is not accumulated\",\n"
      <<"  \"hidden_distribution_proven\":false,\n  \"ten_hour_completion_proven\":false,\n  \"distribution_note\":\"uniform canonical208x288 directed pairs on distinct60200 SRBs;unbiased bounded PRNG,complete-key duplicate rejection;no public weighting;not a claim about official hidden distribution\",\n"
      <<"  \"coordinate_means\":{\"from_x\":"<<(d.rows?double(d.sx)/d.rows:0)<<",\"from_y\":"<<(d.rows?double(d.sy)/d.rows:0)<<",\"to_x\":"<<(d.rows?double(d.tx)/d.rows:0)<<",\"to_y\":"<<(d.rows?double(d.ty)/d.rows:0)<<"},\n"
      <<"  \"mean_abs_dx\":"<<(d.rows?double(d.dx)/d.rows:0)<<",\n  \"mean_abs_dy\":"<<(d.rows?double(d.dy)/d.rows:0)<<",\n  \"abs_dy_bins_0_48__49_60__61_549\":"; json_array(o,d.dy_bins);
    o<<",\n  \"from_port_counts\":"; json_array(o,d.from_ports); o<<",\n  \"to_port_counts\":"; json_array(o,d.to_ports);
    o<<",\n  \"port_order\":\"supplied architecture port-name order\",\n  \"file_manifest_sha256\":\""<<manifest.finish()<<"\",\n  \"files\":[";
    for (size_t i=0;i<s.files.size();++i) { const auto& f=s.files[i]; if (i) o<<','; o<<"{\"name\":\""<<filename(f.index)<<"\",\"rows\":"<<f.rows<<",\"sha256\":\""<<f.sha<<"\"}"; }
    o<<"]\n}\n"; atomic_text(c.out/"summary.json",o.str());
}
int wmain(int argc,wchar_t** argv) { try {
    const auto run_start=Clock::now(); const double run_cpu=cpu(); Config c=options(argc,argv);
    const uint64_t capacity_rows=c.capacity_rows;
    RAM_LIMIT=c.memory_bytes;
    const uint64_t slots=data_generation::capacity_for(capacity_rows);
    if (c.plan) {
        std::cout << "{\"exe_version\":\"" << VERSION << "\",\"rows\":" << c.rows
            << ",\"per_file\":" << c.per_file << ",\"files\":" << (c.rows-1)/c.per_file+1
            << ",\"seed\":" << c.seed << ",\"threads\":" << c.threads
            << ",\"hash_slots\":" << slots << ",\"hash_bytes\":" << data_generation::storage_bytes(slots)
            << ",\"mode\":\""<<c.mode_name()<<"\",\"output\":\""<<c.out.generic_u8string()<<"\""
            << ",\"torus_x\":" << PhysicalTorus::TX << ",\"torus_y\":" << PhysicalTorus::TY
            << ",\"process_allocation_cap_bytes\":" << RAM_LIMIT
            << ",\"sampling_identity\":\"" << data_sampling::SAMPLING_ID << "\""
            << ",\"population_queries_before_reachability\":217090885939200,\"canonical_source_ports\":208,\"canonical_target_ports\":288,\"include_same_srb\":false,\"public_port_weights_used\":false"
            << ",\"excludes_old_dataset\":false,\"creates_output\":false}\n";
        return 0;
    }
    if(data_generation::storage_bytes(slots)>=RAM_LIMIT) throw std::runtime_error("deduplication table alone exceeds --memory-gb; increase budget or reduce rows");
    MemoryJob memory_job;
    if (slots>uint64_t((std::numeric_limits<size_t>::max)()/sizeof(uint64_t))) throw std::runtime_error("unsupported hash-set capacity");
    fs::create_directories(c.out); RunLock lock(c.out);
    bool resumed=fs::exists(c.out/"state.txt"); State s=resumed?load_state(c):State{}; check_directory(c,s,resumed);
    const double prior_generation_wall=s.totals.generation_wall;
    data_sampling::Sampler sampler(c.seed,c.mode);
    if (resumed) sampler.set_rng_state(s.rng); else { s.rng=sampler.rng_state(); save_state(c,s); }
    data_generation::ExactSet accepted{size_t(slots)}; Distribution distribution;
    const double restore_cpu=cpu(); const auto restore_start=Clock::now();
    for (const auto& f:s.files) restore_file(c,f,accepted,distribution);
    const double resume_cpu=cpu()-restore_cpu,resume_wall=seconds(restore_start);
    const uint64_t restored_rows=distribution.rows;
    std::vector<std::unique_ptr<FastExact>> exact; exact.reserve(c.threads);
    if (distribution.rows<c.rows) {
        auto shared=std::make_shared<PhysicalTorus>(); exact.push_back(std::make_unique<FastExact>(shared));
        std::vector<int> targets; for (int p=0;p<arch::NP;++p) if (exact[0]->transit_target[p]) targets.push_back(p);
        const uint64_t minimum_runtime_bytes=accepted.bytes()+uint64_t(targets.size())*PhysicalTorus::TS*16
            +uint64_t(c.threads)*exact[0]->scratch_bytes()+(128ULL<<20);
        if(minimum_runtime_bytes>RAM_LIMIT) throw std::runtime_error("requested worker storage exceeds memory budget; increase --memory-gb or reduce --threads");
        std::atomic<size_t> complete{0}; std::mutex progress_mutex; auto last=Clock::now();
        // lower_for writes separate target slots; its diagnostic counters must
        // be synchronized by PhysicalTorus. No query worker exists yet.
        parallel_indices(targets.size(),c.threads,[&](unsigned,size_t i) {
            shared->lower_for(targets[i]); size_t n=complete.fetch_add(1,std::memory_order_relaxed)+1;
            std::lock_guard<std::mutex> guard(progress_mutex);
            if (seconds(last)>=5 || n==targets.size()) { std::cout<<"initializing exact lower bounds tables="<<n<<'/'<<targets.size()<<" peak_rss_bytes="<<peak_rss()<<std::endl; last=Clock::now(); }
        });
        for (unsigned i=1;i<c.threads;++i) exact.push_back(std::make_unique<FastExact>(shared));
    }
    memory_guard(); const double init_wall_this_run=seconds(run_start)-resume_wall;
    s.totals.init_cpu+=cpu()-run_cpu-resume_cpu; s.totals.init_wall+=init_wall_this_run;
    const auto generation_start=Clock::now();
    Formatter formatter; std::vector<Pair> pairs; std::vector<int> answers; pairs.reserve(4096); answers.reserve(4096);
    auto progress=Clock::now();
    while (distribution.rows<c.rows) {
        const auto file_start=Clock::now(); const double file_cpu=cpu();
        const uint64_t index=s.files.size()+1,wanted=std::min(c.per_file,c.rows-distribution.rows);
        fs::path part=c.out/filename(index,true),final=c.out/filename(index);
        if (fs::exists(final)) throw std::runtime_error("unrecorded final CSV exists; refusing to overwrite");
        CsvWriter writer(part);
        while (writer.rows<wanted) {
            pairs.clear(); size_t batch=size_t(std::min<uint64_t>(4096,wanted-writer.rows));
            std::unordered_set<uint64_t> pending; pending.reserve(batch*2);
            while (pairs.size()<batch) {
                Pair q=sampler.sample(); ++s.totals.proposals;
                if (accepted.contains(q.key) || !pending.insert(q.key).second) { ++s.totals.duplicates; continue; }
                pairs.push_back(q);
            }
            double qcpu=cpu(); auto qwall=Clock::now(); solve_batch(exact,pairs,answers,s.totals.expanded);
            s.totals.query_cpu+=cpu()-qcpu; s.totals.query_wall+=seconds(qwall);
            for (size_t i=0;i<pairs.size();++i) {
                int answer=answers[i]; if (answer==-1) { ++s.totals.unreachable; continue; }
                if (answer<0 || answer>=FastExact::INF) throw std::runtime_error("exact solver returned an invalid/nonfinite answer");
                if (accepted.size()+1>accepted.capacity()*0.8L) throw std::runtime_error("exact hash-set load would exceed 0.8");
                if (!accepted.insert(pairs[i].key)) throw std::runtime_error("unexpected duplicate accepted key");
                writer.row(formatter,pairs[i],answer); distribution.add(pairs[i]);
            }
            memory_guard();
            if (seconds(progress)>=5) {
                double elapsed=seconds(run_start); uint64_t generated=distribution.rows-restored_rows;
                double generation_elapsed=seconds(generation_start);
                double rate=generation_elapsed>0?generated/generation_elapsed:0;
                std::cout<<"rows="<<distribution.rows<<'/'<<c.rows<<" file="<<index<<" file_rows="<<writer.rows
                  <<" wall_s="<<elapsed<<" generation_rows_per_s="<<rate<<" remaining_hours="<<(rate>0?(c.rows-distribution.rows)/rate/3600.0:0)
                  <<" peak_memory_gb="<<peak_rss()/1e9<<std::endl;
                progress=Clock::now();
            }
        }
        std::string hash=writer.finish(); s.rng=sampler.rng_state(); s.files.push_back({index,writer.rows,hash});
        s.totals.generation_cpu+=cpu()-file_cpu; s.totals.generation_wall+=seconds(file_start);
        // State commits first. A completed .part is recoverable after a crash
        // before its rename; unrecorded final CSVs are never guessed or reused.
        save_state(c,s); commit_rename(part,final,false);
        summary(c,s,distribution,accepted,resume_cpu,resume_wall,distribution.rows-restored_rows,seconds(run_start),init_wall_this_run,s.totals.generation_wall-prior_generation_wall);
        std::cout<<"committed "<<filename(index)<<" rows="<<writer.rows<<" sha256="<<hash<<std::endl;
    }
    if (accepted.size()!=c.rows || distribution.rows!=completed_rows(s)) throw std::runtime_error("final global uniqueness/row count invariant failed");
    save_state(c,s); summary(c,s,distribution,accepted,resume_cpu,resume_wall,distribution.rows-restored_rows,seconds(run_start),init_wall_this_run,s.totals.generation_wall-prior_generation_wall);
    std::ostringstream done; done<<"{\"schema\":1,\"status\":\"complete\",\"exe_version\":\""<<VERSION<<"\",\"label_type\":\"audited_graph_exact\",\"rows\":"<<c.rows<<",\"files\":"<<s.files.size()<<"}\n";
    atomic_text(c.out/"done.json",done.str());
    double elapsed=seconds(run_start); uint64_t generated=distribution.rows-restored_rows;
    std::cout<<"complete rows="<<distribution.rows<<" files="<<s.files.size()<<" run_wall_s="<<elapsed;
    double generation_wall=s.totals.generation_wall-prior_generation_wall;
    if (generated && generation_wall>0) std::cout<<" measured_full_output_rows_per_s="<<generated/generation_wall<<" extrapolated_target_wall_s="<<init_wall_this_run+generation_wall*double(c.capacity_rows)/generated<<" (initialization once + throughput extrapolation, not measured target size)";
    std::cout<<std::endl; return 0;
} catch (const std::exception& e) { std::cerr<<"ERROR: "<<e.what()<<"\nExisting files and partial output are retained. Resume only with the same configuration.\n"; return 1; } }
