struct AffinePorts {
    alignas(64) std::array<uint32_t,1024> descriptors{};
    AffinePorts() {
        std::array<std::array<int,8>,1024> codes;
        for(auto& row:codes)row.fill(-1);
        std::array<unsigned,1024> length{},byte{};
        for(int raw=0;raw<arch::NP;++raw) {
            const char* name=arch::names[raw];
            const unsigned n=std::strlen(name);
            const unsigned shift=n>4 && name[4]=='[' ? 1:0;
            const unsigned digit=n>4 ? (unsigned(name[4+shift])&7):0;
            for(unsigned side=0;side<2;++side) {
                const unsigned i=wire_lex::PortTable::family(name)+512*side;
                codes[i][digit]=side?role_ids::target_code[raw]:role_ids::source_code[raw];
                length[i]=n;byte[i]=shift;
            }
        }
        for(unsigned i=0;i<1024;++i) {
            if(!length[i])continue;
            int first=0,last=7;
            while(codes[i][first]<0)++first;
            while(codes[i][last]<0)--last;
            int step=first==last?0:(codes[i][last]-codes[i][first])/(last-first);
            int base=codes[i][first]-first*step;
            if(step<0 || step>127 || base<0 || base>=1024)throw std::runtime_error("port affine code range");
            for(int d=first;d<=last;++d)if(codes[i][d]>=0 && codes[i][d]!=base+step*d)
                throw std::runtime_error("port code is not affine in its suffix digit");
            descriptors[i]=unsigned(base)|(length[i]<<10)|(unsigned(step)<<(16+8*byte[i]));
        }
    }
};
inline const AffinePorts affine_ports;
