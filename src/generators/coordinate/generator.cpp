#include "common.hpp"
#include "sampling_plan.hpp"
#include "field_solver.hpp"
#include <map>
using coordinate_data::Plan;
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
    fs::path out;uint64_t rows=1000000000ULL,per_file=10000000ULL,seed=2026110204000ULL,memory=20000000000ULL;
    unsigned threads=std::max(1U,std::thread::hardware_concurrency()),source_ports=200,target_ports=200,targets_per_source=25;
    std::string engine="field";bool plan=false,benchmark=false;
};
static uint64_t row_number(std::wstring value) {
    uint64_t multiplier=1;
    if(!value.empty()) {
        wchar_t c=value.back();
        if(c==L'K'||c==L'k')multiplier=1000ULL;
        else if(c==L'M'||c==L'm')multiplier=1000000ULL;
        else if(c==L'B'||c==L'b')multiplier=1000000000ULL;
        if(multiplier!=1)value.pop_back();
    }
    uint64_t n=number(ascii(value));
    if(n>(std::numeric_limits<uint64_t>::max)()/multiplier)throw std::runtime_error("row count overflows uint64");
    return n*multiplier;
}
static void help() {
    std::cout<<"RD_EDA coordinate-block exact generator "<<VERSION<<"\n"
      "Default1B:1000 source SRBs x25 target SRBs x200 source ports x200 target ports.\n"
      "Output:CURRENT_WORKING_DIRECTORY/out. Canonical208x288 roles; hierarchical diagnostic strata, not uniform full-query population.\n"
      "--rows N (alias --count N), optional K/M/B; --rows 2B uses2000 source SRBs.\n"
      "--source-ports 1..208 --target-ports 1..288 --targets-per-source 1..60199\n"
      "--threads N:positive platform unsigned, default hardware CPUs; no20worker limit.\n"
      "--memory-gb N:default20; --engine field|astar:defaultfield; --per-file N:default/max10M\n"
      "--out PATH --seed N --benchmark N --plan --resume --help\n"
      "--plan creates no files. Arbitrary rows use a partial final block, explicitly listed in metadata.\n"
      "Automatic resume validates frozen plan, metadata, complete CSV queries/rows/SHA256.\n"
      "Changing threads/engine/memory is allowed; seed/rows/block dimensions/per-file remain fixed.\n"
      "Labels:audited_graph_exact; old0.3B is not excluded. Full1B/2B generation time is not certified.\n";
}
static Config options(int argc,wchar_t**argv) {
    Config c;bool have_rows=false;uint64_t bench=0;
    auto positive_unsigned=[](const std::wstring&v){uint64_t n=number(ascii(v));if(n>(std::numeric_limits<unsigned>::max)())throw std::runtime_error("option exceeds platform unsigned range");return unsigned(n);};
    for(int i=1;i<argc;++i) {
        std::wstring a=argv[i];
        if(a==L"--help"||a==L"-h"){help();std::exit(0);}
        if(a==L"--plan"){c.plan=true;continue;}if(a==L"--resume")continue;
        if(i+1>=argc)throw std::runtime_error("missing option value");std::wstring v=argv[++i];
        if(a==L"--rows"||a==L"--count"){c.rows=row_number(v);have_rows=true;}
        else if(a==L"--benchmark"){bench=row_number(v);c.benchmark=true;}
        else if(a==L"--out"){if(v.empty())throw std::runtime_error("empty output path");c.out=v;}
        else if(a==L"--seed")c.seed=number(ascii(v));
        else if(a==L"--per-file")c.per_file=row_number(v);
        else if(a==L"--threads")c.threads=positive_unsigned(v);
        else if(a==L"--source-ports")c.source_ports=positive_unsigned(v);
        else if(a==L"--target-ports")c.target_ports=positive_unsigned(v);
        else if(a==L"--targets-per-source")c.targets_per_source=positive_unsigned(v);
        else if(a==L"--engine"){c.engine=ascii(v);if(c.engine!="field"&&c.engine!="astar")throw std::runtime_error("engine must be field or astar");}
        else if(a==L"--memory-gb"){uint64_t n=number(ascii(v));if(n>(std::numeric_limits<SIZE_T>::max)()/1000000000ULL)throw std::runtime_error("memory budget overflow");c.memory=n*1000000000ULL;}
        else throw std::runtime_error("unknown option:"+ascii(a));
    }
    if(c.benchmark){if(have_rows&&c.rows!=bench)throw std::runtime_error("--rows and --benchmark disagree");c.rows=bench;}
    if(c.per_file>10000000ULL)throw std::runtime_error("--per-file must not exceed10M");
    if(!c.source_ports||c.source_ports>208||!c.target_ports||c.target_ports>288||!c.targets_per_source||c.targets_per_source>60199)throw std::runtime_error("invalid port/block dimensions");
    if(c.out.empty())c.out=fs::current_path()/L"out";c.out=fs::absolute(c.out).lexically_normal();return c;
}
struct Metadata {std::map<std::string,std::string> content,sha;std::string signature;};
static Metadata metadata(const Plan&p) {
    Metadata result;std::ostringstream ports,sources,groups,sampling;
    ports<<"role,canonical_id,port_name\n";
    for(int port=0;port<arch::NP;++port){if(coredata::srcmap[port]>=0)ports<<"source,"<<coredata::srcmap[port]<<','<<arch::names[port]<<'\n';if(coredata::dstmap[port]>=0)ports<<"target,"<<coredata::dstmap[port]<<','<<arch::names[port]<<'\n';}
    sources<<"source_id,x,y,stratum,population,selected,source_port_ids\n";
    groups<<"group_id,source_id,target_x,target_y,stratum,population,selected,first_data_row,last_data_row,rows,target_port_ids\n";
    uint64_t group_id=0;
    for(size_t i=0;i<p.sources.size();++i) {
        const auto&s=p.sources[i];sources<<i<<','<<s.site%arch::W<<','<<s.site/arch::W<<','<<s.stratum<<','<<p.source_strata_population[s.stratum]<<','<<p.source_strata_selected[s.stratum]<<',';
        for(size_t k=0;k<s.source_ports.size();++k){if(k)sources<<';';sources<<coredata::srcmap[s.source_ports[k]];}sources<<'\n';
        for(const auto&g:s.groups) {
            groups<<group_id++<<','<<i<<','<<g.target_site%arch::W<<','<<g.target_site/arch::W<<','<<g.stratum<<','<<s.target_strata_population[g.stratum]<<','<<s.target_strata_selected[g.stratum]<<','<<g.start_row+1<<','<<g.start_row+g.rows<<','<<g.rows<<',';
            for(size_t k=0;k<g.target_ports.size();++k){if(k)groups<<';';groups<<coredata::dstmap[g.target_ports[k]];}groups<<'\n';
        }
    }
    sampling<<"{\"schema\":1,\"version\":"<<json_quote(VERSION)<<",\"architecture_sha256\":"<<json_quote(ARCH_SHA256)
      <<",\"rows\":"<<p.rows<<",\"seed\":"<<p.seed<<",\"source_ports\":"<<p.source_port_count<<",\"target_ports\":"<<p.target_port_count<<",\"targets_per_source\":"<<p.targets_per_source
      <<",\"sources\":"<<p.sources.size()<<",\"coordinate_pairs\":"<<p.total_groups
      <<",\"sampling\":\"coordinate strata balanced;random without replacement inside strata;ports independently uniform subsets\",\"row_order\":\"source,group,source_port,target_port;partial final rectangle is a prefix\",\"cross_dataset_exclusion\":false,\"strata_are_endpoint_geometry_not_proven_route_crossings\":true,\"source_strata\":[";
    auto sn=coordinate_data::source_stratum_names(),tn=coordinate_data::target_stratum_names();
    for(size_t i=0;i<sn.size();++i){if(i)sampling<<',';sampling<<"{\"id\":"<<i<<",\"name\":"<<json_quote(sn[i])<<",\"population\":"<<p.source_strata_population[i]<<",\"selected\":"<<p.source_strata_selected[i]<<'}';}
    sampling<<"],\"target_strata\":[";
    for(size_t i=0;i<tn.size();++i){if(i)sampling<<',';sampling<<"{\"id\":"<<i<<",\"name\":"<<json_quote(tn[i])<<",\"population_across_selected_sources\":"<<p.target_strata_population[i]<<",\"selected\":"<<p.target_strata_selected[i]<<'}';}
    sampling<<"],\"target_strata_by_source\":[";
    for(size_t i=0;i<p.sources.size();++i){if(i)sampling<<',';sampling<<"{\"source_id\":"<<i<<",\"population\":";json_array(sampling,p.sources[i].target_strata_population);sampling<<",\"selected\":";json_array(sampling,p.sources[i].target_strata_selected);sampling<<'}';}
    sampling<<']';
    result.content["ports.csv"]=ports.str();result.content["sources.csv"]=sources.str();result.content["groups.csv"]=groups.str();
    std::string sampling_base=sampling.str()+"}";Sha256 signature;
    for(const auto&item:result.content){signature.update(item.first.data(),item.first.size());auto h=digest(item.second);signature.update(h.data(),h.size());}
    auto h=digest(sampling_base);signature.update(h.data(),h.size());result.signature=signature.finish();
    result.content["sampling.json"]=sampling.str()+",\"plan_sha256\":"+json_quote(result.signature)+"}\n";
    for(const auto&item:result.content)result.sha[item.first]=digest(item.second);return result;
}
struct FileRecord{uint64_t index=0,rows=0;std::string sha;};
struct Totals{double init_cpu=0,init_wall=0,query_cpu=0,query_wall=0;uint64_t fields=0,astar_calls=0,expanded=0;};
struct State{std::vector<FileRecord>files;Totals totals;};
static uint64_t completed(const State&s){uint64_t n=0;for(const auto&f:s.files)n+=f.rows;return n;}
static void save_state(const Config&c,const Metadata&m,const State&s) {
    std::ostringstream o;o<<std::setprecision(17)<<"RD_EDA_COORDINATE_STATE 1\nversion "<<VERSION<<"\narchitecture "<<ARCH_SHA256<<"\nplan "<<m.signature<<"\nrows "<<c.rows<<"\nper_file "<<c.per_file<<"\nseed "<<c.seed<<"\nsource_ports "<<c.source_ports<<"\ntarget_ports "<<c.target_ports<<"\ntargets_per_source "<<c.targets_per_source<<"\ntotals "
      <<s.totals.init_cpu<<' '<<s.totals.init_wall<<' '<<s.totals.query_cpu<<' '<<s.totals.query_wall<<' '<<s.totals.fields<<' '<<s.totals.astar_calls<<' '<<s.totals.expanded<<"\nfiles "<<s.files.size()<<'\n';
    for(const auto&f:s.files)o<<"file "<<f.index<<' '<<f.rows<<' '<<f.sha<<'\n';o<<"end\n";atomic_text(c.out/"state.txt",o.str());
}
static State load_state(const Config&c,const Metadata&m) {
    std::ifstream in(c.out/"state.txt",std::ios::binary);if(!in)throw std::runtime_error("cannot read checkpoint");
    auto token=[&](){std::string s;if(!(in>>s))throw std::runtime_error("truncated checkpoint");return s;};
    auto expect=[&](const std::string&s){if(token()!=s)throw std::runtime_error("checkpoint configuration mismatch:"+s);};
    auto integer=[&](bool zero=true){return number(token(),zero);};
    auto real=[&](){std::string text=token();size_t n=0;double v=std::stod(text,&n);if(n!=text.size()||!std::isfinite(v)||v<0)throw std::runtime_error("invalid checkpoint timing");return v;};
    expect("RD_EDA_COORDINATE_STATE");expect("1");expect("version");expect(VERSION);expect("architecture");expect(ARCH_SHA256);expect("plan");expect(m.signature);
    expect("rows");if(integer(false)!=c.rows)throw std::runtime_error("checkpoint rows mismatch");expect("per_file");if(integer(false)!=c.per_file)throw std::runtime_error("checkpoint per-file mismatch");
    expect("seed");if(integer(false)!=c.seed)throw std::runtime_error("checkpoint seed mismatch");expect("source_ports");if(integer(false)!=c.source_ports)throw std::runtime_error("checkpoint source ports mismatch");
    expect("target_ports");if(integer(false)!=c.target_ports)throw std::runtime_error("checkpoint target ports mismatch");expect("targets_per_source");if(integer(false)!=c.targets_per_source)throw std::runtime_error("checkpoint target groups mismatch");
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
static void summary(const Config&c,const Plan&p,const Metadata&m,const State&s,double run_wall,double resume_cpu,double resume_wall) {
    std::ostringstream o;o<<std::setprecision(15)<<"{\"schema\":1,\"exe_version\":"<<json_quote(VERSION)<<",\"label_type\":\"audited_graph_exact\",\"requested_rows\":"<<c.rows<<",\"rows\":"<<completed(s)<<",\"per_file\":"<<c.per_file<<",\"seed\":"<<c.seed<<",\"plan_sha256\":"<<json_quote(m.signature)<<",\"sources\":"<<p.sources.size()<<",\"coordinate_pairs\":"<<p.total_groups<<",\"source_ports\":"<<c.source_ports<<",\"target_ports\":"<<c.target_ports<<",\"targets_per_source\":"<<c.targets_per_source
      <<",\"engine_this_run\":"<<json_quote(c.engine)<<",\"threads_this_run\":"<<c.threads<<",\"effective_workers\":"<<std::min(c.threads,c.source_ports)<<",\"process_allocation_cap_bytes\":"<<c.memory<<",\"init_cpu_s\":"<<s.totals.init_cpu<<",\"init_wall_s\":"<<s.totals.init_wall<<",\"query_cpu_s\":"<<s.totals.query_cpu<<",\"query_wall_s\":"<<s.totals.query_wall<<",\"field_calls\":"<<s.totals.fields<<",\"astar_calls\":"<<s.totals.astar_calls<<",\"expanded_states\":"<<s.totals.expanded<<",\"peak_process_rss_bytes_this_run\":"<<peak_rss()<<",\"run_wall_s\":"<<run_wall<<",\"resume_validation_cpu_s_this_run\":"<<resume_cpu<<",\"resume_validation_wall_s_this_run\":"<<resume_wall<<",\"accounting_scope\":\"checkpointed computations;interrupted uncommitted file work not accumulated;source cache may precompute later files\",\"files\":[";
    for(size_t i=0;i<s.files.size();++i){if(i)o<<',';const auto&f=s.files[i];o<<"{\"name\":"<<json_quote(filename(f.index))<<",\"rows\":"<<f.rows<<",\"sha256\":"<<json_quote(f.sha)<<'}';}o<<"]}\n";atomic_text(c.out/"summary.json",o.str());
}
int wmain(int argc,wchar_t**argv){try{
    auto started=Clock::now();double started_cpu=cpu();Config c=options(argc,argv);RAM_LIMIT=c.memory;
    Plan plan(c.rows,c.seed,c.targets_per_source,c.source_ports,c.target_ports);Metadata meta=metadata(plan);
    unsigned workers=std::min(c.threads,c.source_ports);
    if(c.plan){std::cout<<"{\"exe_version\":"<<json_quote(VERSION)<<",\"rows\":"<<c.rows<<",\"sources\":"<<plan.sources.size()<<",\"coordinate_pairs\":"<<plan.total_groups<<",\"source_ports\":"<<c.source_ports<<",\"target_ports\":"<<c.target_ports<<",\"targets_per_source\":"<<c.targets_per_source<<",\"files\":"<<(c.rows-1)/c.per_file+1<<",\"per_file\":"<<c.per_file<<",\"threads\":"<<c.threads<<",\"effective_workers\":"<<workers<<",\"engine\":"<<json_quote(c.engine)<<",\"memory_limit_bytes\":"<<c.memory<<",\"output\":"<<json_quote(c.out.generic_u8string())<<",\"seed\":"<<c.seed<<",\"last_group_rows\":"<<plan.sources.back().groups.back().rows<<",\"plan_sha256\":"<<json_quote(meta.signature)<<",\"creates_output\":false}\n";return 0;}
    MemoryJob memory_job;fs::create_directories(c.out);RunLock lock(c.out);bool resumed=fs::exists(c.out/"state.txt");State state=resumed?load_state(c,meta):State{};check_directory(c,meta,state,resumed);
    if(!resumed)save_state(c,meta,state);ensure_metadata(c,meta);
    auto restore_start=Clock::now();double restore_cpu_start=cpu();uint64_t restored=0;for(const auto&record:state.files){restore_file(c,plan,record,restored);restored+=record.rows;}double resume_cpu=cpu()-restore_cpu_start,resume_wall=seconds(restore_start);
    std::shared_ptr<const coordinate_data::SharedGraph>graph;std::vector<std::unique_ptr<coordinate_data::FieldSolver>>field;
    std::vector<std::unique_ptr<FastExact>>astar;
    if(restored<c.rows) {
        if(c.engine=="field") {
            graph=std::make_shared<coordinate_data::SharedGraph>();
            uint64_t minimum=graph->bytes()+uint64_t(workers)*graph->state_count*sizeof(uint32_t)+(256ULL<<20);
            if(minimum>c.memory)throw std::runtime_error("worker minimum memory exceeds budget;adjust --threads or --memory-gb");
            for(unsigned i=0;i<workers;++i)field.push_back(std::make_unique<coordinate_data::FieldSolver>(graph));
        } else {
            auto torus=std::make_shared<PhysicalTorus>();astar.push_back(std::make_unique<FastExact>(torus));std::vector<int>targets;for(int p=0;p<arch::NP;++p)if(coredata::dstmap[p]>=0)targets.push_back(p);
            uint64_t minimum=uint64_t(workers)*astar[0]->scratch_bytes()+uint64_t(targets.size())*PhysicalTorus::TS*16+(256ULL<<20);if(minimum>c.memory)throw std::runtime_error("Astar minimum memory exceeds budget");
            parallel_indices(targets.size(),workers,[&](unsigned,size_t i){torus->lower_for(targets[i]);});for(unsigned i=1;i<workers;++i)astar.push_back(std::make_unique<FastExact>(torus));
        }
    }
    memory_guard();state.totals.init_cpu+=cpu()-started_cpu-resume_cpu;state.totals.init_wall+=seconds(started)-resume_wall;
    size_t cached_source=(std::numeric_limits<size_t>::max)();std::vector<int>cached;uint64_t cache_first=0;
    auto fill_source=[&](size_t source_index){
        const auto&source=plan.sources.at(source_index);cache_first=source.groups.front().start_row;uint64_t count=0;for(const auto&g:source.groups)count+=g.rows;cached.assign(size_t(count),-1);
        std::vector<uint64_t>expanded(workers),calls(workers);auto query_start=Clock::now();double query_cpu=cpu();
        parallel_indices(source.source_ports.size(),workers,[&](unsigned worker,size_t sp){
            std::vector<coordinate_data::Target>goals;std::vector<size_t>positions;
            for(const auto&g:source.groups) {
                uint64_t offset=uint64_t(sp)*c.target_ports;if(offset>=g.rows)continue;size_t n=size_t(std::min<uint64_t>(c.target_ports,g.rows-offset));
                for(size_t tp=0;tp<n;++tp){goals.push_back({int(g.target_site),int(g.target_ports[tp])});positions.push_back(size_t(g.start_row-cache_first+offset+tp));}
            }
            if(goals.empty())return;
            if(c.engine=="field") {
                auto answers=field[worker]->solve(int(source.site),int(source.source_ports[sp]),goals);expanded[worker]+=field[worker]->expanded;++calls[worker];
                for(size_t i=0;i<answers.size();++i){if(answers[i]<0)throw std::runtime_error("canonical query unexpectedly unreachable");cached[positions[i]]=answers[i];}
            } else {
                auto from=coordinate_data::endpoint(source.site,source.source_ports[sp]);
                for(size_t i=0;i<goals.size();++i){auto g=goals[i];int answer=astar[worker]->solve(from,{g.site%arch::W,g.site/arch::W,g.port});if(answer<0)throw std::runtime_error("canonical query unexpectedly unreachable");cached[positions[i]]=answer;expanded[worker]+=astar[worker]->expanded;++calls[worker];}
            }
        });
        state.totals.query_cpu+=cpu()-query_cpu;state.totals.query_wall+=seconds(query_start);for(auto v:expanded)state.totals.expanded+=v;for(auto v:calls){if(c.engine=="field")state.totals.fields+=v;else state.totals.astar_calls+=v;}
        if(std::find(cached.begin(),cached.end(),-1)!=cached.end())throw std::runtime_error("incomplete source rectangle");cached_source=source_index;memory_guard();
        std::cout<<"source="<<source_index+1<<'/'<<plan.sources.size()<<" computed_rows="<<count<<" peak_rss_bytes="<<peak_rss()<<std::endl;
    };
    Formatter fmt;uint64_t row=restored;
    while(row<c.rows) {
        uint64_t index=state.files.size()+1,wanted=std::min(c.per_file,c.rows-row);fs::path part=c.out/filename(index,true),final=c.out/filename(index);if(fs::exists(final))throw std::runtime_error("unrecorded final CSV exists");CsvWriter writer(part);
        for(uint64_t n=0;n<wanted;++n,++row){size_t source_index=size_t((row/plan.group_width)/c.targets_per_source);if(source_index!=cached_source)fill_source(source_index);writer.row(fmt,plan.query_at(row),cached.at(size_t(row-cache_first)));}
        std::string hash=writer.finish();state.files.push_back({index,wanted,hash});save_state(c,meta,state);commit_rename(part,final,false);summary(c,plan,meta,state,seconds(started),resume_cpu,resume_wall);
        std::cout<<"committed "<<filename(index)<<" rows="<<wanted<<" sha256="<<hash<<std::endl;
    }
    if(completed(state)!=c.rows)throw std::runtime_error("final row invariant failed");save_state(c,meta,state);summary(c,plan,meta,state,seconds(started),resume_cpu,resume_wall);
    std::ostringstream done;done<<"{\"status\":\"complete\",\"exe_version\":"<<json_quote(VERSION)<<",\"rows\":"<<c.rows<<",\"files\":"<<state.files.size()<<",\"plan_sha256\":"<<json_quote(meta.signature)<<"}\n";atomic_text(c.out/"done.json",done.str());return 0;
}catch(const std::exception&e){std::cerr<<"ERROR:"<<e.what()<<"\nExisting files and partial output retained;resume with matching sampling settings.\n";return 1;}}
