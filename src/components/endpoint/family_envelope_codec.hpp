#pragma once
#include <array>
#include <algorithm>
#include <cstdint>
#include <stdexcept>
namespace family_envelope {
inline constexpr int costs[2][6]={{127,128,129,132,134,135},{125,130,132,133,134,135}};
inline uint64_t encode(const std::array<int,6>& b,int sign) {
    auto winner=[&](int k){int w=0;for(int c=1;c<6;++c)if(b[c]+k*costs[sign][c]<b[w]+k*costs[sign][w])w=c;return w;};
    int k=0,w=winner(0),origin=b[w];uint64_t word=0;
    for(;;) {
        word|=uint64_t(1)<<w;
        int delta=b[w]-origin;
        if(delta<0||delta>511||(w==5&&delta))throw std::runtime_error("envelope field overflow");
        if(w<5)word|=uint64_t(delta)<<(6+9*w);
        int next=46;
        for(int c=0;c<w;++c){int gap=costs[sign][w]-costs[sign][c],d=b[c]-b[w];int threshold=d>=0?(d+gap-1)/gap:d/gap;next=std::min(next,std::max(k+1,threshold));}
        if(next>45)break;
        int nw=winner(next);if(nw>=w)throw std::runtime_error("invalid envelope transition");w=nw;k=next;
    }
    return word;
}
inline int evaluate(uint64_t word,int ky,int sign) {
    int best=1000000;
    for(int c=0;c<6;++c)if(word&(uint64_t(1)<<c)){
        int d=c==5?0:int((word>>(6+9*c))&511);
        best=std::min(best,d+ky*costs[sign][c]);
    }
    return best;
}
}
