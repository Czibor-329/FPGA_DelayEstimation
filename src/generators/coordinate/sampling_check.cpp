#include "sampling_plan.hpp"
#include <chrono>
#include <iostream>
#include <unordered_set>
static void check(bool value){if(!value)throw std::runtime_error("coordinate sampling check failed");}
static uint64_t digest(const coordinate_data::Plan& plan) {
    uint64_t h=1469598103934665603ULL;
    auto add=[&](uint64_t value){h=(h^value)*1099511628211ULL;};
    for(const auto& source:plan.sources) {
        add(source.site);add(source.stratum);for(auto p:source.source_ports)add(p);
        for(const auto& group:source.groups){add(group.target_site);add(group.stratum);add(group.start_row);add(group.rows);for(auto p:group.target_ports)add(p);}
    }
    return h;
}
static void audit(const coordinate_data::Plan& plan) {
    std::unordered_set<uint32_t> sources;
    uint64_t rows=0,groups=0;
    const auto& geo=coordinate_data::geometry();
    for(const auto& source:plan.sources) {
        check(sources.insert(source.site).second);
        check(geo.source_layer[source.site]==source.stratum);
        check(std::unordered_set<uint16_t>(source.source_ports.begin(),source.source_ports.end()).size()==plan.source_port_count);
        std::unordered_set<uint32_t> targets;
        uint64_t population=0,selected=0;
        for(auto x:source.target_strata_population)population+=x;
        for(auto x:source.target_strata_selected)selected+=x;
        check(population==60199&&selected==source.groups.size());
        for(auto p:source.source_ports)check(coredata::srcmap[p]>=0&&arch::net_to[p]<0);
        for(const auto& group:source.groups) {
            check(source.site!=group.target_site&&targets.insert(group.target_site).second);
            check(geo.target_layer(source.site,group.target_site)==group.stratum);
            check(group.start_row==rows&&group.rows>0&&group.rows<=plan.group_width);
            check(std::unordered_set<uint16_t>(group.target_ports.begin(),group.target_ports.end()).size()==plan.target_port_count);
            for(auto p:group.target_ports)check(coredata::dstmap[p]>=0&&arch::net_from[p]<0);
            for(auto row:{group.start_row,group.start_row+group.rows-1}) {
                auto q=plan.query_at(row);auto s=q.from,t=q.to;int extra=-1;
                check(routing::normalize(s,t,extra)&&extra==0);
                check(s.x==q.from.x&&s.y==q.from.y&&s.p==q.from.p&&t.x==q.to.x&&t.y==q.to.y&&t.p==q.to.p);
            }
            rows+=group.rows;++groups;
        }
    }
    check(rows==plan.rows&&groups==plan.total_groups);
}
int main(){try{
    const auto begin=std::chrono::steady_clock::now();
    coordinate_data::Plan one(1000000000ULL,2026110204000ULL);
    coordinate_data::Plan two(2000000000ULL,2026110204000ULL);
    check(one.sources.size()==1000&&one.total_groups==25000);
    check(two.sources.size()==2000&&two.total_groups==50000);
    audit(one);audit(two);
    uint64_t prefix_checks=0;
    for(uint64_t row=0;row<one.rows;row+=123457){check(one.query_at(row).key==two.query_at(row).key);++prefix_checks;}
    coordinate_data::Plan partial(123457,2026110204000ULL);
    audit(partial);check(partial.sources.back().groups.back().rows==3457);
    for(uint64_t row=0;row<partial.rows;++row){check(one.query_at(row).key==partial.query_at(row).key);++prefix_checks;}
    coordinate_data::Plan repeat(123457,2026110204000ULL);
    check(digest(repeat)==digest(partial));
    coordinate_data::Plan changed(123457,2026110204001ULL);check(digest(changed)!=digest(partial));
    std::unordered_set<uint64_t> keys;
    for(uint64_t row=0;row<partial.rows;++row)check(keys.insert(partial.query_at(row).key).second);
    unsigned nonempty_source=0,covered_source=0,nonempty_target=0,covered_target=0;
    for(size_t i=0;i<one.source_strata_population.size();++i) {
        if(one.source_strata_population[i])++nonempty_source;
        if(one.source_strata_selected[i])++covered_source;
    }
    for(size_t i=0;i<one.target_strata_population.size();++i) {
        if(one.target_strata_population[i])++nonempty_target;
        if(one.target_strata_selected[i])++covered_target;
    }
    check(nonempty_source==covered_source&&nonempty_target==covered_target);
    std::cout<<"{\"status\":\"passed\",\"one_billion_sources\":1000,\"one_billion_groups\":25000,\"two_billion_sources\":2000,\"two_billion_groups\":50000,\"one_billion_plan_digest_fnv64\":"<<digest(one)
      <<",\"two_billion_plan_digest_fnv64\":"<<digest(two)<<",\"prefix_query_checks\":"<<prefix_checks
      <<",\"nonempty_source_strata\":"<<nonempty_source<<",\"covered_source_strata\":"<<covered_source
      <<",\"nonempty_target_strata\":"<<nonempty_target<<",\"covered_target_strata\":"<<covered_target
      <<",\"elapsed_wall_s\":"<<std::chrono::duration<double>(std::chrono::steady_clock::now()-begin).count()<<"}\n";
}catch(const std::exception&e){std::cerr<<e.what()<<'\n';return 1;}}
