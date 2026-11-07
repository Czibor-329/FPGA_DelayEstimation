#pragma once
#include <algorithm>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <unordered_set>
#include <vector>
namespace data_generation {
constexpr uint64_t DOMAIN = uint64_t(1) << 50;
constexpr uint64_t MASK = DOMAIN - 1;
constexpr uint64_t BUCKETS = uint64_t(1) << 18;
// Each operation is bijective over exactly 50 bits: xor-right-shift, or
// multiplication by an odd number modulo2^50. Never truncate a64bit hash.
inline uint64_t permute(uint64_t x) {
    x ^= x >> 25;
    x = (x * 0xbf58476d1ce4e5b9ULL) & MASK;
    x ^= x >> 23;
    x = (x * 0x94d049bb133111ebULL) & MASK;
    return x ^ (x >> 27);
}
inline uint64_t inverse_odd(uint64_t a) {
    uint64_t x = a;
    for (int i=0;i<6;++i) x *= 2-a*x;
    return x;
}
inline uint64_t undo_xor(uint64_t x,unsigned shift) {
    uint64_t result=x;
    for(unsigned s=shift;s<50;s+=shift) result ^= x>>s;
    return result;
}
inline uint64_t unpermute(uint64_t x) {
    x=undo_xor(x,27);
    x=(x*inverse_odd(0x94d049bb133111ebULL))&MASK;
    x=undo_xor(x,23);
    x=(x*inverse_odd(0xbf58476d1ce4e5b9ULL))&MASK;
    return undo_xor(x,25);
}
inline uint64_t capacity_for(uint64_t rows) {
    if (!rows || rows>DOMAIN) throw std::invalid_argument("rows exceed the50bit query domain");
    uint64_t desired=(rows*5+2)/3;
    return ((desired+BUCKETS-1)/BUCKETS)*BUCKETS;
}
inline uint64_t storage_bytes(uint64_t slots) {
    return slots*4+((slots+63)/64)*8;
}
class ExactSet {
    std::vector<uint32_t> suffix_;
    std::vector<uint64_t> occupied_;
    std::unordered_set<uint64_t> overflow_; // complete original keys; never discard a crowded bucket
    size_t per_bucket_=0;
    uint64_t size_=0;
    bool occupied(size_t i) const { return (occupied_[i>>6]>>(i&63))&1; }
public:
    explicit ExactSet(size_t slots) {
        if (!slots || slots%BUCKETS || slots>(std::numeric_limits<size_t>::max)()/sizeof(uint32_t))
            throw std::invalid_argument("invalid compact exact-set capacity");
        per_bucket_=slots/BUCKETS;
        suffix_.assign(slots,0);
        occupied_.assign((slots+63)/64,0);
    }
    bool contains(uint64_t key) const {
        if (!key || key>DOMAIN) return false;
        const uint64_t mixed=permute(key-1);
        const uint32_t suffix=uint32_t(mixed);
        const size_t base=size_t(mixed>>32)*per_bucket_;
        size_t offset=suffix%per_bucket_;
        for(size_t n=0;n<per_bucket_;++n) {
            size_t i=base+offset;
            if (!occupied(i)) return false;
            if (suffix_[i]==suffix) return true;
            if (++offset==per_bucket_) offset=0;
        }
        return overflow_.find(key)!=overflow_.end();
    }
    bool insert(uint64_t key) {
        if (!key || key>DOMAIN) throw std::invalid_argument("invalid50bit exact key");
        const uint64_t mixed=permute(key-1);
        const uint32_t suffix=uint32_t(mixed);
        const size_t base=size_t(mixed>>32)*per_bucket_;
        size_t offset=suffix%per_bucket_;
        for(size_t n=0;n<per_bucket_;++n) {
            size_t i=base+offset;
            if (!occupied(i)) {
                suffix_[i]=suffix; occupied_[i>>6]|=uint64_t(1)<<(i&63); ++size_; return true;
            }
            if (suffix_[i]==suffix) return false;
            if (++offset==per_bucket_) offset=0;
        }
        bool fresh=overflow_.insert(key).second;
        if(fresh) ++size_;
        return fresh;
    }
    uint64_t size() const { return size_; }
    uint64_t capacity() const { return suffix_.size(); }
    uint64_t bytes() const { return suffix_.capacity()*4ULL+occupied_.capacity()*8ULL; }
    uint64_t overflow_size() const { return overflow_.size(); }
};
}
