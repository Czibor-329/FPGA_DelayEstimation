#include "common.hpp"
#include "sampling_plan.hpp"
#include "field_solver.hpp"
#include <map>
using mechanism_data::Plan;
static std::string json_quote(std::string_view value) {
    std::string out="\"";
    for(unsigned char c:value) {
        if(c=='\"'||c=='\\'){out+='\\';out+=char(c);}
        else if(c=='\n')out+="\\n";
        else if(c=='\r')out+="\\r";
        else if(c=='\t')out+="\\t";
        else if(c<32)throw std::runtime_error("unsupported control character in JSON string");
        else out+=char(c);
    }
    return out+'\"';
}
static std::string digest(std::string_view value) {Sha256 s;s.update(value.data(),value.size());return s.finish();}
static std::string file_digest(const fs::path& path) {
    FILE* f=_wfopen(path.c_str(),L"rb");if(!f)throw std::runtime_error("cannot read file for SHA256");
    std::unique_ptr<FILE,decltype(&std::fclose)> guard(f,&std::fclose);Sha256 s;std::vector<char>b(8U<<20);
    for(;;){size_t n=std::fread(b.data(),1,b.size(),f);if(n)s.update(b.data(),n);if(!n){if(std::ferror(f))throw std::runtime_error("SHA256 file read failed");break;}}
    return s.finish();
}
template<class A>static void json_array(std::ostream&out,const A&values) {out<<'[';bool first=true;for(auto value:values){if(!first)out<<',';first=false;out<<value;}out<<']';}
struct Config {
    fs::path out,export_plan;uint64_t rows=0,per_file=0,seed=2026110306000ULL,memory=20000000000ULL;
    unsigned families=500,sisters=8,source_ports=100,target_ports=250,threads=std::max(1U,std::thread::hardware_concurrency());
    bool plan=false;std::string engine="field";
};
static uint64_t row_number(std::wstring value) {
    uint64_t m=1;if(!value.empty()){auto c=value.back();if(c==L'K'||c==L'k')m=1000;if(c==L'M'||c==L'm')m=1000000;if(c==L'B'||c==L'b')m=1000000000;if(m!=1)value.pop_back();}
    auto n=number(ascii(value));if(n>(std::numeric_limits<uint64_t>::max)()/m)throw std::runtime_error("row overflow");return n*m;
}
static void help(){std::cout<<"RD_EDA matched mechanism generator "<<VERSION<<"\n"
    "Default:500 experiments x8 sister positions x100 source ports x250 target ports =100000000 rows.\n"
    "100 fixed directed shapes:50 near1..32,30 mid33..128,20 far129plus.\n"
    "Kinds:translation,gap_scan,block_scan,board_edge,ordinary_control. Labels:audited_graph_exact.\n"
    "--families N:default500,max500; --sisters N:2..16,default8\n"
    "--source-ports N:1..208,default100; --target-ports N:1..288,default250\n"
    "--rows N (alias --count/--benchmark):K/M/B accepted; MUST be a whole-family multiple.\n"
    "--threads N:default hardware CPUs;bounded cross-source execution,no8/20worker cap.\n"
    "--out PATH:default CURRENT_WORKING_DIRECTORY/out;ONE COMPLETE EXPERIMENT PER CSV.\n"
    "--seed N --memory-gb N:default20 --engine field --plan --export-plan NEW_DIR --resume --help\n"
    "--export-plan writes frozen metadata only into a NEW separate directory;no labels.\n"
    "Plan creates no output. Same settings automatically resume; threads/memory may change.\n"
    "No truncated families. v4 checkpoints incompatible. Old0.3B/1B NOT excluded.\n"
    "Diagnostic contrasts,NOT uniform population sampling. No predictions/labels used in selection.\n"
    "Whole family+directed displacement share TRAIN/CAL/DEV split,not fully independent blind data.\n"
    "Ordinary controls are geometry-only;scan names do not certify actual route crossings.\n";}
static Config options(int argc,wchar_t**argv){
    Config c;bool have_rows=false,have_families=false;uint64_t requested=0;
    auto pos=[](const std::wstring&v){auto n=number(ascii(v));if(n>(std::numeric_limits<unsigned>::max)())throw std::runtime_error("option exceeds unsigned");return unsigned(n);};
    for(int i=1;i<argc;++i){std::wstring a=argv[i];if(a==L"--help"||a==L"-h"){help();std::exit(0);}if(a==L"--plan"){c.plan=true;continue;}if(a==L"--resume")continue;
        if(i+1>=argc)throw std::runtime_error("missing option value");std::wstring v=argv[++i];
        if(a==L"--families"){c.families=pos(v);have_families=true;}
        else if(a==L"--sisters")c.sisters=pos(v);
        else if(a==L"--source-ports")c.source_ports=pos(v);
        else if(a==L"--target-ports")c.target_ports=pos(v);
        else if(a==L"--threads")c.threads=pos(v);
        else if(a==L"--rows"||a==L"--count"||a==L"--benchmark"){auto n=row_number(v);if(have_rows&&n!=requested)throw std::runtime_error("row options disagree");requested=n;have_rows=true;}
        else if(a==L"--per-file")c.per_file=row_number(v);
        else if(a==L"--seed")c.seed=number(ascii(v));
        else if(a==L"--out"){if(v.empty())throw std::runtime_error("empty output path");c.out=v;}
        else if(a==L"--export-plan"){if(v.empty())throw std::runtime_error("empty plan path");c.export_plan=fs::absolute(v).lexically_normal();c.plan=true;}
        else if(a==L"--memory-gb"){auto n=number(ascii(v));if(n>(std::numeric_limits<SIZE_T>::max)()/1000000000ULL)throw std::runtime_error("memory overflow");c.memory=n*1000000000ULL;}
        else if(a==L"--engine"){if(ascii(v)!="field")throw std::runtime_error("only exact field engine supported");}
        else throw std::runtime_error("unknown option:"+ascii(a));
    }
    if(c.source_ports>208||c.target_ports>288||c.sisters<2||c.sisters>16||c.per_file>10000000ULL)throw std::runtime_error("port/sister/shard outside supported domain");
    uint64_t width=uint64_t(c.sisters)*c.source_ports*c.target_ports;
    if(have_rows){if(requested%width)throw std::runtime_error("rows must be a multiple of complete family width "+std::to_string(width)+";use --families N");auto f=requested/width;if(f>500)throw std::runtime_error("too many families");if(have_families&&c.families!=f)throw std::runtime_error("families and rows disagree");c.families=unsigned(f);}
    if(!c.families||c.families>500)throw std::runtime_error("families must be1..500");c.rows=uint64_t(c.families)*width;
    if(c.per_file&&c.per_file!=width)throw std::runtime_error("each experiment must occupy one CSV;--per-file must equal family width "+std::to_string(width));c.per_file=width;
    if(c.out.empty())c.out=fs::current_path()/L"out";c.out=fs::absolute(c.out).lexically_normal();return c;
}
struct Metadata{std::map<std::string,std::string>content,sha;std::string signature;};
static Metadata metadata(const Plan&p){
    Metadata m;std::ostringstream ports,families,groups,sampling;
    ports<<"role,canonical_id,port_name\n";for(int port=0;port<arch::NP;++port){if(coredata::srcmap[port]>=0)ports<<"source,"<<coredata::srcmap[port]<<','<<arch::names[port]<<'\n';if(coredata::dstmap[port]>=0)ports<<"target,"<<coredata::dstmap[port]<<','<<arch::names[port]<<'\n';}
    families<<"family_id,kind,dx,dy,split,source_port_ids,target_port_ids,scan_axis,boundary,block_index,csv_file\n";
    groups<<"group_id,family_id,sister_id,source_x,source_y,target_x,target_y,scan_offset,first_data_row,last_data_row,rows\n";
    uint64_t row=0,gid=0;
    for(const auto&f:p.families){families<<f.id<<','<<f.kind<<','<<f.dx<<','<<f.dy<<','<<f.split<<',';
        for(size_t k=0;k<f.source_ports.size();++k){if(k)families<<';';families<<coredata::srcmap[f.source_ports[k]];}families<<',';
        for(size_t k=0;k<f.target_ports.size();++k){if(k)families<<';';families<<coredata::dstmap[f.target_ports[k]];}families<<','<<f.scan_axis<<','<<f.boundary<<','<<f.block_index<<','<<filename(f.id+1)<<'\n';
        for(size_t j=0;j<f.placements.size();++j){const auto&g=f.placements[j];groups<<gid++<<','<<f.id<<','<<j<<','<<g.source_site%arch::W<<','<<g.source_site/arch::W<<','<<g.target_site%arch::W<<','<<g.target_site/arch::W<<','<<g.scan_offset<<','<<row+1<<','<<row+p.group_width<<','<<p.group_width<<'\n';row+=p.group_width;}
    }
    if(row!=p.rows)throw std::runtime_error("metadata row invariant");
    sampling<<"{\"schema\":1,\"version\":"<<json_quote(VERSION)<<",\"architecture_sha256\":"<<json_quote(ARCH_SHA256)<<",\"seed\":"<<p.seed<<",\"rows\":"<<p.rows<<",\"families\":"<<p.families.size()<<",\"sisters\":"<<p.sister_count<<",\"source_ports\":"<<p.source_port_count<<",\"target_ports\":"<<p.target_port_count<<",\"coordinate_pairs\":"<<gid
        <<",\"profile\":\"mechanism_100m_v6_50near_30mid_20far\",\"distance_definition\":\"raw endpoint Chebyshev;not estimator execution region\",\"sampling\":\"label-independent matched mechanism contrasts,not uniform population\",\"row_order\":\"family,sister,source_port,target_port\",\"split_unit\":\"directed dx/dy shape;whole family and same shape share split\",\"split_not_fully_independent_blind_test\":true,\"cross_dataset_exclusion\":false,\"kind_is_route_crossing_certificate\":false,\"ordinary_control_guarantees_model_correct\":false,\"canonical_endpoint_extra\":0,\"partial_families\":false}";
    m.content["ports.csv"]=ports.str();m.content["families.csv"]=families.str();m.content["groups.csv"]=groups.str();Sha256 sign;
    for(const auto&v:m.content){sign.update(v.first.data(),v.first.size());auto h=digest(v.second);sign.update(h.data(),h.size());}auto base=sampling.str();auto h=digest(base);sign.update(h.data(),h.size());m.signature=sign.finish();base.pop_back();m.content["sampling.json"]=base+",\"plan_sha256\":"+json_quote(m.signature)+"}\n";
    for(const auto&v:m.content)m.sha[v.first]=digest(v.second);return m;
}
struct FileRecord{uint64_t index=0,rows=0;std::string sha;};
struct Totals{double init_cpu=0,init_wall=0,query_cpu=0,query_wall=0;uint64_t fields=0,astar_calls=0,expanded=0;};
struct State{std::vector<FileRecord>files;Totals totals;};
static uint64_t completed(const State&s){uint64_t n=0;for(const auto&f:s.files)n+=f.rows;return n;}
static void save_state(const Config&c,const Metadata&m,const State&s) {
    std::ostringstream o;o<<std::setprecision(17)<<"RD_EDA_MECHANISM_STATE 1\nversion "<<VERSION<<"\narchitecture "<<ARCH_SHA256<<"\nplan "<<m.signature<<"\nrows "<<c.rows<<"\nper_file "<<c.per_file<<"\nseed "<<c.seed<<"\nsource_ports "<<c.source_ports<<"\ntarget_ports "<<c.target_ports<<"\nsisters "<<c.sisters<<"\ntotals "
      <<s.totals.init_cpu<<' '<<s.totals.init_wall<<' '<<s.totals.query_cpu<<' '<<s.totals.query_wall<<' '<<s.totals.fields<<' '<<s.totals.astar_calls<<' '<<s.totals.expanded<<"\nfiles "<<s.files.size()<<'\n';
    for(const auto&f:s.files)o<<"file "<<f.index<<' '<<f.rows<<' '<<f.sha<<'\n';o<<"end\n";atomic_text(c.out/"state.txt",o.str());
}
static State load_state(const Config&c,const Metadata&m) {
    std::ifstream in(c.out/"state.txt",std::ios::binary);if(!in)throw std::runtime_error("cannot read checkpoint");
    auto token=[&](){std::string s;if(!(in>>s))throw std::runtime_error("truncated checkpoint");return s;};
    auto expect=[&](const std::string&s){if(token()!=s)throw std::runtime_error("checkpoint configuration mismatch:"+s);};
    auto integer=[&](bool zero=true){return number(token(),zero);};
    auto real=[&](){std::string text=token();size_t n=0;double v=std::stod(text,&n);if(n!=text.size()||!std::isfinite(v)||v<0)throw std::runtime_error("invalid checkpoint timing");return v;};
    expect("RD_EDA_MECHANISM_STATE");expect("1");expect("version");expect(VERSION);expect("architecture");expect(ARCH_SHA256);expect("plan");expect(m.signature);
    expect("rows");if(integer(false)!=c.rows)throw std::runtime_error("checkpoint rows mismatch");expect("per_file");if(integer(false)!=c.per_file)throw std::runtime_error("checkpoint per-file mismatch");
    expect("seed");if(integer(false)!=c.seed)throw std::runtime_error("checkpoint seed mismatch");expect("source_ports");if(integer(false)!=c.source_ports)throw std::runtime_error("checkpoint source ports mismatch");
    expect("target_ports");if(integer(false)!=c.target_ports)throw std::runtime_error("checkpoint target ports mismatch");expect("sisters");if(integer(false)!=c.sisters)throw std::runtime_error("checkpoint target groups mismatch");
    State s;expect("totals");s.totals.init_cpu=real();s.totals.init_wall=real();s.totals.query_cpu=real();s.totals.query_wall=real();s.totals.fields=integer();s.totals.astar_calls=integer();s.totals.expanded=integer();
    expect("files");uint64_t count=integer(),done=0;if(count>(c.rows-1)/c.per_file+1)throw std::runtime_error("too many checkpoint shards");
    for(uint64_t i=1;i<=count;++i){expect("file");FileRecord f;f.index=integer(false);f.rows=integer(false);f.sha=token();if(f.index!=i||f.rows!=std::min(c.per_file,c.rows-done)||f.sha.size()!=64||f.sha.find_first_not_of("0123456789abcdef")!=std::string::npos)throw std::runtime_error("invalid checkpoint file record");done+=f.rows;s.files.push_back(f);}
    expect("end");std::string extra;if(in>>extra)throw std::runtime_error("extra checkpoint bytes");return s;
}
static void check_directory(const Config&c,const Metadata&m,const State&s,bool resumed) {
    std::unordered_set<std::string>allowed{".rd_eda_generator.lock"};
    if(resumed){for(const char*n:{"state.txt","state.txt.tmp","summary.json","summary.json.tmp","done.json","done.json.tmp"})allowed.insert(n);for(const auto&x:m.content){allowed.insert(x.first);allowed.insert(x.first+".tmp");}for(const auto&f:s.files){allowed.insert(filename(f.index));allowed.insert(filename(f.index,true));}if(completed(s)<c.rows)allowed.insert(filename(s.files.size()+1,true));}
    for(const auto&e:fs::directory_iterator(c.out)){DWORD a=GetFileAttributesW(e.path().c_str());if(!e.is_regular_file()||a==INVALID_FILE_ATTRIBUTES||(a&FILE_ATTRIBUTE_REPARSE_POINT)||!allowed.count(e.path().filename().string()))throw std::runtime_error("unrecognized output entry; nothing overwritten");}
}
static void ensure_metadata(const Config&c,const Metadata&m) {
    // Validate all present files before repairing any missing owned metadata.
    for(const auto&x:m.content)if(fs::exists(c.out/x.first)&&file_digest(c.out/x.first)!=m.sha.at(x.first))throw std::runtime_error("frozen metadata SHA256 mismatch:"+x.first);
    for(const auto&x:m.content)if(!fs::exists(c.out/x.first))atomic_text(c.out/x.first,x.second);
}
static void restore_file(const Config&c,const Plan&p,const FileRecord&record,uint64_t first_row) {
    fs::path final=c.out/filename(record.index),part=c.out/filename(record.index,true);bool f=fs::exists(final),q=fs::exists(part);if(f==q)throw std::runtime_error("checkpoint shard needs exactly one CSV or committed.part");
    fs::path path=f?final:part;FILE*input=_wfopen(path.c_str(),L"rb");if(!input)throw std::runtime_error("cannot read checkpoint shard");std::unique_ptr<FILE,decltype(&std::fclose)>guard(input,&std::fclose);
    Sha256 hash;std::vector<char>block(8U<<20);std::string carry;uint64_t rows=0;bool header=false;Formatter fmt;
    auto line=[&](std::string_view value){
        if(!header){if(value!="From,To,delay")throw std::runtime_error("checkpoint header mismatch");header=true;return;}
        if(rows>=record.rows)throw std::runtime_error("too many checkpoint rows");size_t comma=value.rfind(',');if(comma==std::string_view::npos)throw std::runtime_error("malformed checkpoint CSV");
        uint64_t label=number(value.substr(comma+1),true);if(label>=coordinate_data::SharedGraph::INF)throw std::runtime_error("invalid checkpoint delay");
        auto query=p.query_at(first_row+rows);char expected[128];char*end=fmt.pin(expected,query.from);*end++=',';end=fmt.pin(end,query.to);
        if(value.substr(0,comma)!=std::string_view(expected,size_t(end-expected)))throw std::runtime_error("checkpoint query/order differs from frozen plan");++rows;
    };
    for(;;){size_t n=std::fread(block.data(),1,block.size(),input);if(!n){if(std::ferror(input))throw std::runtime_error("checkpoint read failed");break;}hash.update(block.data(),n);const char*cursor=block.data(),*end=cursor+n;while(cursor<end){const char*nl=static_cast<const char*>(std::memchr(cursor,'\n',size_t(end-cursor)));if(!nl){carry.append(cursor,end);if(carry.size()>192)throw std::runtime_error("oversized checkpoint CSV row");break;}if(carry.empty())line(std::string_view(cursor,size_t(nl-cursor)));else{carry.append(cursor,nl);line(carry);carry.clear();}cursor=nl+1;}}
    if(!header||!carry.empty()||rows!=record.rows||hash.finish()!=record.sha)throw std::runtime_error("checkpoint rows/SHA256 mismatch");guard.reset();if(!f)commit_rename(part,final,false);std::cout<<"resume verified "<<filename(record.index)<<" rows="<<rows<<std::endl;
}
static unsigned worker_count(const Config&c){return unsigned(std::min<uint64_t>(c.threads,uint64_t(c.families)*c.sisters*c.source_ports));}
static void summary(const Config&c,const Plan&p,const Metadata&m,const State&s,double run_wall,double resume_cpu,double resume_wall){
    std::ostringstream o;o<<std::setprecision(15)<<"{\"schema\":1,\"exe_version\":"<<json_quote(VERSION)<<",\"label_type\":\"audited_graph_exact\",\"requested_rows\":"<<c.rows<<",\"rows\":"<<completed(s)<<",\"per_file\":"<<c.per_file<<",\"seed\":"<<c.seed<<",\"plan_sha256\":"<<json_quote(m.signature)<<",\"families\":"<<p.families.size()<<",\"coordinate_pairs\":"<<uint64_t(c.families)*c.sisters<<",\"source_ports\":"<<c.source_ports<<",\"target_ports\":"<<c.target_ports<<",\"sisters\":"<<c.sisters
      <<",\"engine_this_run\":\"field\",\"threads_this_run\":"<<c.threads<<",\"effective_workers\":"<<worker_count(c)<<",\"process_allocation_cap_bytes\":"<<c.memory<<",\"init_cpu_s\":"<<s.totals.init_cpu<<",\"init_wall_s\":"<<s.totals.init_wall<<",\"query_cpu_s\":"<<s.totals.query_cpu<<",\"query_wall_s\":"<<s.totals.query_wall<<",\"field_calls\":"<<s.totals.fields<<",\"expanded_states\":"<<s.totals.expanded<<",\"peak_process_rss_bytes_this_run\":"<<peak_rss()<<",\"run_wall_s\":"<<run_wall<<",\"resume_validation_cpu_s_this_run\":"<<resume_cpu<<",\"resume_validation_wall_s_this_run\":"<<resume_wall
      <<",\"accounting_scope\":\"checkpointed computations;prefetch and resumed recomputations included;work after last checkpoint may be lost on interruption\",\"files\":[";
    for(size_t i=0;i<s.files.size();++i){if(i)o<<',';const auto&f=s.files[i];o<<"{\"name\":"<<json_quote(filename(f.index))<<",\"rows\":"<<f.rows<<",\"sha256\":"<<json_quote(f.sha)<<'}';}o<<"]}\n";atomic_text(c.out/"summary.json",o.str());
}
int wmain(int argc,wchar_t**argv){try{
    auto started=Clock::now();double started_cpu=cpu();Config c=options(argc,argv);RAM_LIMIT=c.memory;
    Plan plan(c.families,c.seed,c.source_ports,c.target_ports,c.sisters);Metadata meta=metadata(plan);unsigned workers=worker_count(c);
    if(plan.rows!=c.rows)throw std::runtime_error("plan row count mismatch");
    if(c.plan){if(!c.export_plan.empty()){if(fs::exists(c.export_plan))throw std::runtime_error("plan export destination must not exist");fs::create_directories(c.export_plan);RunLock plan_lock(c.export_plan);for(const auto&v:meta.content)atomic_text(c.export_plan/v.first,v.second);}
        std::cout<<"{\"exe_version\":"<<json_quote(VERSION)<<",\"rows\":"<<c.rows<<",\"families\":"<<plan.families.size()<<",\"coordinate_pairs\":"<<uint64_t(c.families)*c.sisters<<",\"source_ports\":"<<c.source_ports<<",\"target_ports\":"<<c.target_ports<<",\"sisters\":"<<c.sisters<<",\"files\":"<<(c.rows-1)/c.per_file+1<<",\"per_file\":"<<c.per_file<<",\"threads\":"<<c.threads<<",\"effective_workers\":"<<workers<<",\"engine\":\"field\",\"memory_limit_bytes\":"<<c.memory<<",\"output\":"<<json_quote(c.out.generic_u8string())<<",\"seed\":"<<c.seed<<",\"plan_sha256\":"<<json_quote(meta.signature)<<",\"creates_output\":false,\"exports_metadata\":"<<(!c.export_plan.empty()?"true":"false")<<"}\n";return 0;}
    MemoryJob memory_job;fs::create_directories(c.out);RunLock lock(c.out);bool resumed=fs::exists(c.out/"state.txt");State state=resumed?load_state(c,meta):State{};check_directory(c,meta,state,resumed);
    if(!resumed)save_state(c,meta,state);ensure_metadata(c,meta);
    auto restore_start=Clock::now();double restore_cpu_start=cpu();uint64_t restored=0;for(const auto&f:state.files){restore_file(c,plan,f,restored);restored+=f.rows;}double resume_cpu=cpu()-restore_cpu_start,resume_wall=seconds(restore_start);
    std::shared_ptr<const coordinate_data::SharedGraph>graph;std::vector<std::unique_ptr<coordinate_data::FieldSolver>>fields;
    if(restored<c.rows){graph=std::make_shared<coordinate_data::SharedGraph>();uint64_t minimum=graph->bytes()+uint64_t(workers)*graph->state_count*sizeof(uint32_t)+(256ULL<<20);
        if(minimum>c.memory)throw std::runtime_error("worker minimum memory exceeds budget;adjust --threads or --memory-gb");for(unsigned i=0;i<workers;++i)fields.push_back(std::make_unique<coordinate_data::FieldSolver>(graph));}
    memory_guard();state.totals.init_cpu+=cpu()-started_cpu-resume_cpu;state.totals.init_wall+=seconds(started)-resume_wall;
    uint64_t cache_first=0,cache_end=0;std::vector<int>cache;
    auto fill_batch=[&](uint64_t row){
        size_t first=size_t(row/plan.family_width);uint64_t per_family=uint64_t(c.sisters)*c.source_ports;
        size_t count=std::min<size_t>(plan.families.size()-first,size_t((workers+per_family-1)/per_family));
        cache_first=uint64_t(first)*plan.family_width;cache_end=cache_first+uint64_t(count)*plan.family_width;cache.assign(size_t(cache_end-cache_first),-1);
        std::vector<uint64_t>expanded(workers),calls(workers);auto t=Clock::now();double tcpu=cpu();
        parallel_indices(uint64_t(count)*per_family,workers,[&](unsigned worker,size_t task){
            size_t family=first+task/size_t(per_family);size_t local=task%size_t(per_family),sister=local/c.source_ports,sp=local%c.source_ports;
            const auto&f=plan.families.at(family);const auto&g=f.placements.at(sister);std::vector<coordinate_data::Target>goals;goals.reserve(c.target_ports);for(auto p:f.target_ports)goals.push_back({int(g.target_site),int(p)});
            auto answers=fields[worker]->solve(int(g.source_site),int(f.source_ports.at(sp)),goals);expanded[worker]+=fields[worker]->expanded;++calls[worker];
            size_t offset=size_t((uint64_t(family-first)*c.sisters+sister)*plan.group_width+uint64_t(sp)*c.target_ports);
            for(size_t j=0;j<answers.size();++j){if(answers[j]<0)throw std::runtime_error("canonical query unexpectedly unreachable");cache.at(offset+j)=answers[j];}
        });
        state.totals.query_cpu+=cpu()-tcpu;state.totals.query_wall+=seconds(t);for(auto v:expanded)state.totals.expanded+=v;for(auto v:calls)state.totals.fields+=v;
        if(std::find(cache.begin(),cache.end(),-1)!=cache.end())throw std::runtime_error("incomplete mechanism batch");memory_guard();
        std::cout<<"families="<<first+1<<".."<<first+count<<'/'<<plan.families.size()<<" computed_rows="<<cache.size()<<" peak_rss_bytes="<<peak_rss()<<std::endl;
    };
    Formatter fmt;uint64_t row=restored;
    while(row<c.rows){uint64_t index=state.files.size()+1,wanted=std::min(c.per_file,c.rows-row);fs::path part=c.out/filename(index,true),final=c.out/filename(index);if(fs::exists(final))throw std::runtime_error("unrecorded final CSV exists");CsvWriter writer(part);
        for(uint64_t n=0;n<wanted;++n,++row){if(row<cache_first||row>=cache_end)fill_batch(row);writer.row(fmt,plan.query_at(row),cache.at(size_t(row-cache_first)));}
        auto h=writer.finish();state.files.push_back({index,wanted,h});save_state(c,meta,state);commit_rename(part,final,false);summary(c,plan,meta,state,seconds(started),resume_cpu,resume_wall);
        std::cout<<"committed "<<filename(index)<<" rows="<<wanted<<" sha256="<<h<<std::endl;
    }
    if(completed(state)!=c.rows)throw std::runtime_error("final row invariant");save_state(c,meta,state);summary(c,plan,meta,state,seconds(started),resume_cpu,resume_wall);
    std::ostringstream done;done<<"{\"status\":\"complete\",\"exe_version\":"<<json_quote(VERSION)<<",\"rows\":"<<c.rows<<",\"files\":"<<state.files.size()<<",\"plan_sha256\":"<<json_quote(meta.signature)<<"}\n";atomic_text(c.out/"done.json",done.str());return 0;
}catch(const std::exception&e){std::cerr<<"ERROR:"<<e.what()<<"\nExisting files and partial output retained;resume with matching settings.\n";return 1;}}
