// The eight bytes ending at '/' always contain the full numeric site. Each
// half has its own perfect hash over the architecture's legal decimal forms.
struct SiteFragments {
    alignas(64) std::array<uint32_t,2048> prefix{};
    alignas(64) std::array<uint32_t,4096> suffix{};
    static constexpr uint32_t prefix_mul=835300895u,suffix_mul=292586481u;
    static unsigned width(int x) { return x>=100?3:x>=10?2:1; }
    static void digits(char* p,int value,int n) {
        for(int i=n-1;i>=0;--i) { p[i]=char('0'+value%10);value/=10; }
    }
    SiteFragments() {
        // Also cover leading zeroes up to the supported three digits.
        std::array<uint32_t,2048> front_keys{};
        std::array<uint32_t,4096> back_keys{};
        for(int x=0;x<120;++x)for(unsigned nx=width(x);nx<=3;++nx) {
            char token[16]={'S','R','B','_'};
            digits(token+4,x,nx);token[4+nx]='_';
            for(int y=0;y<550;++y)for(unsigned ny=width(y);ny<=3;++ny) {
                digits(token+5+nx,y,ny);
                char* slash=token+5+nx+ny;*slash='/';
                uint32_t front,back;
                std::memcpy(&front,slash-7,4);std::memcpy(&back,slash-3,4);
                const unsigned a=(front*prefix_mul)>>21,b=(back*suffix_mul)>>20;
                if((front_keys[a] && front_keys[a]!=front) || (back_keys[b] && back_keys[b]!=back))
                    throw std::runtime_error("ambiguous decimal site fragment");
                front_keys[a]=front;back_keys[b]=back;
                const unsigned shift=10*(3-ny);
                const unsigned partial=ny==1?(x/10)*10+((nx-1)<<7):x+(nx<<7);
                prefix[a]|=partial<<shift;
                suffix[b]=(shift<<27)|(unsigned(y)<<16)|((5+ny+(ny==1))<<7)|(ny==1?x%10:0);
            }
        }
    }
};
inline const SiteFragments site_fragments;
