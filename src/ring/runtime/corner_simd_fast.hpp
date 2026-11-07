#pragma once
#include "corner_expand_fast.hpp"
#include "../../architecture/corner_expand.hpp"
#include "../../tables/core_packed.hpp"
#include "../../model/hcore_packed.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <immintrin.h>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

// Same on-disk QCORv1 format, masks and arithmetic as corner_precision_sparse.hpp.
// Only startup reconstruction changes. No runtime query or asset layout changes.
namespace corner_precision_fast {
constexpr size_t POINTS = 73 * 73, S = POINTS * 160;
alignas(32) constexpr int cy[2][8] = {
    {127,128,129,132,134,135,135,135}, {125,130,132,133,134,135,135,135}};
alignas(32) constexpr int cx[2][8] = {
    {125,126,127,128,133,134,134,134}, {125,129,131,132,133,134,135,135}};

inline void read_exact(FILE *f, void *dst, size_t bytes) {
    if (fread(dst, 1, bytes, f) != bytes)
        throw std::runtime_error("short corner precision asset");
}
inline uint32_t read_u32(FILE *f) {
    uint8_t b[4];
    read_exact(f, b, sizeof(b));
    return uint32_t(b[0]) | uint32_t(b[1]) << 8 | uint32_t(b[2]) << 16 | uint32_t(b[3]) << 24;
}


// Exact8x8 byte transpose. Only escaped lanes read the old escaped-value array.
inline void transpose_codes(const int8_t*codes,const int16_t*escapes,
                            int16_t*out,uint8_t*active) {
 const auto sentinel=_mm_set1_epi8(-128),inactive=_mm_set1_epi8(127);
 const auto ones=_mm_set1_epi8(1),inactive16=_mm_set1_epi16(32767);
 constexpr size_t FULL=POINTS/8*8;
 for(size_t p=0;p<160;p+=8)for(size_t q=0;q<FULL;q+=8){
  __m128i r[8],a[4],b[4],c[4];
  for(int k=0;k<8;k++)r[k]=_mm_loadl_epi64((const __m128i*)(codes+(p+k)*POINTS+q));
  for(int k=0;k<4;k++)a[k]=_mm_unpacklo_epi8(r[2*k],r[2*k+1]);
  b[0]=_mm_unpacklo_epi16(a[0],a[1]);b[1]=_mm_unpackhi_epi16(a[0],a[1]);
  b[2]=_mm_unpacklo_epi16(a[2],a[3]);b[3]=_mm_unpackhi_epi16(a[2],a[3]);
  c[0]=_mm_unpacklo_epi32(b[0],b[2]);c[1]=_mm_unpackhi_epi32(b[0],b[2]);
  c[2]=_mm_unpacklo_epi32(b[1],b[3]);c[3]=_mm_unpackhi_epi32(b[1],b[3]);
  for(int k=0;k<8;k++){
   auto row=(k&1)?_mm_srli_si128(c[k/2],8):c[k/2];
   size_t to=(q+k)*160+p;
   if(_mm_movemask_epi8(_mm_cmpeq_epi8(row,sentinel))&255){
    for(int lane=0;lane<8;lane++){
     size_t from=(p+lane)*POINTS+q+k;int v=codes[from];
     active[to+lane]=v!=127;
     out[to+lane]=v==127?int16_t(32767):v==-128?escapes[from]:int16_t(v);
    }
   }else{
    auto na=_mm_cmpeq_epi8(row,inactive);
    auto values=_mm_blendv_epi8(_mm_cvtepi8_epi16(row),inactive16,_mm_cvtepi8_epi16(na));
    _mm_storeu_si128((__m128i*)(out+to),values);
    _mm_storel_epi64((__m128i*)(active+to),_mm_andnot_si128(na,ones));
   }
  }
 }
 for(size_t p=0;p<160;p++)for(size_t q=FULL;q<POINTS;q++){
  size_t from=p*POINTS+q,to=q*160+p;int v=codes[from];active[to]=v!=127;
  out[to]=v==127?int16_t(32767):v==-128?escapes[from]:int16_t(v);
 }
}

class Reader {
    std::unique_ptr<FILE, int (*)(FILE *)> file;
    int next_source = 0;
    std::vector<int16_t> escapes;
    std::vector<int16_t> xy_residual;
    // An escaped int16 residual may itself equal 32767. The original byte,
    // never the reconstructed residual, is authoritative for the active mask.
    std::vector<uint8_t> xy_active;
  public:
    unsigned quantum = 0;
    uint64_t escape_count = 0, active_count = 0;
    std::vector<int8_t> codes;
    std::vector<int16_t> residual;
    explicit Reader(const std::string &path)
        : file(fopen(path.c_str(), "rb"), fclose), xy_residual(S), xy_active(S),
          codes(S), residual(S) {
        if (!file) throw std::runtime_error("missing " + path);
        char magic[8];
        read_exact(file.get(), magic, sizeof(magic));
        if (memcmp(magic, "QCORv1\0\0", 8))
            throw std::runtime_error("bad corner precision header");
        quantum = read_u32(file.get());
        if ((quantum != 1 && quantum != 2) || read_u32(file.get()) != 208 ||
            read_u32(file.get()) != 73 || read_u32(file.get()) != 160)
            throw std::runtime_error("unsupported corner precision dimensions/quantum");
    }
    int code_at(size_t j) const {
        int c = codes[j];
        return c == -128 ? residual[j] : c;
    }
    __attribute__((target("avx2")))
    void source(int src, const corepack::Tables &v, const hcorepack::Tables &h,
                uint16_t *output) {
        if (src != next_source++ || src >= 208 || h.radius < 36)
            throw std::runtime_error("corner precision source order/radius");
        uint32_t n = read_u32(file.get());
        if (n > S) throw std::runtime_error("bad corner precision escape count");
        read_exact(file.get(), codes.data(), S);
        escapes.resize(n);
        read_exact(file.get(), escapes.data(), n * sizeof(int16_t));
        size_t used = 0, begin = 0;
        while (begin < S) {
            const void *found = std::memchr(codes.data() + begin, 0x80, S - begin);
            if (!found) break;
            size_t i = static_cast<const int8_t *>(found) - codes.data();
            if (used == n) throw std::runtime_error("missing corner precision escape");
            int c = escapes[used++];
            if (c >= -127 && c <= 126)
                throw std::runtime_error("noncanonical corner precision escape");
            residual[i] = int16_t(c);
            begin = i + 1;
        }
        if (used != n) throw std::runtime_error("unused corner precision escape");
        escape_count += n;

        transpose_codes(codes.data(),residual.data(),xy_residual.data(),xy_active.data());

        const auto mask4095 = _mm256_set1_epi32(4095);
        const auto mask255 = _mm256_set1_epi32(255);
        const auto mask7 = _mm256_set1_epi32(7);
        const auto mask3 = _mm256_set1_epi32(3);
        const auto one = _mm256_set1_epi32(1);
        const auto zero = _mm256_setzero_si256();
        const auto bias = _mm256_set1_epi32(64);
        const auto qv = _mm256_set1_epi32(int(quantum));
        const auto inactive_value = _mm256_set1_epi32(30000);
        uint64_t source_active = 0;
        for (int ix = 0; ix < 73; ++ix)
            for (int iy = 0; iy < 73; ++iy) {
                const int x = ix - 36, y = iy - 36, ax = std::abs(x), ay = std::abs(y);
                const int xs = x < 0, ys = y < 0;
                const auto *vp = v.value[ys].data() +
                    ((size_t(src) * 139 + x + 69) * 12 + ay % 12) * 160;
                const auto *hp = h.value[xs].data() +
                    ((size_t(src) * (h.radius * 2 + 1) + y + h.radius) * 10 + ax % 10) * 160;
                const size_t base = (size_t(ix) * 73 + iy) * 160;
                auto *dst = output + base;
                const auto ycosts = _mm256_load_si256(reinterpret_cast<const __m256i *>(cy[ys]));
                const auto xcosts = _mm256_load_si256(reinterpret_cast<const __m256i *>(cx[xs]));
                const auto ky = _mm256_set1_epi32(ay / 12);
                const auto kx = _mm256_set1_epi32(ax / 10);
                const auto yfast = _mm256_set1_epi32(ay / 12 * cy[ys][0]);
                const auto xfast = _mm256_set1_epi32(ax / 10 * 125);
                for (int p = 0; p < 160; p += 8) {
                    const auto ab = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(xy_active.data() + base + p));
                    const auto inactive = _mm256_cmpeq_epi32(_mm256_cvtepu8_epi32(ab), zero);
                    // Packed inputs are contiguous in p; the residual transpose
                    // removes the strided byte lookup from the arithmetic loop.
                    const auto a = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(vp + p));
                    const auto b = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(hp + p));
                    const auto af = _mm256_sub_epi32(_mm256_and_si256(a, mask4095), bias);
                    const auto bf = _mm256_sub_epi32(_mm256_and_si256(b, mask4095), bias);
                    const auto ad = _mm256_and_si256(_mm256_srli_epi32(a, 16), mask255);
                    // Original fixed q4 basis: halfdelta=2*((ad>>1)+((ad&3)==3)).
                    const auto round = _mm256_and_si256(
                        _mm256_cmpeq_epi32(_mm256_and_si256(ad, mask3), mask3), one);
                    const auto twice_halfdelta = _mm256_slli_epi32(
                        _mm256_add_epi32(_mm256_srli_epi32(ad, 1), round), 2);
                    const auto yi = _mm256_and_si256(_mm256_srli_epi32(a, 12), mask7);
                    const auto xi = _mm256_and_si256(_mm256_srli_epi32(b, 12), mask7);
                    const auto av = _mm256_min_epi32(_mm256_add_epi32(af, yfast),
                        _mm256_add_epi32(_mm256_sub_epi32(af, twice_halfdelta),
                            _mm256_mullo_epi32(ky, _mm256_permutevar8x32_epi32(ycosts, yi))));
                    const auto bd = _mm256_and_si256(_mm256_srli_epi32(b, 16), mask255);
                    const auto bv = _mm256_min_epi32(_mm256_add_epi32(bf, xfast),
                        _mm256_add_epi32(_mm256_sub_epi32(bf, _mm256_slli_epi32(bd, 1)),
                            _mm256_mullo_epi32(kx, _mm256_permutevar8x32_epi32(xcosts, xi))));
                    const auto rb = _mm_loadu_si128(reinterpret_cast<const __m128i *>(xy_residual.data() + base + p));
                    const auto r = _mm256_cvtepi16_epi32(rb);
                    auto value = _mm256_max_epi32(zero,
                        _mm256_add_epi32(_mm256_max_epi32(av, bv), _mm256_mullo_epi32(qv, r)));
                    const auto overflow = _mm256_andnot_si256(inactive,
                        _mm256_cmpgt_epi32(value, _mm256_set1_epi32(29999)));
                    if (_mm256_movemask_epi8(overflow))
                        throw std::runtime_error("corner precision value overflow");
                    value = _mm256_blendv_epi8(value, inactive_value, inactive);
                    const auto packed = _mm_packus_epi32(_mm256_castsi256_si128(value),
                                                        _mm256_extracti128_si256(value, 1));
                    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst + p), packed);
                    source_active += 8 - unsigned(__builtin_popcount(unsigned(
                        _mm256_movemask_ps(_mm256_castsi256_ps(inactive)))));
                }
            }
        active_count += source_active;
    }
    void finish() {
        if (next_source != 208 || fgetc(file.get()) != EOF || ferror(file.get()))
            throw std::runtime_error("corner precision asset length mismatch");
    }
};

inline void load_expand(const std::string &path, const corepack::Tables &v,
                        const hcorepack::Tables &h, uint16_t *output) {
    Reader input(path);
    std::vector<uint16_t> one(S);
    for (int src = 0; src < 208; ++src) {
        input.source(src, v, h, one.data());
        corner_expand_fast::source(one.data(), output + size_t(src) * 73 * 73 * 288, src);
    }
    input.finish();
}
}
