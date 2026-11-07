// Baseline header is a separate byte-for-byte committed snapshot supplied by
// the audit builder. Compare every query and original text, across remaps.
#define csv_io baseline_csv_io
#include "csv_baseline.hpp"
#undef csv_io
#define CSV_IO_WINDOW_MMAP
#include "../src/runtime/csv_io_packed_query.hpp"
#include <fstream>
#include <iostream>
#include <array>
#include <string>

void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
int main(int argc,char**argv){try{
    require(argc==3 && std::string(argv[1])=="-in","input fixture directory required");
    const std::string dir=argv[2];
    const int names=0;csv_io::PortMap ports(names);baseline_csv_io::PortMap base_ports(names);
    uint64_t checked=0,files=0,calls=0;
    for(const char* name:{"normal.csv","edge.csv","page_end.csv","no_newline.csv","small.csv","header_only.csv"}){
        const std::string path=dir+"/"+name;
        for(size_t bytes:{size_t(128),size_t(4096),size_t(8<<20)})for(int mode=0;mode<4;++mode){
            if(std::string(name)=="normal.csv" && bytes!=(8u<<20))continue;
            baseline_csv_io::Reader original(path.c_str(),bytes);csv_io::Reader mapped(path.c_str(),bytes);
            std::array<baseline_csv_io::Row,256>a;std::array<csv_io::Row,256>b;
            // Mapping windows may stop batches at a different byte boundary.
            // Compare the stream using independent cursors, preserving row
            // pointers until each side is ready for its next batch.
            size_t na=0,nb=0,ia=0,ib=0;
            auto next_original=[&](){
                ++calls;
                if(mode==0)return original.next_batch_fast(a.data(),a.size(),base_ports);
                if(mode==1)return original.next_batch(a.data(),a.size(),base_ports);
                if(mode==2)return size_t(original.next(a[0],base_ports));
                return size_t(original.next_fast(a[0],base_ports));
            };
            auto next_mapped=[&](){
                if(mode==0)return mapped.next_batch_fast(b.data(),b.size(),ports);
                if(mode==1)return mapped.next_batch(b.data(),b.size(),ports);
                if(mode==2)return size_t(mapped.next(b[0],ports));
                return size_t(mapped.next_fast(b[0],ports));
            };
            for(;;){
                if(ia==na){na=next_original();ia=0;}
                if(ib==nb){nb=next_mapped();ib=0;}
                require(bool(na)==bool(nb),"different row count");if(!na)break;
                const auto& x=a[ia++];const auto& y=b[ib++];
                require(x.query.x1==y.query.x1 && x.query.y1==y.query.y1 && x.query.portid1==y.query.portid1 &&
                        x.query.x2==y.query.x2 && x.query.y2==y.query.y2 && x.query.portid2==y.query.portid2,"query differs");
                require(x.text_size==y.text_size && std::memcmp(x.text,y.text,x.text_size)==0,"original text differs");
                ++checked;
            }
            ++files;
        }
    }
    // Valid pin fields with a deliberately oversized third column: same row
    // length rejection, including remapping after a partial row.
    for(const char* name:{"long.csv","long_after_row.csv","capacity_no_lf.csv","capacity_after_row_no_lf.csv"}){
        bool old_error=false,new_error=false;const std::string path=dir+"/"+name;
        try{baseline_csv_io::Reader r(path.c_str(),128);baseline_csv_io::Row row;while(r.next(row,base_ports)){};}catch(const std::runtime_error&){old_error=true;}
        try{csv_io::Reader r(path.c_str(),128);csv_io::Row row;while(r.next(row,ports)){};}catch(const std::runtime_error&){new_error=true;}
        require(old_error&&new_error,"oversized row accepted");
    }
    for(bool mapped:{false,true}){
        int descriptors[2];require(pipe(descriptors)==0,"pipe creation failed");
        const std::string pair="SRB_10_20/ZSEA[0],SRB_40_20/ISEA[0]";
        const std::string data="From,To\n"+pair+"\n";
        require(write(descriptors[1],data.data(),data.size())==ssize_t(data.size()),"pipe fixture write");
        close(descriptors[1]);
        const std::string path="/proc/self/fd/"+std::to_string(descriptors[0]);
        if(mapped){
            csv_io::Reader r(path.c_str(),128);csv_io::Row row;
            require(r.next(row,ports) && row.query.x1==10 && row.query.x2==40 &&
                    std::string(row.text,row.text_size)==pair,"mapped nonregular fallback");
            require(!r.next(row,ports),"mapped pipe extra row");
        }else{
            baseline_csv_io::Reader r(path.c_str(),128);baseline_csv_io::Row row;
            require(r.next(row,base_ports) && row.query.x1==10 && row.query.x2==40 &&
                    std::string(row.text,row.text_size)==pair,"baseline pipe");
            require(!r.next(row,base_ports),"baseline pipe extra row");
        }
        close(descriptors[0]);
    }
    std::cout<<"{\"status\":\"passed\",\"configurations\":"<<files<<",\"rows_compared\":"<<checked
             <<",\"baseline_calls\":"<<calls<<",\"oversize_cases\":4,\"pipe_cases\":2}"<<std::endl;
}catch(const std::exception&e){std::cerr<<e.what()<<std::endl;return 1;}}
