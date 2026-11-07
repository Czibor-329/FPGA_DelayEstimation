#define RING_CSV_NORMALIZE_LAYOUT
#define CSV_IO_TWO_COLUMN_FAST
#define COMPACT_CSV_ROLE_IDS
#define RING_ROLE_W
#define RING_FAST_NOHOP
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
    uint64_t checked=0,accepted=0,rejected=0;
    auto verify=[&](size_t n) {
        bool expected=n>0 && n%8==0, mixed=false;
        routing::Endpoint a[512],b[512];int delays[512];
        for(size_t i=0;i<n;++i) {
            auto q=input.query(i);
            a[i]={q.x1,q.y1,q.portid1};b[i]={q.x2,q.y2,q.portid2};delays[i]=0;
            mixed|=bool((input.px[i]|(input.yp[i]>>16))&512);
            const bool identical=q.x1==q.x2&&q.y1==q.y2&&q.portid1==q.portid2;
            const bool valid=topo.normalize(a[i],b[i],delays[i]);
            expected &= valid && !identical;
        }
#ifndef NET_UNIFIED
        expected &= mixed;
#endif
        const bool got=topo.project_layout(input,projected,n);
        assert(got==expected);
        checked+=n;
        if(!got){++rejected;return;}
        ++accepted;
#ifdef NET_UNIFIED
        assert(query_group::arrange_projected(projected,grouped,n,order));
#else
        assert(query_group::arrange(projected,grouped,n,order));
#endif
        for(size_t i=0;i<n;++i) {
            assert(projected.xy1[i]==(unsigned(a[i].x)|(unsigned(a[i].y)<<16)));
            assert(projected.px[i]==(unsigned(a[i].p)|(unsigned(b[i].x)<<16)));
            assert(projected.yp[i]==(unsigned(b[i].y)|(unsigned(b[i].p)<<16)));
            assert(projected.hop_delay[i]==unsigned(delays[i]));
            const auto j=order[i];
            assert(grouped.xy1[i]==projected.xy1[j]&&grouped.px[i]==projected.px[j]&&grouped.yp[i]==projected.yp[j]);
            assert(grouped.hop_delay[i]==projected.hop_delay[j]);
            if(i<grouped.span_rows)assert(abs(b[j].y-a[j].y)>=50);
        }
    };
    // Every existing site and every raw port in each role, including invalid
    // boundary Net hops. Eight equal queries isolate invalid endpoints.
    const unsigned canonical_s=csv_io::role_ids::source_raw[0],canonical_t=csv_io::role_ids::target_raw[0];
    for(unsigned y=0;y<arch::H;++y)for(unsigned x=0;x<arch::W;++x)if(routing::exists(x,y)) {
        for(unsigned p=0;p<arch::NP;++p)for(int side=0;side<2;++side) {
            csv_io::Query q=side?csv_io::Query{10,25,uint16_t(canonical_s),uint16_t(x),uint16_t(y),uint16_t(p)}:
                                csv_io::Query{uint16_t(x),uint16_t(y),uint16_t(p),10,25,uint16_t(canonical_t)};
            for(unsigned i=0;i<8;++i)input.store(i,q);
            verify(8);
        }
    }
    uint64_t rng=98172346;
    auto next=[&](){rng^=rng<<13;rng^=rng>>7;rng^=rng<<17;return rng;};
    for(unsigned trial=0;trial<4000;++trial) {
        const size_t n=trial%513;
        for(size_t i=0;i<n;++i) {
            unsigned x,y,xx,yy;
            do{x=next()%120;y=next()%550;}while(!routing::exists(x,y));
            do{xx=next()%120;yy=next()%550;}while(!routing::exists(xx,yy));
            unsigned p=next()%496,pp=next()%496;
            if(trial%7==0){xx=x;yy=y;pp=p;}
            input.store(i,csv_io::Query{uint16_t(x),uint16_t(y),uint16_t(p),uint16_t(xx),uint16_t(yy),uint16_t(pp)});
        }
        verify(n);
    }
    std::cout<<"checked_rows="<<checked<<" accepted_batches="<<accepted<<" fallback_batches="<<rejected<<"\n";
}
