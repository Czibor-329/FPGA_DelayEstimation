#pragma once
// Optional bounded, read-only file windows. Parsing and row lifetimes stay in
// Reader; remapping is allowed only when no earlier returned row is live.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace csv_window_mmap {
class Window {
    void* mapping_=MAP_FAILED;
    size_t mapped_bytes_=0, window_bytes_=0, page_bytes_=0;
    uint64_t file_bytes_=0, mapped_offset_=0;
    int fd_=-1;
  public:
    bool enabled=false;
    Window()=default;
    Window(const Window&)=delete;
    Window& operator=(const Window&)=delete;
    ~Window(){if(mapping_!=MAP_FAILED)munmap(mapping_,mapped_bytes_);}
    void configure(FILE* file,size_t window_bytes) {
        struct stat st{};
        const int descriptor=fileno(file);
        const long page=sysconf(_SC_PAGESIZE);
        if(descriptor<0 || fstat(descriptor,&st)!=0 || !S_ISREG(st.st_mode) ||
           st.st_size<0 || page<=0 || window_bytes==0)return;
        fd_=descriptor;file_bytes_=uint64_t(st.st_size);
        page_bytes_=size_t(page);window_bytes_=window_bytes;enabled=true;
    }
    bool refill(char*& at,char*& end,bool& eof,char* empty_buffer) {
        uint64_t offset=0;
        if(mapping_!=MAP_FAILED) {
            auto* base=static_cast<char*>(mapping_);
            if(at<base || at>base+mapped_bytes_)throw std::runtime_error("CSV window position");
            offset=mapped_offset_+uint64_t(at-base);
        }
        if(offset>file_bytes_)throw std::runtime_error("CSV window past EOF");
        if(offset==file_bytes_) {
            if(mapping_!=MAP_FAILED)munmap(mapping_,mapped_bytes_);
            mapping_=MAP_FAILED;mapped_bytes_=0;
            at=end=empty_buffer;eof=true;return false;
        }
        const uint64_t start=offset-offset%page_bytes_;
        const size_t prefix=size_t(offset-start);
        const size_t available=size_t(std::min<uint64_t>(window_bytes_,file_bytes_-offset));
        const size_t length=prefix+available;
        void* next=mmap(nullptr,length,PROT_READ,MAP_PRIVATE,fd_,off_t(start));
        if(next==MAP_FAILED)throw std::runtime_error("cannot map input CSV window");
        // At most two bounded windows coexist briefly during remapping.
        if(mapping_!=MAP_FAILED)munmap(mapping_,mapped_bytes_);
        mapping_=next;mapped_bytes_=length;mapped_offset_=start;
        madvise(mapping_,mapped_bytes_,MADV_SEQUENTIAL);
        at=static_cast<char*>(mapping_)+prefix;
        end=at+available;eof=offset+available==file_bytes_;
        return available!=0;
    }
};
}
