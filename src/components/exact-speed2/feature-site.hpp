// 原ML16的47/51源site缓存读取；其它特征与原fast实现逐字相同。
#pragma once
namespace dual150 {
template<class Model,class Normalized>
inline void prepare_features_site(const Context &ctx,const Normalized &n,size_t count,
                                  const int *base,const int *median,
                                  const int *slope,const int *margin,const int *lift,const int *branch,
                                  int *soa,size_t stride,const uint32_t* source_words) {
    static_assert(feature_slot<Model,45>()<0 && feature_slot<Model,49>()<0 && feature_slot<Model,53>()<0 && feature_slot<Model,55>()<0,"source-site cache is specialized for frozen ML16");
    auto splat=[](int v){return _mm256_set1_epi32(v);};
    auto load=[](const int*p){return _mm256_loadu_si256((const __m256i*)p);};
    auto mul=[&](__m256i x,int v){return _mm256_mullo_epi32(x,splat(v));};
    auto sub=[](__m256i a,__m256i b){return _mm256_sub_epi32(a,b);};
    auto add=[](__m256i a,__m256i b){return _mm256_add_epi32(a,b);};
    auto gather=[](const int*p,__m256i at){return _mm256_i32gather_epi32(p,at,4);};
    const auto zero=splat(0),ones=splat(-1);
    size_t i=0;
    for(;i+8<=count;i+=8) {
        auto active=_mm256_and_si256(_mm256_xor_si256(_mm256_cmpeq_epi32(load(n.valid+i),zero),ones),
                                     _mm256_cmpeq_epi32(load(n.zero+i),zero));
        auto sp=_mm256_and_si256(load(n.sp+i),active),tp=_mm256_and_si256(load(n.tp+i),active);
        auto dx=load(n.dx+i),dy=load(n.dy+i),ax=_mm256_abs_epi32(dx),ay=_mm256_abs_epi32(dy);
        auto ss=_mm256_and_si256(load(n.source_site+i),active),ts=_mm256_and_si256(load(n.target_site+i),active);
        auto sy=fast_div120(ss),ty=fast_div120(ts),sx=sub(ss,mul(sy,120)),tx=sub(ts,mul(ty,120));
        auto kx=fast_div10(ax),ky=fast_div12(ay);
        auto q=_mm256_or_si256(_mm256_and_si256(_mm256_srai_epi32(dx,31),splat(1)),
                               _mm256_and_si256(_mm256_srai_epi32(dy,31),splat(2)));
        auto si=add(mul(q,arch::W*arch::H),ss),ti=add(mul(add(q,splat(4)),arch::W*arch::H),ts);
        auto source_word=_mm256_loadu_si256((const __m256i*)(source_words+i));
        auto sc=zero;
        auto tc=fast_u16<8*arch::W*arch::H>(ctx.class_ids,ti);
        auto clsfield=[&](__m256i c,int offset){return _mm256_i32gather_epi32((const int*)ctx.profile.data(),add(mul(c,sizeof(ClassProfile)),splat(offset)),1);};
#define DUAL_FAST_PUT(F,EXPR) if constexpr(feature_slot<Model,F>()>=0)fast_store<Model,F>(soa,stride,i,(EXPR),active)
        DUAL_FAST_PUT(0,load(base+i)); DUAL_FAST_PUT(1,load(median+i));
        DUAL_FAST_PUT(2,sub(load(base+i),load(median+i)));
        DUAL_FAST_PUT(3,sp); DUAL_FAST_PUT(4,tp); DUAL_FAST_PUT(5,add(mul(sp,288),tp));
        DUAL_FAST_PUT(6,gather(ctx.source_family.data(),sp)); DUAL_FAST_PUT(7,gather(ctx.target_family.data(),tp));
        DUAL_FAST_PUT(8,gather(ctx.source_channel.data(),sp)); DUAL_FAST_PUT(9,gather(ctx.target_channel.data(),tp));
        DUAL_FAST_PUT(10,dx); DUAL_FAST_PUT(11,dy); DUAL_FAST_PUT(12,ax); DUAL_FAST_PUT(13,ay);
        DUAL_FAST_PUT(14,sub(ax,mul(kx,10))); DUAL_FAST_PUT(15,sub(ay,mul(ky,12)));
        DUAL_FAST_PUT(16,kx); DUAL_FAST_PUT(17,ky); DUAL_FAST_PUT(18,q); DUAL_FAST_PUT(19,load(n.geo+i));
        auto gx1=fast_u16<arch::W>((const uint16_t*)arch::gx,sx),gx2=fast_u16<arch::W>((const uint16_t*)arch::gx,tx);
        auto gy1=fast_u16<arch::H>((const uint16_t*)arch::gy,sy),gy2=fast_u16<arch::H>((const uint16_t*)arch::gy,ty);
        DUAL_FAST_PUT(20,sub(sub(load(n.geo+i),_mm256_abs_epi32(sub(gx2,gx1))),_mm256_abs_epi32(sub(gy2,gy1))));
        DUAL_FAST_PUT(21,sub(sub(tx,sx),dx)); DUAL_FAST_PUT(22,sub(tx,sx));
        DUAL_FAST_PUT(23,sx); DUAL_FAST_PUT(24,sy); DUAL_FAST_PUT(25,tx); DUAL_FAST_PUT(26,ty);
        DUAL_FAST_PUT(27,sub(sx,mul(fast_div10(sx),10))); DUAL_FAST_PUT(28,sub(sy,mul(fast_div12(sy),12)));
        DUAL_FAST_PUT(29,sub(tx,mul(fast_div10(tx),10))); DUAL_FAST_PUT(30,sub(ty,mul(fast_div12(ty),12)));
        DUAL_FAST_PUT(31,_mm256_min_epi32(_mm256_min_epi32(sx,sub(splat(119),sx)),_mm256_min_epi32(sy,sub(splat(549),sy))));
        DUAL_FAST_PUT(32,_mm256_min_epi32(_mm256_min_epi32(tx,sub(splat(119),tx)),_mm256_min_epi32(ty,sub(splat(549),ty))));
        DUAL_FAST_PUT(33,_mm256_min_epi32(sx,tx)); DUAL_FAST_PUT(34,_mm256_max_epi32(sx,tx));
        DUAL_FAST_PUT(35,_mm256_min_epi32(sy,ty)); DUAL_FAST_PUT(36,_mm256_max_epi32(sy,ty));
        DUAL_FAST_PUT(37,sub(sy,mul(fast_div100_small(sy),100))); DUAL_FAST_PUT(38,sub(ty,mul(fast_div100_small(ty),100)));
        DUAL_FAST_PUT(39,sub(zero,_mm256_add_epi32(_mm256_cmpgt_epi32(sx,splat(75)),_mm256_cmpgt_epi32(sx,splat(89)))));
        DUAL_FAST_PUT(40,sub(zero,_mm256_add_epi32(_mm256_cmpgt_epi32(tx,splat(75)),_mm256_cmpgt_epi32(tx,splat(89)))));
        DUAL_FAST_PUT(41,gx1); DUAL_FAST_PUT(42,gx2); DUAL_FAST_PUT(43,gy1); DUAL_FAST_PUT(44,gy2);
        DUAL_FAST_PUT(45,sc); DUAL_FAST_PUT(46,tc);
        DUAL_FAST_PUT(47,_mm256_and_si256(source_word,splat(65535)));
        DUAL_FAST_PUT(48,fast_u16<8*arch::W*arch::H+1>(ctx.gated_ids,ti));
        DUAL_FAST_PUT(49,clsfield(sc,offsetof(ClassProfile,valid_mask))); DUAL_FAST_PUT(50,clsfield(tc,offsetof(ClassProfile,valid_mask)));
        DUAL_FAST_PUT(51,_mm256_srli_epi32(source_word,16)); DUAL_FAST_PUT(52,clsfield(tc,offsetof(ClassProfile,change_mask)));
        DUAL_FAST_PUT(53,clsfield(sc,offsetof(ClassProfile,max_fee))); DUAL_FAST_PUT(54,clsfield(tc,offsetof(ClassProfile,max_fee)));
        DUAL_FAST_PUT(55,clsfield(sc,offsetof(ClassProfile,min_fee))); DUAL_FAST_PUT(56,clsfield(tc,offsetof(ClassProfile,min_fee)));
        DUAL_FAST_PUT(57,sub(sy,mul(fast_div50_small(sy),50))); DUAL_FAST_PUT(58,sub(ty,mul(fast_div50_small(ty),50)));
        DUAL_FAST_PUT(59,_mm256_and_si256(_mm256_xor_si256(_mm256_cmpeq_epi32(load(n.correction_valid+i),zero),ones),splat(1)));
        DUAL_FAST_PUT(60,load(slope+i)); DUAL_FAST_PUT(61,load(margin+i));
        DUAL_FAST_PUT(62,load(lift+i)); DUAL_FAST_PUT(63,load(branch+i));
#undef DUAL_FAST_PUT
#if defined(DUAL150_FEATURE_VERSION) && DUAL150_FEATURE_VERSION == 2
        fast_net_features<Model>(ctx,sc,tc,active,soa,stride,i,std::make_index_sequence<Model::FEATURE_COUNT>{});
#endif
    }
    for(;i<count;++i) {
        CoreDetails d;
        if constexpr(Model::NEEDS_DETAILS){d.slope=slope[i];d.margin=margin[i];d.lift=lift[i];d.branch=branch[i];}
        fast_scalar_features<Model>(ctx,n,i,base,median,d,soa,stride,std::make_index_sequence<Model::FEATURE_COUNT>{});
    }
}

}
