#if REPAIR_NEAR_MODE == 0
#undef RING_ENDPOINT_LAZY120_FROZEN_WINNERS
#undef RING_ENDPOINT_LAZY120
#endif
#include "../tables/sprint_core_words.hpp"
#include "../components/corner-source/decoder.hpp"
#if defined(RING_CORE_NO_HORIZONTAL) && (!defined(RING_CORE_GEOMETRY_ONLY) || defined(RING_CORE_SPARSE_H) || defined(RING_CORE_H_RADIUS))
#error "Removing H requires core+geometry and no other H selection"
#endif
#if defined(RING_CORE_V_ONLY) && !defined(RING_CORE_NO_HORIZONTAL)
#error "The V-only candidate requires RING_CORE_NO_HORIZONTAL"
#endif
#if defined(RING_CORE_V_KX) && !defined(RING_CORE_GEOMETRY_ONLY)
#error "Early V transverse folding applies only to the core+geometry candidate"
#endif
#if defined(RING_CORE_H_RADIUS) && !defined(RING_CORE_GEOMETRY_ONLY)
#error "A reduced H radius applies only to the core+geometry candidate"
#endif
#if defined(RING_CORE_GEOMETRY_ONLY) && (defined(RING_ENDPOINT_ENVELOPE) || defined(RING_ENDPOINT_AXIS_LAZY56) || defined(RING_ENDPOINT_LAZY120) || defined(RING_PREFETCH_LEAD32) || defined(ACCURACY_DIAGNOSTICS) || defined(RING_FOREST_LUT_POSITION_CARRY))
#error "Core+geometry candidate cannot enable residual/endpoint diagnostic paths"
#endif
#if defined(RING_CORE_FUSED_DERIVE) && (!defined(RING_CORE_GEOMETRY_ONLY) || defined(RING_CORE_SPARSE_H) || defined(RING_PREFETCH_LEAD32))
#error "Fused derive requires the core+geometry model and its original V/H prefetch set"
#endif
#if defined(RING_CORE_FUSED_DERIVE) && defined(RING_STAGE_PROFILE)
#error "Separate normalize, derive and prefetch timings are unavailable for the fused schedule"
#endif
#if defined(RING_CORE_NO_PREFETCH) && (!defined(RING_CORE_GEOMETRY_ONLY) || defined(RING_CORE_FUSED_DERIVE) || defined(RING_CORE_SPARSE_H))
#error "Use the no-prefetch control only with the baseline core scheduling"
#endif
#if defined(RING_CSV_NORMALIZE_LAYOUT) && (!defined(CSV_IO_TWO_COLUMN_FAST) || defined(RING_CORE_FUSED_DERIVE) || defined(RING_CORE_SPARSE_H) || defined(RING_CORE_NO_PREFETCH) || defined(RING_STAGE_PROFILE) || defined(ACCURACY_DIAGNOSTICS) || defined(CSV_IO_INDEXED_BATCH) || defined(CSV_IO_WINDOW_MMAP) || defined(CSV_IO_DECIMAL_LUT))
#error "Use the direct CSV layout only with the two-column core baseline and its original prefetch schedule"
#endif
// 集成候选：V源派生、H联合字典与同值融合ML16。
#ifndef RING100_VCORE_HEADER
#define RING100_VCORE_HEADER "runtime/seed_chunks_vcore.hpp"
#endif
#include RING100_VCORE_HEADER
// A-fast无损字典资产候选；仅初始化横向元数据加载不同。
#include "runtime/hcore_load_fast/hcore.hpp"
#include "../components/endpoint/endpoint_gated.hpp"
#include "../components/endpoint/sprint_sparse_median.hpp"
#include "../components/endpoint/endpoint-exact.hpp"
#include "../architecture/core_data.hpp"
#include "../runtime/csv_io_packed_query.hpp"
#ifdef RING_ENDPOINT_ENVELOPE
#include "../components/endpoint/envelope_runtime.hpp"
#endif
#ifdef RING_ENDPOINT_AXIS_LAZY56
#if !defined(RING_ENDPOINT_ENVELOPE) || !defined(RING_ENDPOINT_ENVELOPE_Q64)
#error "axis56 is an addition to the registered Q64 candidate"
#endif
#include "../components/endpoint/axis_lazy56_runtime.hpp"
#endif
#if defined(RING_ENDPOINT_LAZY120_FROZEN_WINNERS) && !defined(RING_ENDPOINT_LAZY120)
#error "Frozen winners require the registered L120 model"
#endif
#ifdef RING_ENDPOINT_LAZY120
#if defined(RING_ENDPOINT_ENVELOPE) || defined(RING_ENDPOINT_AXIS_LAZY56)
#error "L120 replaces Q64/axis56; constructing both is not permitted"
#endif
#include "../components/endpoint/endpoint_lazy120_runtime.hpp"
#endif
#include "runtime/far_expand_plane/expand.hpp"
#include "runtime/corner_simd_fast.hpp"
#include "runtime/h_expand/expand.hpp"
#include <cstddef>
#include <type_traits>
static_assert(sizeof(hcorecost_fast::Entry) == sizeof(hcorecost::Entry), "H Entry size changed");
static_assert(alignof(hcorecost_fast::Entry) == alignof(hcorecost::Entry), "H Entry alignment changed");
static_assert(offsetof(hcorecost_fast::Entry, basecode) == offsetof(hcorecost::Entry, basecode), "H basecode offset changed");
static_assert(offsetof(hcorecost_fast::Entry, delta) == offsetof(hcorecost::Entry, delta), "H delta offset changed");
static_assert(std::is_same<decltype(hcorecost_fast::Entry::basecode), decltype(hcorecost::Entry::basecode)>::value, "H basecode type changed");
static_assert(std::is_same<decltype(hcorecost_fast::Entry::delta), decltype(hcorecost::Entry::delta)>::value, "H delta type changed");
static_assert(sizeof(const hcorecost_fast::Entry *) == sizeof(const hcorecost::Entry *), "Derived H pointer width changed");
static_assert(alignof(const hcorecost_fast::Entry *) == alignof(const hcorecost::Entry *), "Derived H pointer alignment changed");

#include "../components/endpoint/topology.hpp"
#include "derive.hpp"
#if 1
#include "displacement_dispatch.hpp"
#include "wire_axes.hpp"
#endif
#include "runtime/ring12.hpp"
#include "corner12.hpp"
#include "ring_packed_c.hpp"
#include "../components/endpoint/family_direct_runtime.hpp"
#pragma once
#include <immintrin.h>
#include <cstdint>
#include <cstddef>
namespace evaluate_cost {
inline int residual_slope[512],residual_margin[512],residual_lift[512],residual_branch[512];
template <class Batch>
inline size_t batch(const Batch &d, size_t n, const char *arena, const int *direct, int *out) {
    auto splat = [](int x) { return _mm256_set1_epi32(x); };
    auto add = [](__m256i a, __m256i b) { return _mm256_add_epi32(a, b); };
    auto sub = [](__m256i a, __m256i b) { return _mm256_sub_epi32(a, b); };
    auto mul = [](__m256i a, __m256i b) { return _mm256_mullo_epi32(a, b); };
    auto load = [](const uint32_t *p) { return _mm256_load_si256((const __m256i *)p); };
    auto bit = [&](__m256i flags, int b) {
        return _mm256_cmpeq_epi32(_mm256_and_si256(flags, splat(b)), splat(b));
    };
    size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        auto m0 = load(d.m0 + i), m1 = load(d.m1 + i), vo = load(d.v + i), ho = load(d.h + i),
             so = load(d.s + i);
        auto flags = _mm256_srli_epi32(m1, 24), ky = _mm256_and_si256(m1, splat(255)),
             kx = _mm256_and_si256(_mm256_srli_epi32(m1, 8), splat(255));
        auto extra = _mm256_and_si256(_mm256_srli_epi32(m1, 16), splat(255));
        auto ys = bit(flags, 16), corner = bit(flags, 1), zero = bit(flags, 2);
        auto active = _mm256_andnot_si256(zero, splat(-1));
        auto e = _mm256_mask_i32gather_epi32(splat(0), (const int *)arena, vo, active, 1);
        auto hmask = _mm256_and_si256(active, _mm256_cmpgt_epi32(ho, splat(0))),
             smask = _mm256_and_si256(active, _mm256_cmpgt_epi32(so, splat(0)));
        auto h = _mm256_mask_i32gather_epi32(splat(0), (const int *)arena, ho, hmask, 1);
        auto far_mask = _mm256_andnot_si256(corner, active);
        auto pair = _mm256_srli_epi32(e, 28);
        auto index = add(pair, _mm256_and_si256(ys, splat(16)));
        auto costs = _mm256_mask_i32gather_epi32(splat(0),
            (const int *)family_direct::pair_costs.data(), index, far_mask, 4);
        auto d1 = _mm256_and_si256(_mm256_srli_epi32(e, 10), splat(511));
        auto d2 = _mm256_and_si256(_mm256_srli_epi32(e, 19), splat(511));
        auto fast = mul(ky, _mm256_blendv_epi8(splat(127), splat(125), ys));
        auto slow1 = sub(mul(ky, _mm256_and_si256(costs, splat(255))), d1);
        auto slow2 = sub(mul(ky, _mm256_srli_epi32(costs, 8)), d2);
        auto ans = _mm256_min_epi32(fast, _mm256_min_epi32(slow1, slow2));
        ans = add(ans, add(add(_mm256_and_si256(e, splat(1023)), splat(39)), mul(kx, splat(125))));
        auto residual_v=ans;
        auto residual_min=_mm256_min_epi32(fast,_mm256_min_epi32(slow1,slow2));
        auto residual_max=_mm256_max_epi32(fast,_mm256_max_epi32(slow1,slow2));
        auto residual_margin=sub(sub(add(add(fast,slow1),slow2),residual_max),add(residual_min,residual_min));
        auto residual_slope=_mm256_blendv_epi8(splat(127),splat(125),ys);
        auto residual_w1=_mm256_and_si256(_mm256_cmpgt_epi32(fast,slow1),_mm256_xor_si256(_mm256_cmpgt_epi32(slow1,slow2),splat(-1)));
        auto residual_w2=_mm256_cmpgt_epi32(_mm256_min_epi32(fast,slow1),slow2);
        residual_slope=_mm256_blendv_epi8(residual_slope,_mm256_and_si256(costs,splat(255)),residual_w1);
        residual_slope=_mm256_blendv_epi8(residual_slope,_mm256_srli_epi32(costs,8),residual_w2);
        auto hb = _mm256_and_si256(h, splat(4095)),
             hc = _mm256_and_si256(_mm256_srli_epi32(h, 12), splat(15)),
             hd = _mm256_and_si256(_mm256_srli_epi32(h, 16), splat(255));
        auto hcost = add(splat(125), hc);
        auto hp = _mm256_min_epi32(add(hb, mul(kx, splat(125))),
                                   add(sub(hb, add(hd, hd)), mul(kx, hcost)));
        auto residual_lift=_mm256_and_si256(hmask,_mm256_max_epi32(splat(0),sub(hp,residual_v)));
        auto residual_branch=_mm256_and_si256(_mm256_cmpgt_epi32(residual_lift,splat(0)),splat(1));
        residual_branch=_mm256_blendv_epi8(residual_branch,splat(2),corner);
        ans = _mm256_blendv_epi8(ans, _mm256_max_epi32(ans, hp), hmask);
        ans = _mm256_blendv_epi8(ans, _mm256_and_si256(_mm256_srlv_epi32(e, so), splat(4095)), corner);
        auto dm = _mm256_and_si256(active, bit(flags, 4));
        if (!_mm256_testz_si256(dm, dm)) {
            auto di = add(mul(extra, splat(288)), _mm256_srli_epi32(m0, 16));
            auto dv = _mm256_mask_i32gather_epi32(splat(0), direct, di, dm, 4);
            residual_branch=_mm256_blendv_epi8(residual_branch,splat(3),_mm256_and_si256(dm,_mm256_cmpgt_epi32(ans,dv)));
            ans = _mm256_blendv_epi8(ans, _mm256_min_epi32(ans, dv), dm);
        }
        ans = _mm256_max_epi32(splat(0), add(ans, _mm256_and_si256(m0, splat(65535))));
        ans = _mm256_andnot_si256(zero, ans);
        auto residual_na=_mm256_or_si256(corner,zero);
        residual_slope=_mm256_blendv_epi8(residual_slope,splat(-1),residual_na);
        residual_margin=_mm256_andnot_si256(residual_na,residual_margin);
        residual_lift=_mm256_andnot_si256(residual_na,residual_lift);
        residual_branch=_mm256_blendv_epi8(residual_branch,splat(4),zero);
        _mm256_storeu_si256((__m256i*)(evaluate_cost::residual_slope+i),residual_slope);
        _mm256_storeu_si256((__m256i*)(evaluate_cost::residual_margin+i),residual_margin);
        _mm256_storeu_si256((__m256i*)(evaluate_cost::residual_lift+i),residual_lift);
        _mm256_storeu_si256((__m256i*)(evaluate_cost::residual_branch+i),residual_branch);
        _mm256_storeu_si256((__m256i *)(out + i), ans);
    }
    return i;
}
}

#include "../model/fast_geometry.hpp"
#include <sys/mman.h>
#include <sys/resource.h>
#include <unistd.h>
#include <immintrin.h>
#include <time.h>
#include <cstring>
#include <string>
#include <fstream>
#include <iostream>
#include <iomanip>
#include <memory>
#include <chrono>
#include <algorithm>
#include <cmath>
#include "../components/forest/learned-a-fast.hpp"
#include "../components/forest/fitted_model.hpp"
#include "../components/exact-speed/forest-fused.hpp"
#include "../components/exact-speed2/feature-site.hpp"
#include "../components/exact-speed2/site-word.hpp"
#include "runtime/site-pipeline.hpp"
#include "runtime/scalar_details.hpp"
#include "../runtime/query_group.hpp"
#ifdef ACCURACY_DIAGNOSTICS
#include "../../tools/diagnose_accuracy.hpp"
#endif
static double cpu_now() {
    timespec t;
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t);
    return t.tv_sec + 1e-9 * t.tv_nsec;
}
template <class T> struct HugeArray {
    T *data = nullptr;
    size_t count = 0, bytes = 0;
    void allocate(size_t n) {
        count = n;
        bytes = ((n * sizeof(T) + 2097151) / 2097152) * 2097152;
        data = (T *)compact_arena::allocate(bytes);
        if (data == MAP_FAILED)
            throw std::runtime_error("allocation failed");
        madvise(data, bytes, MADV_HUGEPAGE);
    }
    void read(const std::string &path, size_t n) {
        allocate(n);
        FILE *f = fopen(path.c_str(), "rb");
        if (!f)
            throw std::runtime_error("missing " + path);
        size_t got = fread(data, sizeof(T), n, f);
        fclose(f);
        if (got != n)
            throw std::runtime_error("short " + path);
    }
    ~HugeArray() {}
};
struct Derived {
    const corecost::Entry *v = nullptr;
    const hcorecost_fast::Entry *h = nullptr;
    uint32_t vs = 0; // Corner u12 shift, 0/4 bits; no slope pointer.
    uint16_t geo = 0, target = 0;
    uint8_t ky = 0, kx = 0, extra = 0, flags = 0;
    enum : uint8_t { CORNER = 1, ZERO = 2, DIRECT = 4, XSIGN = 8, YSIGN = 16 };
};
static_assert(sizeof(Derived) == 32, "compact derived record");
static constexpr int cy[2][8] = {{127, 128, 129, 132, 134, 135, 135, 135},
                                 {125, 130, 132, 133, 134, 135, 135, 135}};
static constexpr int cx[2][8] = {{125, 126, 127, 128, 133, 134, 134, 134},
                                 {125, 129, 131, 132, 133, 134, 135, 135}};
int main(int argc, char **argv) {
    try {
        std::cerr << std::setprecision(12);
        std::string in, out, graph, model, corner;
#ifdef ACCURACY_DIAGNOSTICS
        std::string diagnostic_path;
#endif
#ifndef RING_BATCH_ROWS
#define RING_BATCH_ROWS 256
#endif
        constexpr int batchsize = RING_BATCH_ROWS;
#ifdef RING_CSV_NORMALIZE_LAYOUT
        static_assert(batchsize <= csv_io::NormalizeLayout::capacity, "CSV fast layout must fit reader scratch");
#endif
        static_assert(batchsize >= 8 && batchsize <= 512 && batchsize % 8 == 0,
                      "Query batches must fit fixed scratch arrays and AVX2 lanes");
#ifdef ACCURACY_DIAGNOSTICS
        static_assert(batchsize <= 256, "Accuracy diagnostics support batches of up to 256 rows");
#endif
        for (int i = 1; i < argc; i++) {
            std::string a = argv[i];
            auto value = [&]() {
                if (i + 1 >= argc)
                    throw std::runtime_error("missing value for " + a);
                return std::string(argv[++i]);
            };
            if (a == "-in")
                in = value();
            else if (a == "-out")
                out = value();
            else if (a == "--graph")
                graph = value();
            else if (a == "--model")
                model = value();
            else if (a == "--corner")
                corner = value();
#ifdef ACCURACY_DIAGNOSTICS
            else if (a == "--diagnostics")
                diagnostic_path = value();
#endif
            else
                throw std::runtime_error("unknown option " + a);
        }
        if (in.empty() || out.empty())
            throw std::runtime_error("usage: estimate -in requests.csv -out result.csv");
        sprint_terrain::initialize_runtime_table();
        char binary_path[4096];
        ssize_t binary_length = readlink("/proc/self/exe", binary_path, sizeof(binary_path) - 1);
        std::string executable = binary_length > 0 ? std::string(binary_path, size_t(binary_length))
                                                   : std::string(argv[0]);
        auto slash = executable.find_last_of('/');
        std::string assets =
            (slash == std::string::npos ? std::string(".") : executable.substr(0, slash)) +
            "/assets";
        if (graph.empty())
            graph = assets;
        if (model.empty())
            model = assets;
        if (corner.empty())
            corner = assets + "/corner_core36_h48_q4_pruned_none_packed.pack.xz";
        if (!__builtin_cpu_supports("avx2"))
            throw std::runtime_error("AVX2 is required for architecture expansion");
        double start = cpu_now();
        auto wallstart = std::chrono::steady_clock::now();
        compact_arena::Storage arena(2048ull << 20);
        corepack::Tables vcore;
        vcore.load(graph, "_q2", false);
        double vload = cpu_now();
#ifndef RING_CORE_V_ONLY
        hcorepack_fast::Tables hcore;
        hcore.load(model, 48, 4, false, true);
        double hload = cpu_now();
        HugeArray<uint8_t> c;
        c.allocate(corner12::PACKED_BYTES + corner12::GUARD_BYTES);
#ifdef CORNER12_AUDIT
        corner12::load_expand<true>(model + "/corner_core36_q2_r12_escape.pack",vcore,hcore,c.data);
#else
        corner12::load_expand<false>(model + "/corner_core36_q2_r12_escape.pack",vcore,hcore,c.data);
#endif
        double cload = cpu_now();
#ifdef RING_CORE_NO_HORIZONTAL
        // The original 48-row-radius core is required until corner decoding is complete.
        for (auto &plane : hcore.value)
            sprint_storage::CoreWords().swap(plane);
#endif
#else
        const double hload = vload, cload = vload;
#endif
        double vexpand = 0, hexpand = 0;
        corecost_plane::Tables v;
        for (int sign = 0; sign < 2; sign++) {
            double tick = cpu_now();
            v.expand_sign(vcore, sign,
                          "");
            vcore.release_sign(sign);
            vexpand += cpu_now() - tick;
        }
#ifndef RING_CORE_NO_HORIZONTAL
        hcorecost_fast::Tables h;
        for (int sign = 0; sign < 2; ++sign) {
            double tick = cpu_now();
            h.expand_sign(hcore, sign, 36);
            sprint_storage::CoreWords().swap(hcore.value[sign]);
            hexpand += cpu_now() - tick;
        }
#endif
#ifndef RING_CORE_V_ONLY
        // Reuse baseline ordering: release V/H cores before ring loading.
        HugeArray<uint8_t> ring;
        ring.allocate(ring12::PACKED_BYTES + ring12::PADDING_BYTES);
        double ring_start = cpu_now();
        ring12_packed_c::load(model + "/ring-phase12.pack",c.data,ring.data);
        std::cerr << "ring_load_cpu_s=" << cpu_now()-ring_start << "\n";
#endif
        // RING_PHASE_AUDIT_COMPARE_SEPARATE
        if (compact_arena::used >= (size_t(1) << 31))
            throw std::runtime_error("ring arena exceeds nonnegative i32 offsets");
        std::cerr << "startup_cpu_s far_load=" << vload - start << " h_load=" << hload - vload
                  << " corner=" << cload - hload << " far_expand=" << vexpand
                  << " h_expand=" << hexpand << "\n";
        std::cerr << "model_arena_bytes=" << compact_arena::used << "\n";
        fast_hop_transpose::Topology topo(coredata::srcmap, coredata::dstmap);
        csv_io::PortMap ports(arch::names);
        std::array<int, 208 * 288> direct32;
        std::copy(std::begin(coredata::direct), std::end(coredata::direct), direct32.begin());
#ifndef RING_CORE_GEOMETRY_ONLY
        endpoint_distill::Features features;
        packed_geometry::Tables correction_geometry;
        auto corrections = v7_endpoint::load(graph + "/endpoint-median.bin", features.groups * 288);
        if (features.buckets != 1) throw std::runtime_error("endpoint gather requires one bucket");
        const uint32_t correction_sentinel = uint32_t(corrections.size());
        sprint_median::Quadrants compact_median(features.class_ids(),corrections.data(),features.groups);
        endpoint_gated::Classes gated(features.class_ids(), 8 * arch::W * arch::H,
                                      corrections.data(), features.groups);
        #ifdef RING_MEDIAN_PREP
        std::vector<int> correction_bases(gated.ids.size());
        for (size_t i = 0; i < gated.ids.size(); ++i)
            correction_bases[i] = gated.ids[i] ? (gated.ids[i]-1)*288 : correction_sentinel;
        corrections.resize(corrections.size() + 288 + 4, 0);
#else
        corrections.resize(corrections.size() + 4, 0);
#endif
        std::array<int, 512> correction_any{};
        std::array<uint32_t, 512> correction_source{}, correction_target{};
        dual150::Context residual_context(features.class_ids(),features.groups,gated.ids.data());
#ifdef RING_ENDPOINT_ENVELOPE
        const double envelope_start=cpu_now();
        endpoint_envelope::Tables envelope([&](int source,int dx,int dy,int target) {
            return corner12::read(c.data,((size_t(source)*73+size_t(dx+36))*73+size_t(dy+36))*288+size_t(target));
        },residual_context);
        std::cerr << "endpoint_envelope_init_cpu_s=" << cpu_now()-envelope_start
                  << " endpoint_envelope_bytes=" << envelope.data_bytes()
                  << " endpoint_envelope_min_checks=" << envelope.minimum_checks
                  << " endpoint_envelope_shapes=" << endpoint_envelope::SHAPES
                  << " endpoint_envelope_q2=" << int(endpoint_envelope::QUANTIZED)
                  << " endpoint_envelope_signed_min=" << envelope.signed_min
                  << " endpoint_envelope_signed_max=" << envelope.signed_max << "\n";
#endif
#ifdef RING_ENDPOINT_AXIS_LAZY56
        const double axis_start=cpu_now();
        endpoint_axis56::Tables axis56(c.data,residual_context);
        std::cerr << "endpoint_axis56_init_cpu_s=" << cpu_now()-axis_start
                  << " endpoint_axis56_bytes=" << axis56.data_bytes()
                  << " endpoint_axis56_min_checks=" << axis56.minimum_checks
                  << " endpoint_axis56_shapes=" << endpoint_axis56::SHAPES << "\n";
#endif
#ifdef RING_ENDPOINT_LAZY120
        const double lazy120_start=cpu_now();
        endpoint_lazy120::Tables lazy120(c.data,residual_context);
        std::cerr << "endpoint_lazy120_init_cpu_s=" << cpu_now()-lazy120_start
                  << " endpoint_lazy120_bytes=" << lazy120.data_bytes()
                  << " endpoint_lazy120_min_checks=" << lazy120.minimum_checks
                  << " endpoint_lazy120_shapes=" << endpoint_lazy120::SHAPES << "\n";
#endif
        // 四个源方向共264000个site，所有字段原本均为16bit；运行时不读额外资产。
        std::vector<uint32_t> source_word_cache;
#ifdef RING_NO_SOURCE_WORDS
        static_assert(dual150::feature_slot<compact_forest4::Model,47>()<0 &&
                      dual150::feature_slot<compact_forest4::Model,51>()<0,
                      "source words are required by the selected model");
#else
        source_word_cache.resize(4*arch::W*arch::H);
        for(size_t i=0;i<source_word_cache.size();++i) {
            int change=residual_context.profile[residual_context.class_ids[i]].change_mask;
            if(change<0||change>65535)throw std::runtime_error("source change mask overflow");
            source_word_cache[i]=uint32_t(gated.ids[i])|(uint32_t(change)<<16);
        }
#endif
        std::array<uint32_t,512> source_feature_words{};
#endif
#ifdef RING_STAGE_PROFILE
        ring_stage_profile::capture_start();
#endif
        double initialized = cpu_now();
        rusage usage_init;
        getrusage(RUSAGE_SELF, &usage_init);
        std::vector<csv_io::Row> batch(batchsize);
        derive_offsets::PackedBatch offsets;
#ifdef RING_CORE_SPARSE_H
        fused_pipeline::SparseHorizontalRows<batchsize> horizontal_rows;
#endif
        std::vector<int> values(batchsize);
        uint64_t rows = 0, sum = 0, invalid = 0;
        const uint32_t v0 = compact_arena::offset(v.desc[0].data()), v1 = compact_arena::offset(v.desc[1].data());
#ifdef RING_CORE_NO_HORIZONTAL
        constexpr uint32_t h0 = 0, h1 = 0;
#else
        const uint32_t h0 = compact_arena::offset(h.value[0].data()), h1 = compact_arena::offset(h.value[1].data());
#endif
#ifdef RING_CORE_V_ONLY
        constexpr uint32_t corner_offset = 0, ring_offset = 0;
#else
        const uint32_t corner_offset = compact_arena::offset(c.data), ring_offset = compact_arena::offset(ring.data);
#endif
#ifdef RING_CORE_FUSED_DERIVE
        fast_hop_transpose::Topology::CoreTile normalized;
        auto prefetch_core_row = [&](size_t row) {
            __builtin_prefetch(compact_arena::base + offsets.v[row], 0, 3);
#if !defined(RING_NO_SHIFT_PREFETCH) && !defined(RING_CORE_V_ONLY)
            __builtin_prefetch(compact_arena::base + offsets.s[row], 0, 3);
#endif
#ifndef RING_CORE_NO_HORIZONTAL
            __builtin_prefetch(compact_arena::base + offsets.h[row], 0, 3);
#endif
        };
#else
        fast_hop_transpose::Topology::Batch normalized;
#endif
        #if 1
        displacement_dispatch::Tables dispatch(v0,v1,h0,h1,corner_offset,ring_offset);
        wire_axes::Tables fast_axes(v0,v1,h0,h1,corner_offset,ring_offset);
#endif
        auto derive = [&](const csv_io::Query &q, size_t i) {
            Derived d;
            if (q.x1 == q.x2 && q.y1 == q.y2 && q.portid1 == q.portid2) {
                d.flags = Derived::ZERO;
                return d;
            }
            if (!normalized.valid[i]) {
                ++invalid;
                d.flags = Derived::ZERO;
                return d;
            }
            int dx = normalized.dx[i], dy = normalized.dy[i];
            d.geo = normalized.geo[i];
            int src = normalized.sp[i], dst = normalized.tp[i];
            d.target = dst;
            int ax = std::abs(dx), ay = std::abs(dy), xs = dx < 0, ys = dy < 0;
            d.flags = (xs ? Derived::XSIGN : 0) | (ys ? Derived::YSIGN : 0);
            d.ky = ay / 12;
            d.kx = ax / 10;
#ifndef RING_CORE_V_ONLY
            if (ax <= 36 && ay <= 36) {
                d.flags |= Derived::CORNER;
                size_t ci = ((size_t(src) * 73 + dx + 36) * 73 + dy + 36) * 288 + dst;
                d.v = (const corecost::Entry *)((const uint8_t *)c.data + ring12::byte_offset(ci));
                d.vs = ring12::shift(ci);
            } else if (ring_v48::active(dx, dy)) {
                d.flags |= Derived::CORNER;
                size_t ri = ring_v48::index(src, dx, dy, dst);
                d.v = (const corecost::Entry *)(ring.data + ring12::byte_offset(ri));
                d.vs = ring12::shift(ri);
            } else
#endif
            {
                d.extra = ax >= 70 ? ax / 10 - 6 : 0;
#ifdef RING_CORE_V_KX
                const int x = v_transverse_fold::signed_x(dx, d.kx, ax % 10);
                const size_t vi = ((size_t(src) * v_transverse_fold::columns + (x + v_transverse_fold::radius))
                                   * 12 + ay % 12) * 288 + dst;
#else
                int x = dx;
                if (d.extra)
                    x = (60 + ax % 10) * (dx < 0 ? -1 : 1);
                size_t vi = ((size_t(src) * 139 + x + 69) * 12 + ay % 12) * 288 + dst;
#endif
                d.v = (const corecost::Entry *)(v.desc[ys].data() + vi * 4);
#ifndef RING_CORE_NO_HORIZONTAL
                if (ay <= h.radius)
                    d.h =
                        h.value[xs].data() +
                        ((size_t(src) * (2 * h.radius + 1) + dy + h.radius) * 10 + ax % 10) * 288 +
                        dst;
#endif
            }
            if (dx == 0 && dy == 0) {
                d.flags |= Derived::DIRECT;
                d.extra = src;
            }
            return d;
        };
        auto estimate = [&](const Derived &d) {
            if (d.flags & Derived::ZERO)
                return 0;
            int ans;
#ifndef RING_CORE_V_ONLY
            if (d.flags & Derived::CORNER)
                ans = ring12::read_scalar(d.v, d.vs);
            else
#endif
            {
                ans = v.evaluate(d.v, 0, d.target, (d.flags & Derived::YSIGN) != 0, d.kx, d.ky);
#ifndef RING_CORE_NO_HORIZONTAL
                if (d.h) {
                    int xs = (d.flags & Derived::XSIGN) != 0;
                    auto e = *d.h;
                    int b = e.basecode & 4095, ci = e.basecode >> 12;
                    int hp = std::min(b + d.kx * 125, b - 2 * int(e.delta) + d.kx * (125 + ci));
                    ans = std::max(ans, hp);
                }
#endif
            }
            if (d.flags & Derived::DIRECT)
                ans = std::min(ans, int(coredata::direct[d.extra * 288 + d.target]));
            return std::max(0, ans + d.geo);
        };
        {
            csv_io::Reader input(in.c_str(),REPAIR_IO_MIB*1024*1024);
            csv_io::Writer output(out.c_str(),REPAIR_IO_MIB*1024*1024);
            output.reserve_for_input(in.c_str());
#ifdef ACCURACY_DIAGNOSTICS
            accuracy_diagnostics::Writer diagnostics(diagnostic_path);
#endif
            size_t n;
#ifdef RING_STAGE_PROFILE
            uint64_t profile_batch=0;
            for (;;) {
                ring_stage_profile::Probe profile(profile_batch++,31);
                n=input.next_batch_fast(batch.data(),batchsize,ports);
                if(!n)break;
                profile.mark(ring_stage_profile::Read,n);
#elif defined(RING_CSV_NORMALIZE_LAYOUT)
            csv_io::NormalizeLayout query_layout,grouped_layout,projected_layout;
            alignas(32) unsigned group_order[512];
            alignas(32) int original_values[512];
            while ((n = input.next_batch_layout(batch.data(), batchsize, ports, query_layout))) {
#else
            while ((n = input.next_batch_fast(batch.data(), batchsize, ports))) {
#endif
                const size_t input_count=n;
                const bool projected=topo.project_layout(query_layout,projected_layout,n);
                if(projected)n=(n+7)&~size_t(7);
                const bool grouped=projected && query_group::arrange_projected(projected_layout,grouped_layout,n,group_order);
                const auto& compute_layout=grouped?grouped_layout:query_layout;
                bool ready=false;
                if(!ready && grouped)ready=topo.projected_grouped(compute_layout,n,normalized,[&](auto far_tag,size_t first,__m256i dx,__m256i dy,__m256i sp,__m256i tp,__m256i geo,__m256i eligible,
                          __m256i si,__m256i ti,__m256i near,__m256i prefix,__m256i phase) {
                    const auto ybin=decltype(far_tag)::value?
                        fast_axes.run8<true>(dx,dy,sp,tp,geo,offsets,first):fast_axes.run8(dx,dy,sp,tp,geo,offsets,first);
                    for(size_t k=first;k<first+8;k++)
                        __builtin_prefetch(compact_arena::base+offsets.v[k],0,2);
                    if constexpr(!decltype(far_tag)::value) {
                    auto hmask=_mm256_cmpgt_epi32(_mm256_load_si256((const __m256i*)(offsets.h+first)),_mm256_setzero_si256());
                    unsigned hp=_mm256_movemask_ps(_mm256_castsi256_ps(hmask));
                    while(hp){__builtin_prefetch(compact_arena::base+offsets.h[first+__builtin_ctz(hp)],0,3);hp&=hp-1;}
                    }
                    auto base=decltype(far_tag)::value?
                        _mm256_add_epi32(_mm256_mullo_epi32(prefix,_mm256_set1_epi32(144)),_mm256_srli_epi32(_mm256_sub_epi32(ybin,_mm256_set1_epi32(144)),1)):
                        _mm256_add_epi32(_mm256_mullo_epi32(prefix,_mm256_set1_epi32(432)),ybin);
                    _mm256_store_si256((__m256i*)(normalized.forest_position+first),_mm256_add_epi32(_mm256_slli_epi32(base,4),phase));
                    _mm256_storeu_si256((__m256i*)(correction_any.data()+first),compact_median.resolve8(dx,dy,sp,tp,eligible,si,ti));
                },compact_median);
                if (!ready) {
#ifdef RING_CORE_FUSED_DERIVE
                // Only the packed offsets live past each tile. The writer and
                // evaluator still consume the same complete batch in input order.
                const size_t vectorized = n / 8 * 8;
                for (size_t first = 0; first < vectorized; first += 8) {
                    topo.normalize_batch(batch.data() + first, 8, normalized);
                    derive_offsets::batch(normalized, 8, offsets, v0, v1, 0, 0,
                                          h0, h1, corner_offset, ring_offset, first);
                    for (size_t lane = 0; lane < 8; ++lane) prefetch_core_row(first + lane);
                }
                if (vectorized < n)
                    topo.normalize_batch(batch.data() + vectorized, n - vectorized, normalized);
                const size_t normalized_first = vectorized;
#else
#ifdef RING_CSV_NORMALIZE_LAYOUT
                topo.normalize_batch(batch.data(), n, normalized, query_layout);
#else
                topo.normalize_batch(batch.data(), n, normalized);
#endif
#ifdef RING_STAGE_PROFILE
                profile.mark(ring_stage_profile::Normalize,n);
#endif
                #ifdef RING_DISPLACEMENT_DISPATCH
                size_t vectorized = dispatch.run(normalized,n,offsets);
#else
                size_t vectorized = derive_offsets::batch(
                    normalized, n, offsets, v0, v1, 0, 0, h0, h1, corner_offset, ring_offset);
#endif
                constexpr size_t normalized_first = 0;
#endif
                for (size_t i = vectorized; i < n; i++) {
                    auto d = derive(batch[i].query, i - normalized_first);
                    offsets.v[i] = d.v ? compact_arena::offset(d.v) : 0;
#ifndef RING_CORE_V_ONLY
                    offsets.s[i] = d.vs;
#endif
#ifndef RING_CORE_NO_HORIZONTAL
                    offsets.h[i] = d.h ? compact_arena::offset(d.h) : 0;
#endif
                    std::memcpy(offsets.m0 + i, &d.geo, 4);
                    std::memcpy(offsets.m1 + i, &d.ky, 4);
#ifdef RING_CORE_FUSED_DERIVE
                    prefetch_core_row(i);
#endif
                }
#ifdef RING_STAGE_PROFILE
                profile.mark(ring_stage_profile::Derive,n);
#endif
#ifdef RING_MEDIAN_PREP
                for (size_t i = 0; i < n; ++i) {
                    __builtin_prefetch(compact_arena::base + offsets.v[i], 0, 3);
                    __builtin_prefetch(compact_arena::base + offsets.h[i], 0, 3);
                }
#endif
#ifndef RING_CORE_GEOMETRY_ONLY
#ifdef RING_NO_SOURCE_WORDS
                size_t correction_vectorized = endpoint_gated::addresses<arch::W * arch::H>(
                    normalized, n,
#ifdef RING_MEDIAN_PREP
                    correction_bases.data(), corrections.data(),
#else
                    gated.ids.data(),
#endif
                    correction_sentinel,
                    correction_source.data(), correction_target.data(), correction_any.data());
#else
                size_t correction_vectorized = fused_site::addresses<arch::W * arch::H>(
                    normalized, n, gated.ids.data(),source_word_cache.data(), correction_sentinel,
                    correction_source.data(), correction_target.data(), correction_any.data(),source_feature_words.data());
#endif
                for (size_t i = correction_vectorized; i < n; i++) {
                    size_t a = correction_sentinel, b = a;
                    correction_any[i] = 0;
                    if (normalized.correction_valid[i]) {
                        int quadrant = (normalized.dx[i] < 0) | ((normalized.dy[i] < 0) << 1);
                        int bucket = features.bucket(normalized.dx[i], normalized.dy[i]);
                        a = features.site_index(normalized.source_site[i], normalized.sp[i], quadrant, false, bucket);
                        b = features.site_index(normalized.target_site[i], normalized.tp[i], quadrant, true, bucket);
                        bool first_nonzero = gated.nonzero[a / 288], last_nonzero = gated.nonzero[b / 288];
                        correction_any[i] = first_nonzero || last_nonzero;
                        if (!first_nonzero) a = correction_sentinel;
                        if (!last_nonzero) b = correction_sentinel;
                    }
                    correction_source[i] = a; correction_target[i] = b;
                }
#endif
#ifdef RING_STAGE_PROFILE
                profile.mark(ring_stage_profile::CorrectionAddresses,n);
#endif
#ifdef RING_PREFETCH_LEAD32
                ring_prefetch_lead32::warmup(n,[&](size_t i) {
                    ring_prefetch_lead32::row(offsets,i,compact_arena::base,
                        corrections.data(),correction_source.data(),correction_target.data());
                });
#elif !defined(RING_CORE_FUSED_DERIVE) && !defined(RING_CORE_NO_PREFETCH) && !defined(RING_MEDIAN_PREP)
                for (size_t i = 0; i < n; i++) {
#ifndef RING_CORE_GEOMETRY_ONLY
                    size_t a = correction_source[i], b = correction_target[i];
                    __builtin_prefetch(corrections.data() + a, 0, 3);
                    __builtin_prefetch(corrections.data() + b, 0, 3);
#endif
                    __builtin_prefetch(compact_arena::base + offsets.v[i], 0, 3);
#if !defined(RING_NO_SHIFT_PREFETCH) && !defined(RING_CORE_V_ONLY)
                    __builtin_prefetch(compact_arena::base + offsets.s[i], 0, 3);
#endif
#if !defined(RING_CORE_SPARSE_H) && !defined(RING_CORE_NO_HORIZONTAL)
                    __builtin_prefetch(compact_arena::base + offsets.h[i], 0, 3);
#endif
                }
#ifdef RING_CORE_SPARSE_H
                horizontal_rows.prepare(offsets, vectorized, compact_arena::base);
#endif
#endif
#ifdef RING_SCALAR_MAIN
                // Fetch independent scalar addresses before the SIMD score stage.
                // Guard offset zero has an allocated zero-filled page for inactive rows.
                for (size_t i = 0; i < vectorized; ++i) {
                    std::memcpy(&offsets.fetched_v[i], compact_arena::base + offsets.v[i], 4);
                    std::memcpy(&offsets.fetched_h[i], compact_arena::base + offsets.h[i], 4);
                }
#endif
#ifdef RING_STAGE_PROFILE
                profile.mark(ring_stage_profile::Prefetch,n);
#endif
                }
#if defined(RING_CORE_SPARSE_H) || defined(RING_CORE_NO_HORIZONTAL)
                size_t evaluated=fused_pipeline::core_batch<false>(
                    offsets,n,compact_arena::base,direct32.data(),values.data(),sum);
#ifdef RING_CORE_SPARSE_H
                horizontal_rows.apply(offsets,compact_arena::base,values.data(),sum);
#endif
#elif defined(RING_CORE_GEOMETRY_ONLY)
                size_t evaluated=fused_pipeline::core_batch(
                    offsets,n,compact_arena::base,direct32.data(),values.data(),sum);
#else
                if(!ready)for(size_t i=0;i<n;++i){
                    unsigned ss=normalized.source_site[i],ts=normalized.target_site[i];int ay=std::abs(normalized.dy[i]);
                    int phase=ss<66000&&ts<66000?4*((ss/120%100)/25)+((ts/120%100)/25):0;
                    int y=(ay>42)+(ay>48)+(ay>59)+(ay>71)+(ay>94);
                    normalized.forest_position[i]=(normalized.forest_position[i]*432+y*72)*16+phase;
                }
                auto consume=[&](auto tag){return fused_pipeline::batch<compact_forest4::Model,decltype(tag)::value>(
                    residual_context,normalized,offsets,n,compact_arena::base,direct32.data(),
                    correction_any.data(),correction_source.data(),correction_target.data(),
                    corrections.data(),source_feature_words.data(),values.data(),sum,grouped?compute_layout.span_rows:0); };
                size_t evaluated=ready?consume(std::true_type{}):consume(std::false_type{});
#endif
                // 最后不足八题使用相同base、特征与已选择的残差模型。
                for(size_t i=evaluated;i<n;++i) {
                    Derived d;
                    d.v=(const corecost::Entry*)(compact_arena::base+offsets.v[i]);
#ifndef RING_CORE_NO_HORIZONTAL
                    d.h=offsets.h[i]?(const hcorecost_fast::Entry*)(compact_arena::base+offsets.h[i]):nullptr;
#endif
#ifndef RING_CORE_V_ONLY
                    d.vs=offsets.s[i];
#endif
                    std::memcpy(&d.geo,offsets.m0+i,4);std::memcpy(&d.ky,offsets.m1+i,4);
#ifdef RING_CORE_GEOMETRY_ONLY
                    int value=estimate(d);
#else
                    int median=correction_any[i]?std::max(int(corrections[correction_source[i]]),int(corrections[correction_target[i]])):0;
                    int value=estimate(d)+median;
                    auto detail=ring12_details::core_details(offsets,i,compact_arena::base,direct32.data());
                    int features[compact_forest4::Model::FEATURE_COUNT];
                    for(int j=0;j<compact_forest4::Model::FEATURE_COUNT;++j)
                        features[j]=int(residual_context.value(compact_forest4::Model::FEATURE_IDS[j],normalized,i,value,median,detail));
                    if(normalized.valid[i]&&!normalized.zero[i]) {
#if defined(RING_FOREST_LUT) || defined(RING_FOREST_LUT_DIRECT)
                        #ifdef RING_SPRINT_TERRAIN
                        value=std::max(0,value+sprint_terrain::residual_scalar(normalized.forest_position[i],normalized.dy[i],
                            detail.slope,median,detail.lift,detail.margin));
#else
                        value=std::max(0,value+compact_forest4_lut_fast::rounded_scalar<compact_forest4::Model>(features,1,0));
#endif
#else
                        value=std::max(0,value+dual150::round_q4096(dual150::scalar_q<compact_forest4::Model>(features,1,0)));
#endif
                    }
#endif
                    values[i]=value;sum+=value;
                }
#ifdef RING_STAGE_PROFILE
                profile.mark(ring_stage_profile::Evaluate,n);
#endif
#ifdef RING_ENDPOINT_ENVELOPE
                // Apply to the completed old prediction; the same function
                // handles all full lanes and the final scalar tail.
                sum+=envelope.apply(normalized,n,values.data());
#endif
#ifdef RING_ENDPOINT_AXIS_LAZY56
                sum+=axis56.apply(normalized,n,values.data());
#endif
#ifdef RING_ENDPOINT_LAZY120
                // Work in the projected, sorted coordinates; raw Net endpoints
                // obey the same correction rule. Hop fees are additive and must
                // not influence the canonical core's endpoint correction.
                if(grouped) {
                    const auto z=_mm256_setzero_si256();
                    for(size_t j=compute_layout.span_rows;j<n;j+=8) {
                        const auto xy=_mm256_load_si256((const __m256i*)(compute_layout.xy1+j));
                        const auto px=_mm256_load_si256((const __m256i*)(compute_layout.px+j));
                        const auto yp=_mm256_load_si256((const __m256i*)(compute_layout.yp+j));
                        const auto dx=_mm256_sub_epi32(_mm256_srli_epi32(px,16),_mm256_and_si256(xy,_mm256_set1_epi32(65535)));
                        const auto dy=_mm256_sub_epi32(_mm256_and_si256(yp,_mm256_set1_epi32(65535)),_mm256_srli_epi32(xy,16));
                        const auto inside=_mm256_and_si256(_mm256_cmpgt_epi32(_mm256_set1_epi32(REPAIR_NEAR_MODE==1?13:RING_WIDE_RADIUS_X+1),_mm256_abs_epi32(dx)),
                            _mm256_cmpgt_epi32(_mm256_set1_epi32(RING_WIDE_RADIUS_Y+1),_mm256_abs_epi32(dy)));
                        const auto mask=_mm256_andnot_si256(_mm256_cmpeq_epi32(_mm256_or_si256(dx,dy),z),inside);
                        unsigned bits=_mm256_movemask_ps(_mm256_castsi256_ps(mask));
                        while(bits) {
                            const size_t i=j+__builtin_ctz(bits);bits&=bits-1;
                            const int sx=uint16_t(compute_layout.xy1[i]),sy=compute_layout.xy1[i]>>16;
                            const int tx=compute_layout.px[i]>>16,ty=uint16_t(compute_layout.yp[i]);
                            const int dx=tx-sx,dy=ty-sy;
                            if(REPAIR_NEAR_MODE==1 && endpoint_lazy120::shape_for(dx,dy)<0)continue;
                            const int fee=compute_layout.hop_delay[i],geo=int(offsets.m0[i]&65535)-fee;
                            if(geo!=std::abs(arch::gx[tx]-arch::gx[sx])+std::abs(arch::gy[ty]-arch::gy[sy]))continue;
                            const unsigned boost=lazy120.physical_delta(dx,dy,sx+sy*120,tx+ty*120,
                                uint16_t(compute_layout.px[i]),compute_layout.yp[i]>>16,geo,values[i]-fee);
                            values[i]+=boost;sum+=boost;
                        }
                    }
                }else sum+=lazy120.apply(normalized,n,values.data());
#endif
#ifdef RING_STAGE_PROFILE
                profile.mark(ring_stage_profile::Endpoint,n);
#endif
#ifdef ACCURACY_DIAGNOSTICS
                if (diagnostics)
                    diagnostics.append(residual_context, normalized, offsets, n,
                        compact_arena::base, direct32.data(), correction_any.data(),
                        correction_source.data(), correction_target.data(), corrections.data(),
                        values.data(), batch.data());
#endif
                if(grouped) {
                    for(size_t i=0;i<n;++i)original_values[group_order[i]]=values[i];
                    std::memcpy(values.data(),original_values,n*sizeof(int));
                }
                if(projected) {
                    for(size_t j=0;j<projected_layout.exact_count;++j) {
                        const size_t i=projected_layout.exact_index[j];
                        sum-=values[i];values[i]=projected_layout.exact_value[j];sum+=values[i];
                    }
                    for(size_t i=input_count;i<n;++i)sum-=values[i];
                    n=input_count;
                }
#ifdef CSV_IO_BATCH_WRITER
                output.write_spans(batch.data(),values.data(),n,query_layout);
#else
                for (size_t i = 0; i < n; i++)
                    output.write(batch[i], values[i]);
#endif
#ifdef RING_STAGE_PROFILE
                profile.mark(ring_stage_profile::Write,n);
#endif
                rows += n;
            }
            output.finish();
#ifdef ACCURACY_DIAGNOSTICS
            diagnostics.flush();
#endif
        }
        double elapsed = cpu_now() - initialized, total = cpu_now() - start,
               wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - wallstart)
                          .count();
        rusage ru;
        getrusage(RUSAGE_SELF, &ru);
        std::cerr << "query_user_s "
                  << (ru.ru_utime.tv_sec - usage_init.ru_utime.tv_sec) +
                         1e-6 * (ru.ru_utime.tv_usec - usage_init.ru_utime.tv_usec)
                  << " query_system_s "
                  << (ru.ru_stime.tv_sec - usage_init.ru_stime.tv_sec) +
                         1e-6 * (ru.ru_stime.tv_usec - usage_init.ru_stime.tv_usec)
                  << "\n";
        std::cerr << "rows=" << rows << " checksum=" << sum << " invalid=" << invalid
                  << " init_cpu_s=" << initialized - start << " query_cpu_s=" << elapsed
                  << " total_cpu_s=" << total << " wall_s=" << wall
                  << " peak_rss_bytes=" << uint64_t(ru.ru_maxrss) * 1024 << "\n";
#ifdef RING_STAGE_PROFILE
        ring_stage_profile::report(std::cerr);
#endif
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
