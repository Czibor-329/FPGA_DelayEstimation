#include "../src/architecture/arch_data.hpp"
#include "../src/runtime/csv_io_packed_query.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>

namespace {
struct Expected { csv_io::Query query; std::string text; };
struct Fixture { std::string data; std::vector<Expected> rows; };
std::string pin(int x,int y,int port) {
    return "SRB_"+std::to_string(x)+"_"+std::to_string(y)+"/"+arch::names[port];
}
Fixture fixture(size_t count,int mode) {
    Fixture out;
    const bool crlf=mode==1 || mode==4 || mode==8;
    const bool third=(mode>=2 && mode<=4) || mode==7 || mode==8;
    out.data=third ? "From,To,delay" : "From,To";
    out.data+=crlf ? "\r\n" : "\n";
    for(size_t i=0;i<count;++i) {
        const int x1=(i*37)%120,y1=(i*53)%550,x2=(i*71+9)%120,y2=(i*97+19)%550;
        const int p1=i%arch::NP,p2=(i*29+17)%arch::NP;
        Expected e{{uint16_t(x1),uint16_t(y1),uint16_t(p1),uint16_t(x2),uint16_t(y2),uint16_t(p2)},
                   pin(x1,y1,p1)+","+pin(x2,y2,p2)};
        if(mode==5) e.text=" \t"+pin(x1,y1,p1)+" \t, \t"+pin(x2,y2,p2);
        out.data+=e.text;
        if(third) {
            out.data+=","+std::to_string((i*7919)%20000);
            if(mode==3) out.data+=std::string(91,' '); // newline beyond the 64-byte window
        }
        if(mode==5) out.data+=" \t";
        if(!(mode>=6 && i+1==count)) out.data+=crlf ? "\r\n" : "\n";
        out.rows.push_back(std::move(e));
    }
    return out;
}
void write_file(const std::filesystem::path& path,const std::string& bytes) {
    std::ofstream file(path,std::ios::binary);file.write(bytes.data(),bytes.size());
    if(!file)throw std::runtime_error("fixture write");
}
bool same(const csv_io::Query& a,const csv_io::Query& b) {
    return a.x1==b.x1&&a.y1==b.y1&&a.portid1==b.portid1&&a.x2==b.x2&&a.y2==b.y2&&a.portid2==b.portid2;
}
void check(const Fixture& fixture,const std::filesystem::path& input,const std::filesystem::path& output,
           size_t buffer,size_t capacity,const csv_io::PortMap& ports) {
    std::string expected="From,To,delay\n";
    for(size_t i=0;i<fixture.rows.size();++i)
        expected+=fixture.rows[i].text+","+std::to_string((i*7919)%20000)+"\n";
    {
        csv_io::Reader reader(input.c_str(),buffer);
        csv_io::Writer writer(output.c_str(),4096);
        std::vector<csv_io::Row> rows(capacity);
        size_t offset=0,n;
#ifdef RING_CSV_NORMALIZE_LAYOUT
        csv_io::NormalizeLayout layout;
        while((n=reader.next_batch_layout(rows.data(),capacity,ports,layout))) {
#else
        while((n=reader.next_batch_fast(rows.data(),capacity,ports))) {
#endif
            if(n>capacity || offset+n>fixture.rows.size())throw std::runtime_error("row count");
            // Validate the whole batch after next_batch returns: a refill inside
            // the batch would invalidate earlier text pointers and fail here.
            for(size_t i=0;i<n;++i) {
                const auto& want=fixture.rows[offset+i];
#ifdef RING_CSV_NORMALIZE_LAYOUT
                // Decode each public word independently of layout.query() and
                // the parser. A lane swap or a high/low half swap must surface
                // even when the original From,To CSV text is still correct.
                const uint32_t xy1=layout.xy1[i], px=layout.px[i], yp=layout.yp[i];
                const csv_io::Query actual{
                    static_cast<uint16_t>(xy1),static_cast<uint16_t>(xy1>>16),
                    static_cast<uint16_t>(px), static_cast<uint16_t>(px>>16),
                    static_cast<uint16_t>(yp), static_cast<uint16_t>(yp>>16)
                };
                if(!same(actual,want.query))
                    throw std::runtime_error("packed query mismatch at "+std::to_string(offset+i));
                if(i>=n-(n%8) && !same(rows[i].query,want.query))
                    throw std::runtime_error("scalar tail query mismatch at "+std::to_string(offset+i));
                if(!rows[i].text || rows[i].text_size!=want.text.size() ||
                   std::memcmp(rows[i].text,want.text.data(),want.text.size())!=0)
                    throw std::runtime_error("original From,To span mismatch at "+std::to_string(offset+i));
#else
                if(!same(rows[i].query,want.query) ||
                   std::string(rows[i].text,rows[i].text_size)!=want.text)
                    throw std::runtime_error("query/text mismatch at "+std::to_string(offset+i));
#endif
                writer.write(rows[i],((offset+i)*7919)%20000);
            }
            offset+=n;
        }
        if(offset!=fixture.rows.size())throw std::runtime_error("missing rows");
        writer.flush();
    }
    std::ifstream result(output,std::ios::binary);
    std::string actual((std::istreambuf_iterator<char>(result)),{});
    if(actual!=expected)throw std::runtime_error("full output differs from independent expected text");
}
}
int main(int argc,char** argv) {
    try {
        if(argc!=2)throw std::runtime_error("usage: csv-tail-equivalence NEW_OUTPUT_DIRECTORY");
        std::filesystem::path dir=argv[1];
        if(!std::filesystem::create_directories(dir))throw std::runtime_error("output directory must be new");
        csv_io::PortMap ports(arch::names);
        size_t cases=0,rows_checked=0;
        for(int mode=0;mode<9;++mode) {
            auto f=fixture(1489,mode); // all 496 names, coordinate digit widths, incomplete SIMD batch
            auto input=dir/("format"+std::to_string(mode)+".csv");write_file(input,f.data);
            for(size_t buffer:{size_t(64),size_t(127),size_t(257),size_t(4096)}) {
                if(mode==3 && buffer<257)continue;
                for(size_t capacity:{size_t(1),size_t(7),size_t(8),size_t(9),size_t(255),size_t(256),size_t(257)}) {
                    check(f,input,dir/"result.csv",buffer,capacity,ports);++cases;rows_checked+=f.rows.size();
                }
            }
        }
        for(size_t n:{size_t(0),size_t(1),size_t(7),size_t(8),size_t(9),size_t(255),size_t(256),size_t(257)}) {
            auto f=fixture(n,6);auto input=dir/"tail.csv";write_file(input,f.data);
            check(f,input,dir/"result.csv",8*1024*1024,256,ports);++cases;rows_checked+=n;
        }
        auto large=fixture(300000,1);auto input=dir/"refill8m.csv";write_file(input,large.data);
        if(large.data.size()<=8*1024*1024)throw std::runtime_error("8MiB fixture too small");
        check(large,input,dir/"result.csv",8*1024*1024,256,ports);++cases;rows_checked+=large.rows.size();
        std::cout<<"{\"status\":\"passed\",\"cases\":"<<cases<<",\"rows_checked\":"<<rows_checked
                 <<",\"refill_fixture_bytes\":"<<large.data.size()<<",\"all_port_names\":"<<arch::NP;
#ifdef RING_CSV_NORMALIZE_LAYOUT
        std::cout<<",\"packed_layout_six_fields_and_spans\":true";
#endif
#ifdef CSV_IO_TWO_COLUMN_FAST
        std::cout<<",\"two_column_fast\":true";
#else
        std::cout<<",\"two_column_fast\":false";
#endif
        std::cout<<"}\n";
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
