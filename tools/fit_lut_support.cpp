// Offline fixed-key calibration. No estimator, routing, feature creation or search.
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace {
constexpr int KEYS=72576, LOW=-32, HIGH=64, CHOICES=HIGH-LOW+1, MIN_SUPPORT=128;
constexpr size_t BUFFER=1u<<20;
void require(bool value,const std::string& why){if(!value)throw std::runtime_error(why);}
// Literal checks in the 97-candidate hot loop must not allocate a std::string.
void require(bool value,const char* why){if(!value)throw std::runtime_error(why);}
struct Record {uint32_t key;int32_t plus_median,prediction;uint32_t flags;uint16_t raw[6];};
static_assert(sizeof(Record)==28,"Compact v2 layout");
struct FileInput {
    std::vector<char> buffer=std::vector<char>(BUFFER);
    std::ifstream file;
    explicit FileInput(const std::string& path,bool binary=false){
        file.rdbuf()->pubsetbuf(buffer.data(),buffer.size());
        file.open(path,binary?std::ios::in|std::ios::binary:std::ios::in);
        require(bool(file),"Cannot open input: "+path);
    }
};
void trim_cr(std::string& line){if(!line.empty()&&line.back()=='\r')line.pop_back();}
int integer(std::string_view text,int maximum=std::numeric_limits<int>::max()){
    int value=-1;auto parsed=std::from_chars(text.data(),text.data()+text.size(),value);
    require(parsed.ec==std::errc()&&parsed.ptr==text.data()+text.size()&&value>=0&&value<=maximum,"Invalid nonnegative integer");
    return value;
}
std::vector<std::string> fields(const std::string& line){
    std::vector<std::string> out;size_t start=0;
    do{size_t end=line.find('\t',start);out.push_back(line.substr(start,end-start));if(end==std::string::npos)break;start=end+1;}while(true);
    return out;
}
struct Dataset{bool fit;std::string name,golden,predicted,compact;uint64_t rows;};
std::vector<Dataset> config(const std::string& path){
    FileInput f(path);std::string line;require(bool(std::getline(f.file,line)),"Empty config");trim_cr(line);
    require(line=="role\tname\trows\tgolden\tpredicted\tcompact","Config header");
    std::vector<Dataset> result;std::unordered_map<std::string,bool> names;
    while(std::getline(f.file,line)){
        trim_cr(line);auto v=fields(line);require(v.size()==6&&(v[0]=="fit"||v[0]=="eval"),"Invalid config row");
        require(!v[1].empty()&&v[1].find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_")==std::string::npos,"Unsafe dataset name");
        require(names.emplace(v[1],true).second,"Duplicate dataset name");
        uint64_t count=0;auto p=std::from_chars(v[2].data(),v[2].data()+v[2].size(),count);
        require(p.ec==std::errc()&&p.ptr==v[2].data()+v[2].size()&&count>0,"Invalid row count");
        result.push_back({v[0]=="fit",v[1],v[3],v[4],v[5],count});
    }
    require(f.file.eof()&&!result.empty(),"Config read failed");return result;
}
struct Names {
    std::vector<std::string> values;
    std::unordered_map<std::string_view,uint16_t> ids;
    explicit Names(const std::string& path){
        FileInput f(path);std::string line;while(std::getline(f.file,line)){trim_cr(line);values.push_back(line);}
        require(f.file.eof()&&values.size()==496,"Raw port-name contract");
        for(size_t i=0;i<values.size();++i)require(ids.emplace(values[i],uint16_t(i)).second,"Duplicate raw port name");
    }
    std::array<uint16_t,3> pin(std::string_view text)const{
        require(text.substr(0,4)=="SRB_","Invalid query prefix");
        auto underscore=text.find('_',4),slash=text.find('/',underscore==std::string_view::npos?0:underscore+1);
        require(underscore!=std::string_view::npos&&slash!=std::string_view::npos,"Invalid query coordinates");
        int x=integer(text.substr(4,underscore-4),65535),y=integer(text.substr(underscore+1,slash-underscore-1),65535);
        auto p=ids.find(text.substr(slash+1));require(p!=ids.end(),"Unknown raw port name");
        return {uint16_t(x),uint16_t(y),p->second};
    }
};
struct Joined {Record record;int gold;int64_t raw,delta;bool active,train;};
template<class Consumer>
void rows(const Dataset& d,const Names& names,const std::vector<int8_t>& old,Consumer consume){
    FileInput golden(d.golden),predicted(d.predicted),compact(d.compact,true);
    std::string g,p;require(bool(std::getline(golden.file,g))&&bool(std::getline(predicted.file,p)),"Missing CSV header");
    trim_cr(g);trim_cr(p);require(g=="From,To,delay"&&p==g,"CSV header mismatch");
    char header[16];compact.file.read(header,sizeof(header));uint32_t layout[2];std::memcpy(layout,header+8,8);
    require(compact.file.gcount()==16&&std::memcmp(header,"RDLUTC02",8)==0&&layout[0]==7&&layout[1]==4,"Require 28-byte compact v2 records");
    uint64_t count=0;
    while(std::getline(golden.file,g)){
        require(++count<=d.rows,"Extra golden row");
        try{
            require(bool(std::getline(predicted.file,p)),"Missing predicted row");trim_cr(g);trim_cr(p);
            size_t a=g.find(','),b=g.rfind(','),pb=p.rfind(',');
            require(a!=std::string::npos&&a>0&&b>a+1&&g.find(',',a+1)==b&&pb==b&&g.compare(0,b,p,0,pb)==0,"From/To/order mismatch");
            int gold=integer(std::string_view(g).substr(b+1)),value=integer(std::string_view(p).substr(pb+1));
            Record r{};compact.file.read(reinterpret_cast<char*>(&r),sizeof(r));require(compact.file.gcount()==sizeof(r),"Missing/truncated compact row");
            require(r.key<KEYS&&(r.flags&~7u)==0&&r.prediction==value,"Compact key/flags/prediction mismatch");
            auto source=names.pin(std::string_view(g).substr(0,a)),target=names.pin(std::string_view(g).substr(a+1,b-a-1));
            require(std::equal(source.begin(),source.end(),r.raw)&&std::equal(target.begin(),target.end(),r.raw+3),"Compact raw From/To/order mismatch");
            bool active=(r.flags&1)&&!(r.flags&2),train=r.flags&4;
            int64_t raw=int64_t(r.plus_median)+old[r.key],delta=int64_t(value)-std::max<int64_t>(0,raw);
            if(active)require(delta>=0&&delta<=std::numeric_limits<int>::max(),"Frozen envelope delta is negative/out of range");
            consume(Joined{r,gold,raw,delta,active,train});
        }catch(const std::exception& e){throw std::runtime_error(d.name+" row "+std::to_string(count)+": "+e.what());}
    }
    require(golden.file.eof()&&count==d.rows,"Golden row count/read error");
    require(!std::getline(predicted.file,p)&&predicted.file.eof(),"Extra predicted row/read error");
    char extra;require(!compact.file.read(&extra,1)&&compact.file.eof()&&compact.file.gcount()==0,"Extra compact row/read error");
}
int prediction(const Joined& r,int offset){
    if(!r.active)return r.record.prediction;
    int64_t value=std::max<int64_t>(0,r.raw+offset)+r.delta;
    require(value>=0&&value<=std::numeric_limits<int>::max(),"Candidate prediction overflow");return int(value);
}
double points(int gold,int value){return gold?1-std::tanh(4*std::abs(double(value)-gold)/gold):(value==0?1:0);}
struct Stats {
    uint64_t rows=0,exact=0,under=0,over=0;long double score=0,absolute=0,signed_error=0;
    void add(int y,int p,double pts){++rows;exact+=p==y;under+=p<y;over+=p>y;score+=pts;absolute+=std::abs(int64_t(p)-y);signed_error+=int64_t(p)-y;}
    void print(std::ostream& o)const{o<<"{\"rows\":"<<rows<<",\"score_sum\":"<<score<<",\"accuracy\":"<<(rows?100*score/rows:0)<<",\"mae\":"<<(rows?absolute/rows:0)<<",\"mean_signed_error\":"<<(rows?signed_error/rows:0)<<",\"exact\":"<<exact<<",\"under\":"<<under<<",\"over\":"<<over<<'}';}
};
struct Comparison {
    Stats old,current;uint64_t eligible=0,improved=0,harmed=0,equal=0,score_improved=0,score_harmed=0,score_equal=0,exact_harmed=0,new_over=0,lowered=0,raised=0,unchanged=0;long double score_delta=0;
    void add(const Joined& r,int value){
        int previous=r.record.prediction;double a=points(r.gold,previous),b=points(r.gold,value);
        int64_t ea=std::abs(int64_t(previous)-r.gold),eb=std::abs(int64_t(value)-r.gold);
        old.add(r.gold,previous,a);current.add(r.gold,value,b);eligible+=r.active;
        improved+=eb<ea;harmed+=eb>ea;equal+=eb==ea;score_improved+=b>a;score_harmed+=b<a;score_equal+=b==a;
        exact_harmed+=previous==r.gold&&value!=r.gold;new_over+=previous<=r.gold&&value>r.gold;
        lowered+=value<previous;raised+=value>previous;unchanged+=value==previous;score_delta+=b-a;
    }
    void print(std::ostream& o)const{
        o<<"{\"rows\":"<<old.rows<<",\"eligible_rows\":"<<eligible<<",\"reference\":";old.print(o);o<<",\"candidate\":";current.print(o);
        o<<",\"improved_absolute_error\":"<<improved<<",\"harmed_absolute_error\":"<<harmed<<",\"equal_absolute_error\":"<<equal<<",\"official_score_improved\":"<<score_improved<<",\"official_score_harmed\":"<<score_harmed<<",\"official_score_equal\":"<<score_equal<<",\"original_exact_harmed\":"<<exact_harmed<<",\"new_overestimate\":"<<new_over<<",\"prediction_lowered\":"<<lowered<<",\"prediction_raised\":"<<raised<<",\"prediction_unchanged\":"<<unchanged<<",\"score_delta_sum\":"<<score_delta<<",\"accuracy_delta\":"<<(old.rows?100*score_delta/old.rows:0)<<'}';
    }
};
struct Splits {
    std::array<Comparison,3> values;
    void add(const Joined& r,int value){values[0].add(r,value);values[r.train?1:2].add(r,value);}
    void print(std::ostream& o)const{o<<"{\"all\":";values[0].print(o);o<<",\"train\":";values[1].print(o);o<<",\"holdout\":";values[2].print(o);o<<'}';}
};
std::ofstream output(const std::filesystem::path& path,bool binary=false){
    require(!std::filesystem::exists(path),"Refusing existing output: "+path.string());
    std::ofstream f(path,binary?std::ios::out|std::ios::binary:std::ios::out);require(bool(f),"Cannot write output");f<<std::setprecision(20);return f;
}
}
int main(int argc,char**argv){try{
    require(argc==5,"usage: fit_lut_support config.tsv old-table.i8 raw-names.txt output-dir");
    uint32_t endian=1;require(*reinterpret_cast<uint8_t*>(&endian)==1,"Little-endian platform required");
    auto datasets=config(argv[1]);Names names(argv[3]);std::filesystem::path out=argv[4];require(std::filesystem::is_directory(out),"Output directory missing");
    std::vector<int8_t> old(KEYS);{FileInput f(argv[2],true);f.file.read(reinterpret_cast<char*>(old.data()),old.size());require(f.file.gcount()==KEYS,"Old table size");char x;require(!f.file.read(&x,1)&&f.file.eof(),"Old table trailing bytes");}
    std::vector<double> scores(size_t(KEYS)*CHOICES,0);std::vector<uint64_t> support(KEYS,0);uint64_t fit_rows=0;
    for(const auto& d:datasets)if(d.fit){
        rows(d,names,old,[&](const Joined&r){if(!r.active||!r.train)return;++support[r.record.key];auto* sum=&scores[size_t(r.record.key)*CHOICES];for(int off=LOW;off<=HIGH;++off)sum[off-LOW]+=points(r.gold,prediction(r,off));});
        fit_rows+=d.rows;std::cout<<"{\"stage\":\"train\",\"dataset\":\""<<d.name<<"\",\"rows\":"<<d.rows<<"}"<<std::endl;
    }
    require(fit_rows>0,"No fitting dataset");
    std::vector<int> order;for(int i=LOW;i<=HIGH;++i)order.push_back(i);std::sort(order.begin(),order.end(),[](int a,int b){return std::abs(a)!=std::abs(b)?std::abs(a)<std::abs(b):a<b;});
    std::vector<int8_t> offsets(KEYS,0),fitted(old);size_t nonzero=0,supported=0;
    auto table=output(out/"table.csv");table<<"key,old_leaf,train_support,offset,fitted_leaf,baseline_train_score_sum,selected_train_score_sum\n";
    for(int k=0;k<KEYS;++k){const auto* sum=&scores[size_t(k)*CHOICES];double best=sum[-LOW];int chosen=0;
        if(support[k]>=MIN_SUPPORT){++supported;for(int off:order)if(sum[off-LOW]>best){best=sum[off-LOW];chosen=off;}}
        int value=int(old[k])+chosen;require(value>=-128&&value<=127,"Fitted leaf cannot fit int8");offsets[k]=int8_t(chosen);fitted[k]=int8_t(value);nonzero+=chosen!=0;
        table<<k<<','<<int(old[k])<<','<<support[k]<<','<<chosen<<','<<value<<','<<sum[-LOW]<<','<<best<<'\n';
    }table.close();require(bool(table),"Table write failed");
    for(auto pair:{std::pair<const char*,const std::vector<int8_t>*>{"offsets.i8",&offsets},{"fitted_lut.i8",&fitted}}){auto f=output(out/pair.first,true);f.write(reinterpret_cast<const char*>(pair.second->data()),pair.second->size());f.close();require(bool(f),"Binary table write failed");}
    scores.clear();scores.shrink_to_fit();
    auto report=output(out/"results.json");report<<"{\"status\":\"passed\",\"key_count\":"<<KEYS<<",\"minimum_support\":"<<MIN_SUPPORT<<",\"offset_range\":[-32,64],\"supported_keys\":"<<supported<<",\"nonzero_keys\":"<<nonzero<<",\"objective_accumulator_bytes\":"<<size_t(KEYS)*CHOICES*sizeof(double)<<",\"datasets\":{";
    Splits fit_total;bool comma=false;
    for(const auto& d:datasets){Splits result;rows(d,names,old,[&](const Joined&r){int value=prediction(r,offsets[r.record.key]);result.add(r,value);if(d.fit)fit_total.add(r,value);});
        if(comma)report<<',';comma=true;report<<'"'<<d.name<<"\":";result.print(report);
        std::cout<<"{\"stage\":\"evaluate\",\"dataset\":\""<<d.name<<"\",\"rows\":"<<d.rows<<"}"<<std::endl;
    }
    report<<"},\"fit_population\":";fit_total.print(report);report<<"}\n";report.close();require(bool(report),"Results write failed");
    std::cout<<"{\"status\":\"passed\",\"nonzero_keys\":"<<nonzero<<",\"supported_keys\":"<<supported<<"}"<<std::endl;
    return 0;
}catch(const std::exception&e){std::cerr<<e.what()<<'\n';return 1;}}
