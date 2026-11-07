// Every row still validates the complete shared byte prefix, decodes its
// destination port and goes through the ordinary model and writer.
__attribute__((target("bmi2,popcnt"))) inline size_t shared_prefix(
        char*& at,const char* end,size_t capacity,NormalizeLayout& layout) {
    if(capacity<8 || end-at<384)return 0;
    const char* lf=static_cast<const char*>(std::memchr(at,'\n',48));
    if(!lf || std::memcmp(at,lf+1,16))return 0;
    const char* s=static_cast<const char*>(std::memchr(at,'/',12));
    if(!s||s-at<7||std::memcmp(at,"SRB_",4))return 0;
    const uint32_t from=wire_lex::ports.decode(s+1);
    if(!from)return 0;
    const char* comma=s+1+(from>>20);
    if(*comma!=',' || std::memcmp(comma+1,"SRB_",4))return 0;
    const char* t=static_cast<const char*>(std::memchr(comma+1,'/',12));
    if(!t||t-comma<8||t>=lf)return 0;
    const auto src=site(s),dst=site(t);
    if(s-at!=src.slash_offset||t-comma-1!=dst.slash_offset)return 0;
    const unsigned prefix=unsigned(t-at+1);
    if(prefix>32 || std::memcmp(at,lf+1,prefix))return 0;
    const auto ref=_mm256_loadu_si256((const __m256i*)at);
    const auto lanes=_mm256_setr_epi8(0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,
                                    16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31);
    const auto mask=_mm256_cmpgt_epi8(_mm256_set1_epi8(char(prefix)),lanes);
    const auto newline=_mm256_set1_epi8('\n');
    uint16_t after[NormalizeLayout::capacity+68]={0};
    size_t found=0;
    const size_t limit=std::min<size_t>(end-at-64,capacity*48);
    for(size_t off=0;off+64<=limit && found<capacity;off+=64) {
        auto a=_mm256_loadu_si256((const __m256i*)(at+off)),b=_mm256_loadu_si256((const __m256i*)(at+off+32));
        uint64_t bits=unsigned(_mm256_movemask_epi8(_mm256_cmpeq_epi8(a,newline)))|
                    (uint64_t(unsigned(_mm256_movemask_epi8(_mm256_cmpeq_epi8(b,newline))))<<32);
        while(bits){after[++found]=uint16_t(off+__builtin_ctzll(bits)+1);bits&=bits-1;}
    }
    const auto k=[](int v){return _mm256_set1_epi32(v);};
    const size_t n=std::min(found,capacity);
    size_t i=0;
    for(;i+8<=n;i+=8) {
        auto bad=_mm256_setzero_si256();
        for(int j=0;j<8;++j)
            bad=_mm256_or_si256(bad,_mm256_xor_si256(ref,_mm256_loadu_si256((const __m256i*)(at+after[i+j]))));
        if(!_mm256_testz_si256(bad,mask)) {
            if(i) {
                // Consume the few remaining rows of this source on the next
                // call. A 256-row fallback here would swallow the next run.
                size_t tail=0;
                while(tail<8 && !std::memcmp(at,at+after[i+tail],prefix))++tail;
                layout.prefix_tail=tail;
            }
            break;
        }
        const auto start=_mm256_cvtepu16_epi32(_mm_loadu_si128((const __m128i*)(after+i)));
        const auto last=_mm256_cvtepu16_epi32(_mm_loadu_si128((const __m128i*)(after+i+1)));
        const auto p=_mm256_i32gather_epi32((const int*)(at+prefix),start,1);
        const auto q=_mm256_i32gather_epi32((const int*)(at+prefix+4),start,1);
        const auto digit=_mm256_and_si256(_mm256_blendv_epi8(q,_mm256_srli_epi32(q,8),_mm256_cmpeq_epi32(_mm256_and_si256(q,k(255)),k('['))),k(7));
        const auto family=_mm256_srli_epi32(_mm256_mullo_epi32(p,k(460097415)),23);
        const auto desc=_mm256_i32gather_epi32((const int*)wire_lex::ports.entries.data(),_mm256_add_epi32(_mm256_slli_epi32(family,3),digit),4);
        const auto length=_mm256_sub_epi32(last,_mm256_add_epi32(start,k(prefix+1)));
        const auto valid=_mm256_andnot_si256(_mm256_cmpeq_epi32(desc,k(0)),_mm256_cmpeq_epi32(length,_mm256_srli_epi32(desc,20)));
        if(_mm256_movemask_ps(_mm256_castsi256_ps(valid))!=255)break;
        _mm256_store_si256((__m256i*)(layout.xy1+i),k(src.xy));
        _mm256_store_si256((__m256i*)(layout.px+i),k((dst.xy<<16)|(from&1023)));
        _mm256_store_si256((__m256i*)(layout.yp+i),_mm256_or_si256(k(dst.xy>>16),_mm256_slli_epi32(_mm256_and_si256(_mm256_srli_epi32(desc,10),k(1023)),16)));
    }
    if(i) {
        layout.span_base=at;layout.span_rows=i;layout.shared_source=true;
        std::memcpy(layout.boundaries,after,(1+i)*sizeof(uint16_t));
        at+=after[i];
    }
    return i;
}
