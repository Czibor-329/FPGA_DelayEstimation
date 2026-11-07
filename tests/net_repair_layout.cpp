#define RING_CSV_NORMALIZE_LAYOUT
#define CSV_IO_TWO_COLUMN_FAST
#define COMPACT_CSV_ROLE_IDS
#define RING_FOREST_LUT_POSITION_CARRY
#define RING_FOREST_LUT_DIRECT
#define RING_SPRINT_TERRAIN
#include <cassert>
#include <iostream>
#include "architecture/core_data.hpp"
#include "runtime/csv_io_packed_query.hpp"
#include "components/endpoint/sprint_terrain.hpp"
#include "components/endpoint/topology.hpp"
#include "runtime/query_group.hpp"

int main() {
    fast_hop_transpose::Topology topo(coredata::srcmap,coredata::dstmap);
    csv_io::NormalizeLayout input,projected,grouped;
    alignas(32) unsigned order[512];
    uint64_t checked=0,terminal_rows=0,invalid_rows=0;
    size_t used=0;
    auto verify=[&]() {
        if(!used)return;
        assert(topo.project_layout(input,projected,used));
        const size_t rounded=(used+7)&~size_t(7);
        assert(query_group::arrange_projected(projected,grouped,rounded,order));
        int exact[512];std::fill(exact,exact+512,-1);
        for(size_t i=0;i<projected.exact_count;++i) {
            unsigned j=projected.exact_index[i];assert(j<used && exact[j]==-1);exact[j]=projected.exact_value[i];
        }
        bool seen[512]{};
        for(size_t i=0;i<rounded;++i) {
            unsigned j=order[i];assert(j<rounded&&!seen[j]);seen[j]=true;
            assert(grouped.xy1[i]==projected.xy1[j]&&grouped.px[i]==projected.px[j]&&grouped.yp[i]==projected.yp[j]);
            assert(grouped.hop_delay[i]==projected.hop_delay[j]);
        }
        for(size_t i=0;i<used;++i) {
            auto q=input.query(i);routing::Endpoint a{q.x1,q.y1,q.portid1},b{q.x2,q.y2,q.portid2};
            const int terminal=routing::terminal_delay(a,b);int fee=0;
            if(terminal>=0){assert(exact[i]==terminal);++terminal_rows;continue;}
            if(!topo.normalize(a,b,fee)){assert(exact[i]==0);++invalid_rows;continue;}
            assert(exact[i]==-1);
            assert(projected.xy1[i]==(unsigned(a.x)|(unsigned(a.y)<<16)));
            assert(projected.px[i]==(unsigned(a.p)|(unsigned(b.x)<<16)));
            assert(projected.yp[i]==(unsigned(b.y)|(unsigned(b.p)<<16)));
            assert(projected.hop_delay[i]==unsigned(fee));
        }
        checked+=used;used=0;
    };
    auto add=[&](csv_io::Query q){input.store(used++,q);if(used==512)verify();};
    const unsigned s=csv_io::role_ids::source_raw[0],t=csv_io::role_ids::target_raw[0];
    for(unsigned y=0;y<550;++y)for(unsigned x=0;x<120;++x)if(routing::exists(x,y))
        for(unsigned p=0;p<496;++p) {
            add({uint16_t(x),uint16_t(y),uint16_t(p),20,125,uint16_t(t)});
            add({20,125,uint16_t(s),uint16_t(x),uint16_t(y),uint16_t(p)});
        }
    verify();
    for(unsigned p=0;p<496;++p)for(size_t size=1;size<=512;++size) {
        for(size_t i=0;i<size;++i) {
            auto q=csv_io::Query{20,125,uint16_t(s),119,549,uint16_t(t)};
            if(i==size/2)q={20,125,uint16_t(p),20,125,uint16_t(p)};
            add(q);
        }
        verify();
    }
    for(int y=0;y<550;++y)for(int x=0;x<120;++x)if(routing::exists(x,y))for(int p=0;p<496;++p)
        if(arch::net_to[p]>=0) {
            const auto h=routing::hop(x,y,arch::net_type[p]);if(!h.valid())continue;
            add({uint16_t(x),uint16_t(y),uint16_t(p),uint16_t(h.x),uint16_t(h.y),uint16_t(arch::net_to[p])});
        }
    verify();
    std::cout<<"{\"checked_rows\":"<<checked<<",\"terminal_rows\":"<<terminal_rows<<",\"invalid_rows\":"<<invalid_rows<<",\"status\":\"passed\"}\n";
}
