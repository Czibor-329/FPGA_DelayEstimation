#include "field_solver.hpp"
#include "../shared/fast_search.hpp"
#include <chrono>
#include <iostream>

int main(){try {
    std::vector<int> sources,outputs;
    for(int p=0;p<arch::NP;++p) {
        if(coredata::srcmap[p]>=0)sources.push_back(p);
        if(coredata::dstmap[p]>=0)outputs.push_back(p);
    }
    if(sources.size()!=208||outputs.size()!=288)throw std::runtime_error("canonical role counts");
    auto graph=std::make_shared<coordinate_data::SharedGraph>();
    coordinate_data::FieldSolver batch(graph);
    FastExact reference;
    uint64_t comparisons=0,expanded=0,checksum=0;
    const std::array<int,2> sites{0*arch::W+16,120*arch::W+90};
    const std::array<int,4> destinations{20*arch::W+20,214*arch::W+93,250*arch::W+50,549*arch::W+119};
    for(unsigned root=0;root<sites.size();++root) {
        int port=sources[root?207:0];
        std::vector<coordinate_data::Target> targets;
        for(int i=0;i<64;++i)targets.push_back({destinations[size_t(i)%destinations.size()],outputs[size_t(i*37)%outputs.size()]});
        auto actual=batch.solve(sites[root],port,targets);expanded+=batch.expanded;
        for(size_t i=0;i<targets.size();++i) {
            auto target=targets[i];
            int expected=reference.solve({sites[root]%arch::W,sites[root]/arch::W,port},
                {target.site%arch::W,target.site/arch::W,target.port});
            if(actual[i]!=expected||actual[i]<0)throw std::runtime_error("field vs original FastExact mismatch");
            checksum+=actual[i];++comparisons;
        }
    }
    // Duplicate targets and a source-site target exercise sink aliasing and
    // local-Arc termination without demanding all unreachable input states.
    std::vector<coordinate_data::Target> aliases{{sites[0],outputs[0]},{destinations[0],outputs[0]},{destinations[0],outputs[0]}};
    auto actual=batch.solve(sites[0],sources[0],aliases);expanded+=batch.expanded;
    for(size_t i=0;i<aliases.size();++i) {
        auto t=aliases[i];int expected=reference.solve({16,0,sources[0]},{t.site%arch::W,t.site/arch::W,t.port});
        if(actual[i]!=expected)throw std::runtime_error("field alias/local terminal mismatch");++comparisons;
    }
    std::cout<<"{\"status\":\"passed\",\"comparisons\":"<<comparisons<<",\"expanded\":"<<expanded
      <<",\"checksum\":"<<checksum<<",\"shared_graph_bytes\":"<<graph->bytes()
      <<",\"scratch_bytes\":"<<batch.scratch_bytes()<<",\"valid_hops\":"<<graph->valid_hops
      <<",\"net_edges\":"<<graph->edges.size()<<",\"goal_finalization\":\"settled_terminal_sink\"}\n";
}catch(const std::exception&e){std::cerr<<e.what()<<'\n';return 1;}}
