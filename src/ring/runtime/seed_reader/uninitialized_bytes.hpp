#pragma once
#include <algorithm>
#include <cstdint>
#include <memory>
#include <new>
#include <type_traits>
#include <utility>
#include <vector>

namespace seed_reader_storage {
// C++17 allocator_traits calls construct for every newly sized element.
// Default-initialization starts each uint8_t lifetime without zero-filling it.
// The file read initializes the entire payload before any value is inspected;
// explicit value construction, including resize(n, 0), retains normal semantics.
template<class T> struct Allocator : std::allocator<T> {
    using value_type = T;
    template<class U> struct rebind { using other = Allocator<U>; };
    Allocator() noexcept = default;
    template<class U> Allocator(const Allocator<U>&) noexcept {}
    template<class U> void construct(U* pointer) {
        static_assert(std::is_same<U, uint8_t>::value, "uninitialized construction is byte-only");
        ::new (static_cast<void*>(pointer)) U;
    }
    template<class U, class First, class... Rest>
    void construct(U* pointer, First&& first, Rest&&... rest) {
        ::new (static_cast<void*>(pointer)) U(std::forward<First>(first), std::forward<Rest>(rest)...);
    }
};
template<class T, class U> bool operator==(const Allocator<T>&, const Allocator<U>&) noexcept { return true; }
template<class T, class U> bool operator!=(const Allocator<T>&, const Allocator<U>&) noexcept { return false; }
using Bytes = std::vector<uint8_t, Allocator<uint8_t>>;
}
