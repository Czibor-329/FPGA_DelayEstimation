#pragma once
#include "../../architecture/topology.hpp"
#include <array>
#include <stdexcept>
#ifdef RING_NORMALIZE_FULL_HOP
#include <vector>
#if defined(RING_NORMALIZE_TILE_BASE) || defined(RING_NORMALIZE_ARITHMETIC_CLASSES)
#error "Full hop lookup replaces the alternative coordinate class lookups"
#endif
#endif
#include <immintrin.h>
#include "../../model/fast_geometry.hpp"
#ifdef RING_FOREST_LUT_POSITION_CARRY
#ifndef RING_FOREST_LUT_DIRECT
#error "RING_FOREST_LUT_POSITION_CARRY requires RING_FOREST_LUT_DIRECT"
#endif
#include "forest_position_carry.hpp"
#ifdef RING_SPRINT_TERRAIN
#include "sprint_terrain.hpp"
#endif
#endif
#include "../../runtime/net_query_layout.hpp"
namespace fast_hop_transpose {
class Topology {
    packed_geometry::Tables geometry;
    std::array<uint32_t, 4 * 9 * 120> hx_{};
    std::array<uint32_t, 3 * 9 * 550> vy_{};
    std::array<uint32_t, 496> source_{}, target_{};
    std::array<uint32_t,1008> role_source_{},role_target_{};
    std::array<uint32_t,4*9*120+3*9*550> hop_axis_{};
    std::array<uint32_t, 120> xc_{};
    std::array<uint32_t, 550> yc_{};
#ifdef RING_NORMALIZE_FULL_HOP
    static constexpr int sites = arch::W * arch::H;
    static constexpr uint32_t type_base_mask = (1u << 23) - 1;
    static_assert(17 * sites <= (1 << 23), "Hop type offset overlaps normalized port id");
    static_assert(arch::W == 120 && arch::H == 550, "Hop geometry changed");
    // Heap-backed because the topology is constructed on the estimator's stack.
    std::vector<uint32_t> full_h_, full_v_;
#endif
    static constexpr unsigned horizontal_type(unsigned t) {
        return t < 4 ? t : t >= 12 && t < 16 ? t - 8 : 8;
    }
    static constexpr unsigned vertical_type(unsigned t) {
        return t >= 4 && t < 12 ? t - 4 : 8;
    }
#ifdef RING_NORMALIZE_ARITHMETIC_CLASSES
#ifdef RING_NORMALIZE_TILE_BASE
#error "Select one coordinate classification implementation"
#endif
    static_assert(arch::W == 120 && arch::H == 550, "Coordinate class geometry changed");
    static_assert([] {
        for (int y = 0; y < arch::H; ++y)
            if ((41 * y >> 11) != y / 50) return false;
        return true;
    }(), "The reciprocal for division by 50 must be exact across every legal y");

    // Each dword holds x low, y high. Compute both class offsets in the
    // same halfword operations, then add each offset to the opposite axis.
    static inline __m256i arithmetic_tile_base(__m256i xy) {
        constexpr int xstride = 9 * arch::H, ystride = 9 * arch::W;
        auto pair = [](int x, int y) { return _mm256_set1_epi32((x & 0xffff) | (y << 16)); };
        auto major = _mm256_cmpgt_epi16(xy, pair(15, 99));
        auto offset = _mm256_and_si256(major, pair(2 * xstride, 2 * ystride));

        // Low half: subtract 76 and bias unsigned x-76 for signed comparison.
        // High half: bit 11 of 41*y is (y/50)&1. Shift it to the sign bit.
        auto tests = _mm256_mullo_epi16(xy, pair(1, 41 << 4));
        tests = _mm256_add_epi16(tests, pair(0x8000 - 76, 0));
        auto middle_or_odd = _mm256_cmpgt_epi16(pair(0x8000 + 14, 0), tests);
        offset = _mm256_add_epi16(offset, _mm256_and_si256(middle_or_odd, pair(-xstride, ystride)));

        const auto swap_xy = _mm256_setr_epi8(2,3,0,1, 6,7,4,5, 10,11,8,9, 14,15,12,13,
                                               2,3,0,1, 6,7,4,5, 10,11,8,9, 14,15,12,13);
        return _mm256_add_epi16(xy, _mm256_shuffle_epi8(offset, swap_xy));
    }
#endif
#ifdef RING_NORMALIZE_TILE_BASE
    static_assert(arch::W == 120 && arch::H == 550, "Geometry of the packed tile bases changed");
    static_assert(3 * 9 * arch::W + arch::W - 1 <= 0xffff &&
                  2 * 9 * arch::H + arch::H - 1 <= 0xffff, "Hop base exceeds its halfword");
    std::array<uint32_t, arch::W * arch::H> tile_base_;
#endif

  public:
    Topology(const int16_t *src, const int16_t *dst) {
        std::array<int, 16> reverse{};
        for (int t = 0; t < 16; t++)
            for (int z = 0; z < 16; z++)
                if (arch::dx[z] == -arch::dx[t] && arch::dy[z] == -arch::dy[t])
                    reverse[t] = z;
        for (int p = 0; p < 496; p++) {
            source_[p] = arch::net_to[p] < 0
                             ? (uint32_t(src[p]) << 5) | 16
                             : (uint32_t(src[arch::net_to[p]]) << 5) | arch::net_type[p];
            target_[p] = arch::net_from[p] < 0
                             ? (uint32_t(dst[p]) << 5) | 16
                             : (uint32_t(dst[arch::net_from[p]]) << 5) | reverse[arch::net_type[p]];
        }
        auto encode = [](uint32_t old) {
            unsigned t = old & 31, id = old >> 5;
            if (id != 0x7ffffffu && id >= 288)
                throw std::runtime_error("unexpected normalized port ID");
            const unsigned port = (id == 0x7ffffffu ? 511u : id) << 23;
#ifdef RING_NORMALIZE_FULL_HOP
            if (t > 16) throw std::runtime_error("invalid hop type");
            return port | (t * sites);
#else
            return port | ((vertical_type(t) * 550) << 10) | (horizontal_type(t) * 120);
#endif
        };
        for (int p = 0; p < 496; p++) {
            source_[p] = encode(source_[p]);
            target_[p] = encode(target_[p]);
        }
        for (int x = 0; x < 120; x++)
            xc_[x] = (x < 16 ? 0 : unsigned(x - 76) < 14 ? 1 : 2) * 9 * 550;
        for (int y = 0; y < 550; y++)
            yc_[y] = ((y >= 100 ? 2 : 0) + (y % 100 >= 50)) * 9 * 120;
#ifdef RING_NORMALIZE_TILE_BASE
        for (int y = 0; y < arch::H; ++y)
            for (int x = 0; x < arch::W; ++x)
                tile_base_[y * arch::W + x] = (yc_[y] + x) | ((xc_[x] + y) << 16);
#endif
        const int ys[] = {0, 50, 100, 150}, xs[] = {0, 76, 16};
        for (int c = 0; c < 4; c++)
            for (int ht = 0; ht < 9; ht++)
                for (int x = 0; x < 120; x++) {
                    int t = ht < 4 ? ht : ht < 8 ? ht + 8 : 16;
                    auto h = t == 16 || !arch::dx[t] ? routing::Hop{int16_t(x), int16_t(ys[c]), 0}
                                                     : routing::hop(x, ys[c], t);
                    uint32_t packed = UINT32_MAX;
                    if (h.valid()) {
                        if (h.delay >= 2048 || arch::gx[h.x] < 0 || arch::gx[h.x] >= 1024)
                            throw std::runtime_error("packed horizontal hop overflow");
                        unsigned region = h.x < 76 ? 1 : h.x >= 90 ? 2 : 4;
                        packed = uint32_t(h.x) | (uint32_t(h.delay) << 7) |
                                 (uint32_t(arch::gx[h.x]) << 18) | (region << 28);
                    }
                    hx_[(c * 9 + ht) * 120 + x] = packed;
                }
        for (int c = 0; c < 3; c++)
            for (int vt = 0; vt < 9; vt++)
                for (int y = 0; y < 550; y++) {
                    int t = vt < 8 ? vt + 4 : 16;
                    auto h = t == 16 || !arch::dy[t] ? routing::Hop{int16_t(xs[c]), int16_t(y), 0}
                                                     : routing::hop(xs[c], y, t);
                    uint32_t packed = UINT32_MAX;
                    if (h.valid()) {
                        if (h.delay >= 1024 || arch::gy[h.y] < 0 || arch::gy[h.y] >= 64 ||
                            h.y / 50 >= 16)
                            throw std::runtime_error("packed vertical hop overflow");
                        packed = uint32_t(h.y) | (uint32_t(h.delay) << 10) |
                                 (uint32_t(arch::gy[h.y]) << 20) | (uint32_t(h.y / 50) << 26);
                    }
                    vy_[(c * 9 + vt) * 550 + y] = packed;
                }
        auto axis_descriptor=[](uint32_t d) {
            const unsigned vertical=(d>>10)&8191;
            return (d & (511u<<23)) | (vertical!=8*550 ? (1u<<22)|(4*9*120+vertical) : d&1023);
        };
        for(unsigned code=0;code<1008;++code) {
            role_source_[code]=axis_descriptor(source_[csv_io::role_ids::source_raw[code]]);
            role_target_[code]=axis_descriptor(target_[csv_io::role_ids::target_raw[code]]);
        }
        for(size_t i=0;i<hx_.size();++i) {
            const uint32_t h=hx_[i];
            hop_axis_[i]=h==UINT32_MAX?h:(h&127)|(((h>>7)&2047)<<10);
        }
        for(size_t i=0;i<vy_.size();++i) {
            const uint32_t v=vy_[i];
            hop_axis_[hx_.size()+i]=v==UINT32_MAX?v:v&((1u<<20)-1);
        }
        for (int ax = 0; ax < arch::W; ++ax) for (int bx = 0; bx < arch::W; ++bx) {
            const int gap = std::abs(arch::gx[bx] - arch::gx[ax]);
            const bool central = ax >= 76 && ax < 90 && bx >= 76 && bx < 90;
            const int sum = ax + bx;
            const int det = std::max(0, std::min(sum - 150, 180 - sum) - std::abs(bx - ax));
            const int toll = central ? det * 25 / 2 : 0;
            const int corr = ax < 76 && bx >= 90 ? -14 : bx < 76 && ax >= 90 ? 14 : 0;
            if (gap > 1023 || toll > 255) throw std::runtime_error("projected pair geometry overflow");
            unsigned pref=unsigned(sprint_terrain::pair_codes[ax*120+bx]);
            if(toll%25 || toll/25>7 || (pref&65535)>255 || (pref>>16)>255)throw std::runtime_error("X descriptor overflow");
            pair_fast_[ax*120+bx]=unsigned(gap)|(unsigned(toll/25)<<10)|(unsigned(central)<<13)|
                ((unsigned(corr/14)&3)<<14)|((pref&255)<<16)|((pref>>16)<<24);
        }
#ifdef RING_NORMALIZE_FULL_HOP
        full_h_.resize(17 * sites);
        full_v_.resize(17 * sites);
        for (unsigned t = 0; t <= 16; ++t) {
            const auto ht = horizontal_type(t) * arch::W;
            const auto vt = vertical_type(t) * arch::H;
            for (int y = 0; y < arch::H; ++y) {
                const auto row = t * sites + y * arch::W;
                for (int x = 0; x < arch::W; ++x) {
                    full_h_[row+x] = hx_[yc_[y]+ht+x];
                    full_v_[row+x] = vy_[xc_[x]+vt+y];
                }
            }
        }
#endif
    }

    std::array<uint32_t,14400> pair_fast_{};
    struct Batch {
        alignas(32) int sp[512], tp[512], valid[512], dx[512], dy[512], geo[512], zero[512];
        alignas(32) int source_site[512], target_site[512], correction_valid[512];
#ifdef RING_FOREST_LUT_POSITION_CARRY
        // Raw weighted position; direct_key8 applies the original active mask.
        alignas(32) int forest_position[512];
#endif
    };

    template<class Layout>
    bool project_layout(const Layout& in,Layout& out,size_t n) const {
        return net_query_layout::project(in,out,n,role_source_,role_target_,hop_axis_,xc_,yc_);
    }
    struct Slice {
        const int *sp,*tp,*dx,*dy,*geo,*valid,*zero,*source_site,*target_site,*correction_valid;
        Slice(const Batch& n,size_t i):sp(n.sp+i),tp(n.tp+i),dx(n.dx+i),dy(n.dy+i),geo(n.geo+i),valid(n.valid+i),zero(n.zero+i),source_site(n.source_site+i),target_site(n.target_site+i),correction_valid(n.correction_valid+i){}
    };
    template<bool Far,class Layout,class Consumer,class Median>
    void projected_grouped_range(const Layout& layout,size_t begin,size_t count,Batch& out,Consumer prepare,const Median& median) const {
        auto splat=[](int a){return _mm256_set1_epi32(a);};
        auto add=[](__m256i a,__m256i b){return _mm256_add_epi32(a,b);};
        auto mul=[&](__m256i a,int b){return _mm256_mullo_epi32(a,splat(b));};
        auto gather=[](const uint32_t* b,__m256i j){return _mm256_i32gather_epi32((const int*)b,j,4);};
        auto mask=splat(65535);
        auto all=splat(0);
        for(size_t i=begin;i<count;i+=8) {
            const auto xy1=_mm256_load_si256((const __m256i*)(layout.xy1+i)),px=_mm256_load_si256((const __m256i*)(layout.px+i)),yp=_mm256_load_si256((const __m256i*)(layout.yp+i));
            const auto scode=_mm256_and_si256(px,mask), tcode=_mm256_srli_epi32(yp,16);
                const auto ax = _mm256_and_si256(xy1,mask), ay = _mm256_srli_epi32(xy1,16);
                const auto bx = _mm256_srli_epi32(px,16), by = _mm256_and_si256(yp,mask);
                auto pairindex = add(mul(ax, arch::W),bx);
                const auto pair = gather(pair_fast_.data(),pairindex);
                const auto ya=median.template axis<0>(ay),yb=median.template axis<1>(by);
                const auto ba=_mm256_and_si256(_mm256_srli_epi32(ya,6),splat(15));
                const auto bb=_mm256_and_si256(_mm256_srli_epi32(yb,6),splat(15));
                const auto bands = _mm256_xor_si256(ba,bb);
                const auto same_even = _mm256_cmpeq_epi32(_mm256_or_si256(bands,_mm256_and_si256(ba,splat(1))),splat(0));
                const auto correction = Far?splat(0):_mm256_and_si256(same_even,mul(_mm256_srai_epi32(_mm256_slli_epi32(pair,16),30),14));
                const auto dx = add(_mm256_sub_epi32(bx,ax),correction), dy=_mm256_sub_epi32(by,ay);
                const auto ygap=_mm256_abs_epi32(_mm256_sub_epi32(_mm256_and_si256(ya,splat(60)),_mm256_and_si256(yb,splat(60))));
                const auto toll = mul(_mm256_and_si256(_mm256_srli_epi32(pair,10),splat(7)),25);
                const auto detour = _mm256_andnot_si256(_mm256_cmpeq_epi32(_mm256_srli_epi32(bands,1),splat(0)),toll);
                const auto crossing = _mm256_andnot_si256(_mm256_cmpeq_epi32(correction,splat(0)),splat(292));
                auto geo=add(add(_mm256_and_si256(pair,splat(1023)),ygap),add(detour,crossing));
                if(layout.hop_adjusted)geo=add(geo,_mm256_load_si256((const __m256i*)(layout.hop_delay+i)));
                const auto central=_mm256_and_si256(pair,splat(1<<13));
                const auto correction_ok=Far?_mm256_cmpgt_epi32(_mm256_abs_epi32(dx),splat(9)):_mm256_and_si256(_mm256_cmpgt_epi32(_mm256_abs_epi32(dx),splat(9)),_mm256_cmpgt_epi32(_mm256_abs_epi32(dy),splat(11)));
                auto store = [&](int *dst,__m256i value){_mm256_store_si256(reinterpret_cast<__m256i*>(dst+i),value);};
                const auto eligible = _mm256_and_si256(_mm256_cmpeq_epi32(_mm256_or_si256(central,crossing),splat(0)),correction_ok);
                const auto near=splat(0);
                prepare(std::integral_constant<bool,Far>{},i,dx,dy,scode,tcode,geo,eligible,add(_mm256_srli_epi32(ya,10),ax),add(_mm256_srli_epi32(yb,10),bx),near,
                    _mm256_and_si256(_mm256_blendv_epi8(_mm256_srli_epi32(pair,16),_mm256_srli_epi32(pair,24),_mm256_cmpgt_epi32(crossing,splat(0))),splat(255)),add(mul(_mm256_and_si256(ya,splat(3)),4),_mm256_and_si256(yb,splat(3))));
        }
    }
    template<class Layout,class Consumer,class Median>
    bool projected_grouped(const Layout& layout,size_t count,Batch& out,Consumer prepare,const Median& median) const {
        projected_grouped_range<true>(layout,0,layout.span_rows,out,prepare,median);
        projected_grouped_range<false>(layout,layout.span_rows,count,out,prepare,median);
        return true;
    }
#ifdef RING_CORE_FUSED_DERIVE
    struct CoreTile {
        alignas(32) int sp[8], tp[8], valid[8], dx[8], dy[8], geo[8], zero[8];
    };
    template <class Row, class Output> __attribute__((always_inline))
    void normalize_batch(const Row *rows, size_t n, Output &out) const {
#elif defined(COMPACT_VISITOR)
    template <class Row, class Layout, class Consumer>
    void normalize_batch(const Row *rows, size_t n, Batch &out, const Layout &layout, Consumer consume) const {
#elif defined(RING_CSV_NORMALIZE_LAYOUT)
    template <class Row, class Layout>
    void normalize_batch(const Row *rows, size_t n, Batch &out, const Layout &layout) const {
#else
    template <class Row> void normalize_batch(const Row *rows, size_t n, Batch &out) const {
#endif
        auto splat = [](int a) { return _mm256_set1_epi32(a); };
        auto mask = splat(65535), ten = splat(1023);
        auto mul = [&](__m256i a, int b) { return _mm256_mullo_epi32(a, splat(b)); };
        auto add = [](__m256i a, __m256i b) { return _mm256_add_epi32(a, b); };
        auto gather = [](const uint32_t *a, __m256i i) {
            return _mm256_i32gather_epi32((const int *)a, i, 4);
        };
        size_t i = 0;
        for (; i + 8 <= n; i += 8) {
#ifdef RING_CSV_NORMALIZE_LAYOUT
            auto xy1 = _mm256_load_si256(reinterpret_cast<const __m256i*>(layout.xy1 + i));
            auto px = _mm256_load_si256(reinterpret_cast<const __m256i*>(layout.px + i));
            auto yp = _mm256_load_si256(reinterpret_cast<const __m256i*>(layout.yp + i));
#else
            auto pair = [&](size_t j) {
                return _mm256_inserti128_si256(
                    _mm256_castsi128_si256(_mm_loadu_si128((const __m128i *)(rows + i + j))),
                    _mm_loadu_si128((const __m128i *)(rows + i + j + 4)), 1);
            };
            auto a = pair(0), b = pair(1), c = pair(2), d = pair(3);
            auto ab = _mm256_unpacklo_epi32(a, b), cd = _mm256_unpacklo_epi32(c, d);
            auto xy1 = _mm256_unpacklo_epi64(ab, cd), px = _mm256_unpackhi_epi64(ab, cd);
            auto yp =
                _mm256_unpacklo_epi64(_mm256_unpackhi_epi32(a, b), _mm256_unpackhi_epi32(c, d));
#endif
#ifdef COMPACT_CSV_ROLE_IDS
            auto scode = _mm256_and_si256(px, mask), tcode = _mm256_srli_epi32(yp, 16);
            // All vectors restore raw names and use the same hop-aware normalizer.
            px = _mm256_or_si256(_mm256_andnot_si256(mask,px),gather(csv_io::role_ids::source_raw.data(),scode));
            yp = _mm256_or_si256(_mm256_and_si256(yp,mask),_mm256_slli_epi32(gather(csv_io::role_ids::target_raw.data(),tcode),16));
#endif
            auto targetxy = _mm256_or_si256(_mm256_srli_epi32(px, 16), _mm256_slli_epi32(yp, 16));
            auto zero = _mm256_and_si256(
                _mm256_cmpeq_epi32(xy1, targetxy),
                _mm256_cmpeq_epi32(_mm256_and_si256(px, mask), _mm256_srli_epi32(yp, 16)));
#ifndef COMPACT_VISITOR
            _mm256_store_si256((__m256i *)(out.zero + i), zero);
#endif
            auto ax = _mm256_and_si256(xy1, mask), ay = _mm256_srli_epi32(xy1, 16);
            auto bx = _mm256_srli_epi32(px, 16), by = _mm256_and_si256(yp, mask);
            auto sm = gather(source_.data(), _mm256_and_si256(px, mask));
            auto tm = gather(target_.data(), _mm256_srli_epi32(yp, 16));
            auto sub = [](__m256i a, __m256i b) { return _mm256_sub_epi32(a, b); };
            __m256i invalid, delay, xa, xb, ya, yb;
#ifdef RING_NORMALIZE_FULL_HOP
            const auto stride = splat(1 | (arch::W << 16));
            const auto source_index = add(_mm256_and_si256(sm, splat(type_base_mask)), _mm256_madd_epi16(xy1, stride));
            const auto target_index = add(_mm256_and_si256(tm, splat(type_base_mask)), _mm256_madd_epi16(targetxy, stride));
            const auto hx1 = gather(full_h_.data(), source_index), hx2 = gather(full_h_.data(), target_index);
            const auto vy1 = gather(full_v_.data(), source_index), vy2 = gather(full_v_.data(), target_index);
#elif defined(RING_NORMALIZE_TILE_BASE) || defined(RING_NORMALIZE_ARITHMETIC_CLASSES)
#ifdef RING_NORMALIZE_ARITHMETIC_CLASSES
            const auto source_base = arithmetic_tile_base(xy1);
            const auto target_base = arithmetic_tile_base(targetxy);
#else
            // xy1 and targetxy already contain x,y as adjacent positive
            // int16s. A single vpmaddwd forms each lane's x + 120*y index.
            const auto stride = splat(1 | (arch::W << 16));
            const auto source_base = gather(tile_base_.data(), _mm256_madd_epi16(xy1, stride));
            const auto target_base = gather(tile_base_.data(), _mm256_madd_epi16(targetxy, stride));
#endif
            auto hx1 = gather(hx_.data(), add(_mm256_and_si256(source_base, mask), _mm256_and_si256(sm, splat(1023))));
            auto hx2 = gather(hx_.data(), add(_mm256_and_si256(target_base, mask), _mm256_and_si256(tm, splat(1023))));
            auto vy1 = gather(vy_.data(), add(_mm256_srli_epi32(source_base, 16), _mm256_and_si256(_mm256_srli_epi32(sm, 10), splat(8191))));
            auto vy2 = gather(vy_.data(), add(_mm256_srli_epi32(target_base, 16), _mm256_and_si256(_mm256_srli_epi32(tm, 10), splat(8191))));
#else
            auto xc1 = gather(xc_.data(), ax), xc2 = gather(xc_.data(), bx);
            auto yc1 = gather(yc_.data(), ay), yc2 = gather(yc_.data(), by);
            auto hx1 = gather(hx_.data(), add(add(yc1, _mm256_and_si256(sm, splat(1023))), ax));
            auto hx2 = gather(hx_.data(), add(add(yc2, _mm256_and_si256(tm, splat(1023))), bx));
            auto vy1 =
                gather(vy_.data(),
                       add(add(xc1, _mm256_and_si256(_mm256_srli_epi32(sm, 10), splat(8191))), ay));
            auto vy2 =
                gather(vy_.data(),
                       add(add(xc2, _mm256_and_si256(_mm256_srli_epi32(tm, 10), splat(8191))), by));
#endif
            invalid = _mm256_cmpeq_epi32(
                _mm256_or_si256(_mm256_or_si256(hx1, hx2), _mm256_or_si256(vy1, vy2)), splat(-1));
            delay = add(add(_mm256_and_si256(_mm256_srli_epi32(hx1, 7), splat(2047)),
                                 _mm256_and_si256(_mm256_srli_epi32(hx2, 7), splat(2047))),
                             add(_mm256_and_si256(_mm256_srli_epi32(vy1, 10), ten),
                                 _mm256_and_si256(_mm256_srli_epi32(vy2, 10), ten)));

            ax = _mm256_andnot_si256(invalid, _mm256_and_si256(hx1, splat(127)));
            bx = _mm256_andnot_si256(invalid, _mm256_and_si256(hx2, splat(127)));
            ay = _mm256_andnot_si256(invalid, _mm256_and_si256(vy1, ten));
            by = _mm256_andnot_si256(invalid, _mm256_and_si256(vy2, ten));
            xa = _mm256_andnot_si256(invalid, _mm256_srli_epi32(hx1, 18));
            xb = _mm256_andnot_si256(invalid, _mm256_srli_epi32(hx2, 18));
            ya = _mm256_andnot_si256(invalid, _mm256_srli_epi32(vy1, 20));
            yb = _mm256_andnot_si256(invalid, _mm256_srli_epi32(vy2, 20));

            // A physical hop can succeed while its normalized port has no source/target role.
            const auto source_port=_mm256_srli_epi32(sm,23),target_port=_mm256_srli_epi32(tm,23);
            const auto unsupported=_mm256_or_si256(_mm256_cmpgt_epi32(source_port,splat(207)),
                                                    _mm256_cmpgt_epi32(target_port,splat(287)));
            invalid=_mm256_or_si256(invalid,unsupported);
            auto dx = sub(bx, ax), dy = sub(by, ay);
            auto xgap = _mm256_abs_epi32(sub(_mm256_and_si256(xb, ten), _mm256_and_si256(xa, ten)));
            auto ygap = _mm256_abs_epi32(
                sub(_mm256_and_si256(yb, splat(63)), _mm256_and_si256(ya, splat(63))));
            auto geo = add(delay, add(xgap, ygap));
            auto crossing = _mm256_and_si256(
                _mm256_cmpeq_epi32(_mm256_srli_epi32(_mm256_xor_si256(xa, xb), 10), splat(3)),
                _mm256_and_si256(_mm256_cmpeq_epi32(ya, yb),
                                 _mm256_cmpeq_epi32(_mm256_and_si256(ya, splat(64)), splat(0))));
            auto correction = _mm256_blendv_epi8(splat(-14), splat(14), _mm256_srai_epi32(dx, 31));
            auto both = _mm256_and_si256(_mm256_and_si256(xa, xb), splat(4 << 10));
            auto bands = _mm256_and_si256(_mm256_xor_si256(ya, yb), splat(0x380));
            auto detour = _mm256_and_si256(_mm256_cmpgt_epi32(both, splat(0)),
                                           _mm256_cmpgt_epi32(bands, splat(0)));
            auto sumx = add(ax, bx);
            auto det = _mm256_max_epi32(
                splat(0), sub(_mm256_min_epi32(sub(sumx, splat(150)), sub(splat(180), sumx)),
                              _mm256_abs_epi32(dx)));
            geo = add(geo, add(_mm256_and_si256(crossing, splat(292)),
                               _mm256_and_si256(detour, _mm256_srli_epi32(mul(det, 25), 1))));
#ifndef RING_CORE_GEOMETRY_ONLY
            _mm256_store_si256((__m256i *)(out.source_site + i), add(ax, mul(ay, 120)));
            _mm256_store_si256((__m256i *)(out.target_site + i), add(bx, mul(by, 120)));
#ifdef RING_FOREST_LUT_POSITION_CARRY
            _mm256_store_si256((__m256i *)(out.forest_position + i),
                               #ifdef RING_SPRINT_TERRAIN
                               sprint_terrain::prefix(ax,bx,crossing));
#else
                               forest_position_carry::weighted8(ax, bx));
#endif
#endif
            auto correction_valid = _mm256_and_si256(_mm256_cmpgt_epi32(_mm256_abs_epi32(dx), splat(9)),
                _mm256_cmpgt_epi32(_mm256_abs_epi32(dy), splat(11)));
            correction_valid = _mm256_andnot_si256(_mm256_or_si256(invalid,
                _mm256_or_si256(zero, _mm256_or_si256(crossing, _mm256_cmpgt_epi32(both, splat(0))))), correction_valid);
            _mm256_store_si256((__m256i *)(out.correction_valid + i), correction_valid);
#endif
            dx = add(dx, _mm256_and_si256(crossing, correction));
#ifndef COMPACT_VISITOR
            _mm256_store_si256((__m256i *)(out.dx + i), dx);
            _mm256_store_si256((__m256i *)(out.dy + i), dy);
            _mm256_store_si256((__m256i *)(out.geo + i), geo);
#endif
            auto sp = _mm256_andnot_si256(invalid,source_port);
#ifndef COMPACT_VISITOR
            _mm256_store_si256((__m256i *)(out.sp + i), sp);
#endif
            auto tp = _mm256_andnot_si256(invalid,target_port);
#ifdef COMPACT_VISITOR
            consume(i,sp,tp,dx,dy,geo,invalid,zero);
#else
            _mm256_store_si256((__m256i *)(out.tp + i), tp);
            _mm256_store_si256((__m256i *)(out.valid + i), _mm256_xor_si256(invalid, splat(-1)));
#endif
        }
        for (; i < n; i++) {
            const auto &q = rows[i].query;
            routing::Endpoint a{q.x1, q.y1, q.portid1}, b{q.x2, q.y2, q.portid2};
            int d = 0;
            out.zero[i] = (q.x1 == q.x2 && q.y1 == q.y2 && q.portid1 == q.portid2) ? -1 : 0;
            out.dx[i] = out.dy[i] = out.geo[i] = 0;
            bool valid = normalize(a, b, d);
            if (valid) {
                auto g = geometry.get(a.x, a.y, b.x, b.y, d);
                out.dx[i] = g.dx;
                out.dy[i] = g.dy;
                out.geo[i] = g.geo;
            }
#ifndef RING_CORE_GEOMETRY_ONLY
            out.source_site[i] = a.y * 120 + a.x;
            out.target_site[i] = b.y * 120 + b.x;
#ifdef RING_FOREST_LUT_POSITION_CARRY
            #ifdef RING_SPRINT_TERRAIN
            out.forest_position[i] = sprint_terrain::scalar_prefix(a.x,b.x,out.dx[i]);
#else
            out.forest_position[i] = forest_position_carry::weighted_scalar(a.x, b.x);
#endif
#endif
            out.correction_valid[i] = valid && !out.zero[i] && std::abs(out.dx[i]) >= 10 && std::abs(out.dy[i]) >= 12
                && out.dx[i] == b.x - a.x && !(a.x >= 76 && a.x < 90 && b.x >= 76 && b.x < 90);
#endif
            out.sp[i] = valid?a.p:0;
            out.tp[i] = valid?b.p:0;
            out.valid[i] = valid;
        }
    }
    inline bool normalize(routing::Endpoint &s, routing::Endpoint &t, int &delay) const {
        unsigned sm = source_[s.p], tm = target_[t.p];
        if ((sm >> 23) >= 208 || (tm >> 23) >= 288) return false;
#ifdef RING_NORMALIZE_FULL_HOP
        const auto sn = (sm & type_base_mask) + s.y * arch::W + s.x;
        const auto tn = (tm & type_base_mask) + t.y * arch::W + t.x;
        const uint32_t sx = full_h_[sn], sy = full_v_[sn], tx = full_h_[tn], ty = full_v_[tn];
#else
        uint32_t sx = hx_[yc_[s.y] + (sm & 1023) + s.x],
                 sy = vy_[xc_[s.x] + ((sm >> 10) & 8191) + s.y];
        uint32_t tx = hx_[yc_[t.y] + (tm & 1023) + t.x],
                 ty = vy_[xc_[t.x] + ((tm >> 10) & 8191) + t.y];
#endif
        if ((sx | sy | tx | ty) == UINT32_MAX)
            return false;
        s = {int(sx & 127), int(sy & 1023), int((sm >> 23) == 511 ? 0x7ffffffu : sm >> 23)};
        t = {int(tx & 127), int(ty & 1023), int((tm >> 23) == 511 ? 0x7ffffffu : tm >> 23)};
        delay = ((sx >> 7) & 2047) + ((sy >> 10) & 1023) + ((tx >> 7) & 2047) + ((ty >> 10) & 1023);
        return true;
    }
};
}
