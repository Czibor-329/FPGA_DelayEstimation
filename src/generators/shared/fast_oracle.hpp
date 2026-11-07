#pragma once
#ifndef TORUS_X
#define TORUS_X 10
#endif
#ifndef TORUS_Y
#define TORUS_Y 12
#endif
// Research-only physical shortest-path trace. The torus caches architecture
// lower bounds, never complete query answers; it is not a submission runtime.
#include "../../architecture/topology.hpp"

#include <array>
#include <queue>
#include <limits>
#include <chrono>
#include <iostream>
#include <algorithm>
#include <fstream>
#include <memory>
#include <mutex>
#include <stdexcept>
using namespace routing;
struct PhysicalTorus {
 static constexpr int NS=160,TX=TORUS_X,TY=TORUS_Y,TS=NS*TX*TY,INF=1000000000;
 struct Edge {int to,dx,dy,c;};
 struct Reverse {int from,dx,dy,c;};
 struct Lower {
  // Direction-major arrays are private construction workspace in practice:
  // lower_for releases them before publishing this target's cache entry.
  std::array<std::vector<int>,4> dir;
  // Four bounds for the same residue/state occupy one contiguous 16-byte row.
  std::vector<std::array<int,4>> packed;
 };
 std::array<int,arch::NP> transit{};
 std::vector<int> ports;
 std::array<std::vector<Edge>,NS> edges;
 std::array<std::vector<Reverse>,NS> reverse;
 std::array<std::array<int,NS>,4> potential{};
 std::array<std::unique_ptr<Lower>,arch::NP> cache;
 int target_tables=0;
 double table_seconds=0;
 std::mutex statistics_mutex;
 static int mod(int x,int n){int r=x%n;return r<0?r+n:r;}
 PhysicalTorus(){
  // All current crossable blocks have one horizontal jump. Audit this rather
  // than silently applying the relaxation to a changed architecture.
  int crossable=0;
  for(auto b:arch::blocks){
   if(b.vc)throw std::runtime_error("vertical crossable block is not supported by this relaxation");
   if(b.hc){
    if(b.right-b.left+1!=14||b.hcost!=292)throw std::runtime_error("unexpected horizontal crossable block");
    ++crossable;
   }
  }
  transit.fill(-1);
  for(int p=0;p<arch::NP;p++)if(arch::net_to[p]>=0)transit[arch::net_to[p]]=0;
  for(int p=0;p<arch::NP;p++)if(transit[p]>=0){transit[p]=ports.size();ports.push_back(p);}
  if(ports.size()!=NS)throw std::runtime_error("unexpected transit state count");
  for(int p=0;p<NS;p++)for(int i=arch::offset[ports[p]];i<arch::offset[ports[p]+1];i++){
   auto a=arch::edges[i];int type=arch::net_type[a.to];if(type<0)continue;
   int next=transit[arch::net_to[a.to]];if(next<0)throw std::runtime_error("invalid transit successor");
   int dx=arch::dx[type],dy=arch::dy[type];
   edges[p].push_back({next,dx,dy,a.delay});reverse[next].push_back({p,dx,dy,a.delay});
  }
  int minimum=INF;
  for(int q=0;q<4;q++){
   int alpha=(q&1?1:-1)*750,beta=(q&2?1:-1)*625;bool changed=false;
   for(int j=0;j<NS;j++){
    changed=false;
    for(int p=0;p<NS;p++)for(auto e:edges[p]){
     int candidate=potential[q][p]+e.c*60-alpha*e.dx-beta*e.dy;
     if(potential[q][e.to]>candidate){potential[q][e.to]=candidate;changed=true;}
    }
    if(!changed)break;
   }
   if(changed)throw std::runtime_error("negative reduced-cost cycle");
   for(int p=0;p<NS;p++)for(auto e:edges[p]){
    int w=e.c*60-alpha*e.dx-beta*e.dy+potential[q][p]-potential[q][e.to];
    if(w<0)throw std::runtime_error("negative reweighted edge");
    minimum=std::min(minimum,w);
   }
   for(int jump:{-14,14})if(292*60-alpha*jump<0)throw std::runtime_error("negative block jump edge");
  }
  std::cerr<<"torus audit transit="<<ports.size()<<" crossable_blocks="<<crossable<<" minimum_reweighted_edge="<<minimum<<" jump_minimum="<<292*60-750*14<<'\n';
 }
 const Lower& lower_for(int tp){
  // Parallel prewarming is allowed only for distinct target ports: the caller
  // gives each cache[tp] one writer and joins all builders before query workers
  // start.  Query workers then hit immutable, already-present cache entries.
  // The mutex protects aggregate statistics only; it is not a per-entry lock.
  if(cache[tp])return *cache[tp];
  auto start=std::chrono::steady_clock::now();auto result=std::make_unique<Lower>();
  for(int q=0;q<4;q++){
   int alpha=(q&1?1:-1)*750,beta=(q&2?1:-1)*625;auto& d=result->dir[q];d.assign(TS,INF);
   using Item=std::pair<int,int>;
   std::priority_queue<Item,std::vector<Item>,std::greater<Item>> queue;
   for(int p=0;p<NS;p++)for(int i=arch::offset[ports[p]];i<arch::offset[ports[p]+1];i++){
    auto a=arch::edges[i];if(a.to!=tp)continue;
    int terminal=a.delay*60+potential[q][p];if(terminal<d[p]){d[p]=terminal;queue.push({terminal,p});}
   }
   while(!queue.empty()){
    auto [value,k]=queue.top();queue.pop();if(d[k]!=value)continue;
    int p=k%NS,rx=k/NS%TX,ry=k/(NS*TX);
    auto relax=[&](int previous,int w){int candidate=value+w;if(candidate<d[previous]){d[previous]=candidate;queue.push({candidate,previous});}};
    for(auto e:reverse[p]){
     int previous=(mod(ry-e.dy,TY)*TX+mod(rx-e.dx,TX))*NS+e.from;
     int w=e.c*60-alpha*e.dx-beta*e.dy+potential[q][e.from]-potential[q][p];
     relax(previous,w);
    }
    // A real block-skipping net is represented by its ordinary uniform net,
    // followed by a +/-14 self jump in the arrival transit state. Allowing
    // these jumps anywhere, including holes/outside the die, only relaxes it.
    for(int jump:{-14,14})relax((ry*TX+mod(rx-jump,TX))*NS+p,292*60-alpha*jump);
   }
   for(int v:d)if(v==INF)throw std::runtime_error("unreachable torus terminal");
  }
  result->packed.resize(TS);
  for(int k=0;k<TS;k++)for(int q=0;q<4;q++)result->packed[k][q]=result->dir[q][k];
  // Release actual allocations, rather than clear() retaining capacity.  Only
  // immutable packed rows remain when cache[tp] becomes visible to readers.
  for(auto& d:result->dir)std::vector<int>().swap(d);
  cache[tp]=std::move(result);
  const double elapsed=std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();
  {
   std::lock_guard<std::mutex> guard(statistics_mutex);
   ++target_tables;
   table_seconds+=elapsed;
  }
  return *cache[tp];
 }
 int lower_bound(const Lower& lower,int x,int y,int p,int tx,int ty)const{
  int state=transit[p];
  // Logic input states have no incoming net and occur only at the source.
  // Zero uniform cost is a safe bound there; subsequent states are transit.
  if(state<0)return 0;
  int bound=0,k=(mod(y-ty,TY)*TX+mod(x-tx,TX))*NS+state;
  const auto& values=lower.packed[k];
  for(int q=0;q<4;q++)bound=std::max(bound,(q&1?1:-1)*750*(tx-x)+(q&2?1:-1)*625*(ty-y)+values[q]-potential[q][state]);
  return (bound+59)/60;
 }
};
