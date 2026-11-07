// Compare the production candidate against the frozen pre-scheduling pipeline.
#define main estimate_main_not_run
#include "../src/ring/estimate.cpp"
#undef main
#include PREFETCH_ORACLE_HEADER
#include <array>
#include <limits>
#include <stdexcept>

static void require(bool okay,const char* why) {
    if(!okay) throw std::runtime_error(why);
}
struct Checked {
    const uint32_t* values;
    size_t count;
    uint32_t operator[](size_t i) const {
        require(i<count,"prefetch read past logical batch");
        return values[i];
    }
};
struct CheckedOffsets { Checked v,h,s; };

int main() {
    using Model=compact_forest4::Model;
    fast_hop_transpose::Topology::Batch normalized{};
    derive_offsets::PackedBatch offsets{};
    std::array<uint32_t,512> source{},target{},words{};
    std::array<int,512> any{};
    std::array<uint8_t,4096> corrections{};
    alignas(32) std::array<uint32_t,8192> arena{};
    std::array<int,208*288> direct{};
    for(size_t i=0;i<arena.size();++i)
        arena[i]=uint32_t((i*19)%1024)|uint32_t((i*7)%511)<<10|
                 uint32_t((i*11)%511)<<19|uint32_t(i%16)<<28;
    for(size_t i=0;i<corrections.size();++i)corrections[i]=uint8_t(i%37);
    for(size_t i=0;i<direct.size();++i)direct[i]=int(180+i%500);
    for(size_t i=0;i<512;++i) {
        source[i]=uint32_t((i*17)%4000);target[i]=uint32_t((i*29)%4000);
        any[i]=(i%3)?-1:0;
        normalized.dx[i]=int((i*43)%239)-119;
        normalized.dy[i]=int((i*61)%1099)-549;
        normalized.source_site[i]=int((i*97)%66000);
        normalized.target_site[i]=int((i*163)%66000);
        normalized.sp[i]=int(i%208);normalized.tp[i]=int(i%288);
        normalized.valid[i]=(i%13)?-1:0;
        normalized.zero[i]=(i%17)?0:-1;
        normalized.correction_valid[i]=(i%5)?-1:0;
        unsigned flags=(i%2?16:0)|(i%3?0:1)|(i%7?0:4);
        if(!normalized.valid[i]||normalized.zero[i])flags|=2;
        offsets.v[i]=uint32_t(4*((i*19)%8000));
        offsets.h[i]=i%5?uint32_t(4*(1+(i*11)%7999)):0;
        offsets.s[i]=flags&1?uint32_t(i%2?4:0):0;
        offsets.m0[i]=uint32_t(i%1000)|uint32_t(i%288)<<16;
        offsets.m1[i]=uint32_t(i%46)|uint32_t(i%12)<<8|
                       uint32_t(i%208)<<16|flags<<24;
    }
    auto normalized_before=normalized;auto offsets_before=offsets;
    auto arena_before=arena;auto corrections_before=corrections;
    auto source_before=source;auto target_before=target;
    std::vector<uint16_t> ids(8*120*550,0);
    dual150::Context context(ids.data(),1,ids.data());
    size_t checked_rows=0,vector_rows=0,tail_rows=0;
    for(size_t n=0;n<=512;++n) {
        std::array<unsigned,512> seen{};
        CheckedOffsets checked{{offsets.v,n},{offsets.h,n},{offsets.s,n}};
        auto emit=[&](size_t i) {
            require(i<n,"scheduled index outside logical batch");
            require(++seen[i]==1,"duplicate prefetch row");
            ring_prefetch_lead32::row(checked,i,(const char*)arena.data(),
                                     corrections.data(),source.data(),target.data());
        };
        ring_prefetch_lead32::warmup(n,emit);
        for(size_t i=0;i+8<=n;i+=8) {
            ring_prefetch_lead32::ahead(i,n,emit);
            for(size_t j=i;j<i+8;++j)require(seen[j]==1,"row not prefetched before use");
        }
        for(size_t i=0;i<n;++i)require(seen[i]==1,"tail or full row not prefetched");
        for(size_t i=n;i<512;++i)require(seen[i]==0,"scheduled suffix touched");
        ring_prefetch_lead32::ahead(std::numeric_limits<size_t>::max(),n,emit);
        std::array<int,512> candidate,oracle;
        candidate.fill(-987654);oracle=candidate;
        uint64_t sum=12345,old_sum=sum;
        const size_t next=fused_pipeline::batch<Model>(context,normalized,offsets,n,
            (const char*)arena.data(),direct.data(),any.data(),source.data(),target.data(),
            corrections.data(),words.data(),candidate.data(),sum);
        const size_t old_next=fused_pipeline_original::batch<Model>(context,normalized,offsets,n,
            (const char*)arena.data(),direct.data(),any.data(),source.data(),target.data(),
            corrections.data(),words.data(),oracle.data(),old_sum);
        require(next==n/8*8&&old_next==next,"vector/tail boundary changed");
        require(sum==old_sum&&candidate==oracle,"fused values/checksum changed");
        for(size_t i=next;i<512;++i)require(candidate[i]==-987654,"tail/suffix modified by batch");
        checked_rows+=n;vector_rows+=next;tail_rows+=n-next;
    }
    require(!std::memcmp(&normalized,&normalized_before,sizeof(normalized)),"normalized changed");
    require(!std::memcmp(&offsets,&offsets_before,sizeof(offsets)),"offsets changed");
    require(arena==arena_before&&corrections==corrections_before&&
            source==source_before&&target==target_before,"input/model storage changed");
    std::cout<<"{\"status\":\"passed\",\"batch_lengths\":513,\"scheduled_rows\":"<<checked_rows
             <<",\"vector_values\":"<<vector_rows<<",\"untouched_tail_values\":"<<tail_rows<<"}\n";
}
