#pragma once
#include "huge_allocator_pool.hpp"
#include <memory>
#include <new>
#include <type_traits>
#include <utility>

// Opt-in allocator for the two fully overwritten expanded V/H outputs only.
// The original HugeAllocator and all other HugeVectors retain value-init.
namespace expanded_noinit {
template<class T,class Base=HugeAllocator<T>>struct Allocator:Base {
    using value_type=T;
    template<class U>struct rebind {
        using other=Allocator<U,typename std::allocator_traits<Base>::template rebind_alloc<U>>;
    };
    Allocator()=default;
    explicit Allocator(const Base& base):Base(base){}
    template<class U,class Other>Allocator(const Allocator<U,Other>& other):Base(static_cast<const Other&>(other)){}
    template<class U>void construct(U* p)noexcept {
        static_assert(std::is_trivially_default_constructible_v<U> && std::is_trivially_destructible_v<U>,
                      "expanded noinit storage must be completely overwritten trivial data");
        ::new(static_cast<void*>(p))U;
    }
    template<class U,class A0,class... Args>void construct(U* p,A0&& first,Args&&... rest) {
        ::new(static_cast<void*>(p))U(std::forward<A0>(first),std::forward<Args>(rest)...);
    }
};
template<class T>using Vector=std::vector<T,Allocator<T>>;
}
