#pragma once
#include <new>
#include <cstdlib>
#include <sys/mman.h>
#include <cstddef>
namespace sprint_large_pages {
inline void* allocate(std::size_t size){
    if(!size)size=1;
    for(;;){
        void* p=nullptr;
        if(size>=2*1024*1024){
            if(posix_memalign(&p,2*1024*1024,size)==0){
                madvise(p,size&~std::size_t(4095),MADV_HUGEPAGE);
                return p;
            }
        }else if((p=std::malloc(size)))return p;
        auto handler=std::get_new_handler();
        if(!handler)throw std::bad_alloc();handler();
    }
}
}
void* operator new(std::size_t size){return sprint_large_pages::allocate(size);}
void* operator new[](std::size_t size){return sprint_large_pages::allocate(size);}
void operator delete(void* p)noexcept{std::free(p);}
void operator delete[](void* p)noexcept{std::free(p);}
void operator delete(void* p,std::size_t)noexcept{std::free(p);}
void operator delete[](void* p,std::size_t)noexcept{std::free(p);}
