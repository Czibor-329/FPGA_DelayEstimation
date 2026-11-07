#pragma once
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <limits>
#include <stdexcept>
#include <sys/stat.h>
#include <unistd.h>

namespace csv_output_reservation {
inline bool truncate_to(FILE* file, off_t size) noexcept {
    int result;
    do { result = ::ftruncate(::fileno(file),size); } while(result<0 && errno==EINTR);
    return result==0;
}
// ftruncate changes only the file's end. The first fwrite still begins at offset zero.
inline bool reserve(FILE* output,const char* input_path) noexcept {
    struct stat input{},out{};
    if(::stat(input_path,&input)!=0 || !S_ISREG(input.st_mode) || input.st_size<(1<<20)
       || ::fstat(::fileno(output),&out)!=0 || !S_ISREG(out.st_mode) || out.st_size!=0)return false;
    constexpr auto max_size=std::numeric_limits<off_t>::max();
    const auto extra=input.st_size/7+(input.st_size%7!=0);
    if(input.st_size>max_size-extra-4095)return false;
    const off_t size=(input.st_size+extra+4095)&~off_t(4095);
    return truncate_to(output,size);
}
inline void check_final(FILE* file,uint64_t written,bool reserved){
    if(std::ferror(file)||std::fflush(file)!=0)throw std::runtime_error("flush CSV output");
    struct stat info{};
    if(::fstat(::fileno(file),&info)!=0)throw std::runtime_error("stat CSV output");
    if(!S_ISREG(info.st_mode))return;
    if(written>uint64_t(std::numeric_limits<off_t>::max()))throw std::runtime_error("CSV output offset overflow");
    const auto end=off_t(written);
    if(::ftello(file)!=end)throw std::runtime_error("CSV write end differs from emitted byte count");
    if(reserved && info.st_size!=end) {
        if(!truncate_to(file,end) || ::fstat(::fileno(file),&info)!=0)
            throw std::runtime_error("truncate CSV output to emitted bytes");
    }
    if(info.st_size!=end)throw std::runtime_error("CSV output length differs from emitted bytes");
}
}
