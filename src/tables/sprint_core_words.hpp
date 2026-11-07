#pragma once
#include <cstdint>
#include <vector>
#include <memory>
#include <new>
#include <utility>
namespace sprint_storage {
template<class T> struct Allocator : std::allocator<T>{
    template<class U> struct rebind{using other=Allocator<U>;};
    Allocator()noexcept=default;template<class U>Allocator(const Allocator<U>&)noexcept{}
    template<class U>void construct(U* p){static_assert(std::is_same_v<U,uint32_t>);::new(static_cast<void*>(p))U;}
    template<class U,class A0,class... A>void construct(U* p,A0&& first,A&&... rest){::new(static_cast<void*>(p))U(std::forward<A0>(first),std::forward<A>(rest)...);}
};
using CoreWords=std::vector<uint32_t,Allocator<uint32_t>>;
}
