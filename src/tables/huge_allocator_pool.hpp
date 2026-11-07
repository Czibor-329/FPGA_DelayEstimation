#pragma once
#include "compact_arena.hpp"
#include <vector>
#include <memory>
#include <limits>
template <class T> struct HugeAllocator {
    using value_type = T;
    HugeAllocator() noexcept = default;
    template <class U> HugeAllocator(const HugeAllocator<U> &) noexcept {}
    T *allocate(size_t n) {
        if (n > std::numeric_limits<size_t>::max() / sizeof(T))
            throw std::bad_alloc();
        return static_cast<T *>(compact_arena::allocate(n * sizeof(T)));
    }
    void deallocate(T *, size_t) noexcept {}
    template <class U> bool operator==(const HugeAllocator<U> &) const noexcept {
        return true;
    }
    template <class U> bool operator!=(const HugeAllocator<U> &) const noexcept {
        return false;
    }
};
template <class T> using HugeVector = std::vector<T, HugeAllocator<T>>;
