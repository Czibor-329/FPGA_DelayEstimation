// Validate every output query and integer without inventing golden delays.
#include "score_rows.hpp"
#include <cstdint>
#include <fstream>
#include <iostream>
#include <limits>

static std::string_view trim(std::string_view s) {
    while(!s.empty() && (s.front()==' ' || s.front()=='\t'))s.remove_prefix(1);
    while(!s.empty() && (s.back()==' ' || s.back()=='\t' || s.back()=='\r'))s.remove_suffix(1);
    return s;
}
int main(int argc,char** argv) {
    try {
        if(argc!=3)throw std::runtime_error("usage: verify REQUEST PREDICTION");
        std::ifstream input(argv[1],std::ios::binary),output(argv[2],std::ios::binary);
        if(!input || !output)throw std::runtime_error("open CSV");
        output.seekg(-1,std::ios::end);
        if(output.get()!='\n')throw std::runtime_error("incomplete prediction final line");
        output.clear();output.seekg(0);
        ScoreRows requests(input,false),predictions(output,true);
        std::string_view q,p;
        if(!requests.next(q)||trim(q)!="From,To" || !predictions.next(p)||trim(p)!="From,To,delay")
            throw std::runtime_error("unexpected request/prediction header");
        uint64_t rows=0;
        while(requests.next(q)) {
            if(!predictions.next(p))throw std::runtime_error("missing prediction row");
            const auto qc=q.find(','),pc=p.find(','),last=p.rfind(',');
            if(qc==q.npos||pc==p.npos||pc==last||q.find(',',qc+1)!=q.npos||p.find(',',pc+1)!=last ||
                trim(q.substr(0,qc))!=trim(p.substr(0,pc)) || trim(q.substr(qc+1))!=trim(p.substr(pc+1,last-pc-1)))
                throw std::runtime_error("query fields/order differ at row "+std::to_string(rows+1));
            const auto number=trim(p.substr(last+1));
            if(number.empty())throw std::runtime_error("empty delay");
            uint64_t value=0;
            for(char c:number) {
                if(c<'0'||c>'9'||(value=value*10+unsigned(c-'0'))>uint64_t(std::numeric_limits<int32_t>::max()))
                    throw std::runtime_error("delay must be a nonnegative int32");
            }
            ++rows;
        }
        if(predictions.next(p)||!rows)throw std::runtime_error("extra output or empty dataset");
        std::cout<<"{\"rows\":"<<rows<<",\"sha256\":\""<<predictions.digest()
                 <<"\",\"all_query_fields_match\":true,\"all_delays_nonnegative_int32\":true}\n";
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
