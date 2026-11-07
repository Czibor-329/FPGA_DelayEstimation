#pragma once
#include <sys/mman.h>
#include <cstdint>
#include <cstddef>
#include <new>
namespace compact_arena {
inline char *base = nullptr;
inline size_t used = 0, capacity = 0;
constexpr size_t alignment = 2u << 20;
inline size_t round(size_t n) {
    return (n + alignment - 1) & ~(alignment - 1);
}
struct Storage {
    explicit Storage(size_t n) {
        capacity = round(n);
        size_t total = capacity + alignment;
        void *raw =
            mmap(nullptr, total, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (raw == MAP_FAILED)
            throw std::bad_alloc();
        uintptr_t begin = round(reinterpret_cast<uintptr_t>(raw));
        size_t head = begin - reinterpret_cast<uintptr_t>(raw), tail = total - head - capacity;
        if (head)
            munmap(raw, head);
        if (tail)
            munmap(reinterpret_cast<void *>(begin + capacity), tail);
        base = reinterpret_cast<char *>(begin);
        used = alignment;
        madvise(base, capacity, MADV_HUGEPAGE);
    }
    ~Storage() {
        if (base)
            munmap(base, capacity);
        base = nullptr;
        used = capacity = 0;
    }
    Storage(const Storage &) = delete;
    Storage &operator=(const Storage &) = delete;
};
inline void *allocate(size_t bytes) {
    size_t n = round(bytes);
    if (!base || n > capacity - used)
        throw std::bad_alloc();
    void *p = base + used;
    used += n;
    return p;
}
inline uint32_t offset(const void *p) {
    return uint32_t(static_cast<const char *>(p) - base);
}
}
