#pragma once
#include "family_envelope_codec.hpp"
namespace family_three {
inline constexpr int pairs[10][2]={{1,2},{1,3},{1,4},{1,5},{2,3},{2,4},{2,5},{3,4},{3,5},{4,5}};
struct Selected {int base,delta1,delta2,pair;};
inline int ceil_div(int a,int b){return a>=0?(a+b-1)/b:a/b;}
inline Selected select(std::array<int,6> b,int sign){
    const auto& c=family_envelope::costs[sign];
    for(int i=1;i<6;++i)b[0]=std::min(b[0],b[i]+45*(c[i]-c[0]));
    int crossing[6][6]{};
    for(int i=0;i<6;++i)for(int j=i+1;j<6;++j)
        crossing[i][j]=std::max(0,std::min(46,ceil_div(b[i]-b[j],c[j]-c[i])));
    auto sum=[&](int i,int lo,int end)->int64_t{
        if(end<=lo)return 0;
        return int64_t(end-lo)*b[i]+int64_t(c[i])*(lo+end-1)*(end-lo)/2;
    };
    int best=0;int64_t loss=INT64_MAX;
    for(int p=0;p<10;++p){int a=pairs[p][0],d=pairs[p][1];
        auto value=sum(0,std::max(crossing[0][a],crossing[0][d]),46)
            +sum(a,crossing[a][d],crossing[0][a])
            +sum(d,0,std::min(crossing[0][d],crossing[a][d]));
        if(value<loss){loss=value;best=p;}
    }
    return {b[0],std::max(0,b[0]-b[pairs[best][0]]),std::max(0,b[0]-b[pairs[best][1]]),best};
}
inline int evaluate(Selected v,int k,int sign){const auto& c=family_envelope::costs[sign];
    return std::min(v.base+k*c[0],std::min(v.base-v.delta1+k*c[pairs[v.pair][0]],v.base-v.delta2+k*c[pairs[v.pair][1]]));}
}
