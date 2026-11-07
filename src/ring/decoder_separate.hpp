#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>
namespace ring_codec_separate {
constexpr size_t SOURCES=208,X=73,Y=24,T=288,VALUES=X*Y*T;
constexpr size_t CORE_SOURCE=X*73*T;
inline void require(bool x,const char*s){if(!x)throw std::runtime_error(s);}
inline void read(FILE*f,void*p,size_t n){require(fread(p,1,n,f)==n,"short ring edge codec");}
inline uint32_t u32(FILE*f){uint8_t b[4];read(f,b,4);return uint32_t(b[0])|(uint32_t(b[1])<<8)|(uint32_t(b[2])<<16)|(uint32_t(b[3])<<24);}
inline int dy_at(int yi){return yi<12?yi-48:yi+25;}
inline int reference_dy(int yi){int dy=dy_at(yi);return dy+(dy<0?12:-12);}
inline int prediction(int edge,int yi){return edge+(yi<12?125:127);}
inline uint64_t decode_source(size_t source,const uint16_t*core73,uint16_t*ring,const std::vector<int8_t>&codes,const std::vector<int16_t>&escapes){
 size_t k=0,e=0;uint64_t n=0;
 for(int t=0;t<int(T);++t)for(int x=0;x<int(X);++x){
  const uint16_t*row=core73+(source*X+x)*73*T;
  uint16_t*output=ring+(source*X+x)*Y*T;
  for(int yi=0;yi<int(Y);++yi){int r=codes[k++];if(r==-128){require(e<escapes.size(),"missing ring escape");r=escapes[e++];require(r<-127||r>127,"noncanonical ring escape");}
   int edge=row[size_t(reference_dy(yi)+36)*T+t];
   int value=prediction(edge,yi)+r;require(value>=0&&value<65535,"decoded ring value overflow");output[size_t(yi)*T+t]=uint16_t(value);++n;
  }
 }
 require(k==VALUES&&e==escapes.size(),"unused ring codes/escapes");return n;
}
inline void load(const std::string&path,const uint16_t*core73,uint16_t*ring_values){
 std::unique_ptr<FILE,decltype(&fclose)>f(fopen(path.c_str(),"rb"),&fclose);require(bool(f),"missing ring edge codec");
 char magic[8];read(f.get(),magic,8);require(!memcmp(magic,"RPHAv1\0\0",8),"bad ring phase magic");
 require(u32(f.get())==208&&u32(f.get())==73&&u32(f.get())==24&&u32(f.get())==288&&u32(f.get())==2,"ring phase dimensions/predictor mismatch");
 std::vector<int8_t>codes(VALUES);std::vector<int16_t>escapes;
 for(size_t s=0;s<SOURCES;++s){require(u32(f.get())==s,"ring source order mismatch");uint32_t n=u32(f.get());require(n<=VALUES,"ring escape count overflow");read(f.get(),codes.data(),codes.size());escapes.resize(n);read(f.get(),escapes.data(),n*2);decode_source(s,core73,ring_values,codes,escapes);}
 require(fgetc(f.get())==EOF&&!ferror(f.get()),"trailing ring edge data");
 ring_values[SOURCES*VALUES]=0; // Last 32-bit gather padding.
}
}
