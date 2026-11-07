// The first four bytes select a family. Each architecture name then has at
// most one variable digit. Four-byte names ignore the byte after their end.
namespace wire_lex {
struct PortTable {
    std::array<uint32_t,4096> entries{};
    static unsigned family(const char* text) {
        uint32_t word;
        std::memcpy(&word,text,4);
        return (word*460097415u)>>23;
    }
    PortTable() {
        for (unsigned p=0;p<arch::NP;++p) {
            const char* name=arch::names[p];
            const unsigned len=std::strlen(name);
            if (len<4 || len>7) throw std::runtime_error("unsupported wire port length");
            const unsigned prefix=family(name)*8;
            const unsigned digit=len>4 ? unsigned(name[name[4]=='[' ? 5 : 4])&7 : 0;
            const uint32_t descriptor=role_ids::source_code[p] | (uint32_t(role_ids::target_code[p])<<10) | (len<<20);
            for(unsigned k=0;k<8;++k) if(len==4 || k==digit) {
                if(entries[prefix+k])throw std::runtime_error("ambiguous wire port");
                entries[prefix+k]=descriptor;
            }
        }
    }
    uint32_t decode(const char* text) const {
        uint16_t suffix;
        std::memcpy(&suffix,text+4,2);
        const unsigned digit=(suffix>>((uint8_t(suffix)=='[')*8))&7;
        return entries[family(text)*8+digit];
    }
};
inline const PortTable ports;
}
