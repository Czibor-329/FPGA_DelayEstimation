#pragma once

// Included inside csv_io. The caller provides the same readable 64-byte window
// as simd_parse_pair. Character-class masks select one of the 3x3 legal x/y
// width combinations directly, as delimiter masks select an IPv4 octet shuffle.
namespace masked_shape {
struct alignas(16) Shape {
    uint8_t shuffle[16]{};
    uint8_t underscore = 0, slash = 0;
};

inline constexpr auto shapes = [] {
    std::array<Shape, 256> table{};
    for (unsigned nx = 1; nx <= 3; ++nx) for (unsigned ny = 1; ny <= 3; ++ny) {
        const unsigned width = nx + 1 + ny + 1;
        const unsigned digits = ((1u << nx) - 1) | (((1u << ny) - 1) << (nx + 1));
        // Bits after the slash can be characters in a port name.
        for (unsigned mask = digits; mask < 256; mask += 1u << width) {
            auto& s = table[mask];
            for (auto& index : s.shuffle) index = 0x90;
            for (unsigned j = 0; j < nx; ++j) s.shuffle[3 - nx + j] = uint8_t(4 + j);
            for (unsigned j = 0; j < ny; ++j) s.shuffle[7 - ny + j] = uint8_t(5 + nx + j);
            s.underscore = uint8_t(4 + nx);
            s.slash = uint8_t(5 + nx + ny);
        }
    }
    return table;
}();

inline uint32_t word(const char* p) {
    uint32_t result;
    std::memcpy(&result, p, sizeof(result));
    return result;
}

inline bool parse(const char* p, const PortMap& ports, Query& query, const char*& end) {
    constexpr uint32_t prefix = 0x5f425253u; // little-endian "SRB_"
    if (word(p) != prefix) return false;
    const auto bytes = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(p));
    const unsigned commas = unsigned(_mm256_movemask_epi8(_mm256_cmpeq_epi8(bytes, _mm256_set1_epi8(','))));
    if (!commas) return false;
    const unsigned comma = unsigned(__builtin_ctz(commas));
    // The second coordinate digits must start in the high 128-bit lane.
    if (comma < 11 || comma > 26 || word(p + comma + 1) != prefix) return false;
    const char* second = p + comma + 1;
    const auto digits = _mm256_sub_epi8(bytes, _mm256_set1_epi8('0'));
    const auto at_most_nine = _mm256_min_epu8(digits, _mm256_set1_epi8(9));
    const unsigned mask = unsigned(_mm256_movemask_epi8(_mm256_cmpeq_epi8(digits, at_most_nine)));
    const auto& a = shapes[(mask >> 4) & 255];
    const auto& b = shapes[(mask >> (comma + 5)) & 255];
    if (!a.slash || !b.slash || comma + 1 + b.slash >= 32 ||
        p[a.underscore] != '_' || second[b.underscore] != '_' ||
        p[a.slash] != '/' || second[b.slash] != '/') return false;

    uint16_t from, to;
    const char* from_end = ports.parse(p + a.slash + 1, from);
    const char* to_start = second + b.slash + 1;
    const char* to_end = ports.parse(to_start, to);
    if (from_end != p + comma || to_end == to_start ||
        (*to_end != '\n' && !(*to_end == '\r' && to_end[1] == '\n'))) return false;

    const auto lo = _mm_load_si128(reinterpret_cast<const __m128i*>(a.shuffle));
    const auto hi = _mm_add_epi8(_mm_load_si128(reinterpret_cast<const __m128i*>(b.shuffle)),
                                _mm_set1_epi8(char(int(comma) - 15)));
    const auto aligned = _mm256_shuffle_epi8(digits, _mm256_set_m128i(hi, lo));
    const auto parts = _mm256_maddubs_epi16(aligned, _mm256_set1_epi32(0x00010a64));
    const auto coords = _mm256_madd_epi16(parts, _mm256_set1_epi16(1));
    const auto xy = _mm_packus_epi32(_mm_unpacklo_epi64(_mm256_castsi256_si128(coords),
                                    _mm256_extracti128_si256(coords, 1)), _mm_setzero_si128());
    auto record = _mm_shuffle_epi8(xy, _mm_setr_epi8(0,1,2,3,-128,-128,4,5,6,7,-128,-128,-128,-128,-128,-128));
    record = _mm_insert_epi16(record, from, 2);
    record = _mm_insert_epi16(record, to, 5);
    _mm_store_si128(reinterpret_cast<__m128i*>(&query), record);
    end = to_end;
    return true;
}
}
