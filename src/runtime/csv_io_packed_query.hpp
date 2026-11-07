#pragma once
#include "csv_output_reservation.hpp"
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <vector>
#include <string>
#include <stdexcept>
#include <charconv>
#include <immintrin.h>
#include <array>
#ifdef COMPACT_CSV_ROLE_IDS
#if !defined(RING_CSV_NORMALIZE_LAYOUT) || !defined(CSV_IO_TWO_COLUMN_FAST) || defined(CSV_IO_INDEXED_BATCH) || defined(CSV_IO_DECIMAL_LUT) || defined(CSV_IO_MASKED_SHAPE)
#error "CSV role IDs require the canonical two-column layout parser"
#endif
#include <type_traits>
#include "csv_role_ids.hpp"
#endif
#ifdef CSV_IO_PAIR_ANCHOR
#if !defined(RING_CSV_NORMALIZE_LAYOUT) || !defined(CSV_IO_TWO_COLUMN_FAST)
#error "Two-row LF lookahead requires the two-column direct CSV layout"
#endif
#if defined(CSV_IO_INDEXED_BATCH) || defined(CSV_IO_WINDOW_MMAP) || defined(CSV_IO_MASKED_SHAPE) || defined(CSV_IO_DECIMAL_LUT)
#error "Run two-row LF lookahead independently of alternative reader schedules and field decoders"
#endif
#endif
#ifdef CSV_IO_BATCH_WRITER
#include "csv_batch_writer.hpp"
#endif
#ifdef RING_STAGE_PROFILE
#include "stage_profile.hpp"
#endif
#ifdef CSV_IO_WINDOW_MMAP
#ifdef RING_STAGE_PROFILE
#error "Windowed mapping needs page-fault-aware profiling; fread probes do not describe its IO"
#endif
#include "csv_window_mmap.hpp"
#endif

namespace csv_io {
struct alignas(16) Query {
    uint16_t x1, y1, portid1, x2, y2, portid2;
};
#ifdef RING_CSV_NORMALIZE_LAYOUT
struct ParsedWords { __m128i value; };
struct NormalizeLayout {
    static constexpr size_t capacity = 512;
    size_t exact_count=0;
    unsigned exact_index[capacity];
    int exact_value[capacity];
    bool hop_adjusted=false;
    alignas(32) uint32_t hop_delay[capacity];
    size_t prefix_tail=0;
    bool shared_source=false;
    const char* span_base=nullptr;
    size_t span_rows=0;
    alignas(32) uint16_t boundaries[capacity+1]{};
    alignas(32) uint32_t xy1[capacity], px[capacity], yp[capacity];

    void store(size_t i, ParsedWords r) {
        xy1[i] = uint32_t(_mm_cvtsi128_si32(r.value));
        px[i] = uint32_t(_mm_extract_epi32(r.value, 1));
        yp[i] = uint32_t(_mm_extract_epi32(r.value, 2));
    }
    void store(size_t i, const Query& q) {
        xy1[i] = uint32_t(q.x1) | (uint32_t(q.y1) << 16);
#ifdef COMPACT_CSV_ROLE_IDS
        px[i] = role_ids::encode<true>(q.portid1) | (uint32_t(q.x2) << 16);
        yp[i] = uint32_t(q.y2) | (uint32_t(role_ids::encode<false>(q.portid2)) << 16);
#else
        px[i] = uint32_t(q.portid1) | (uint32_t(q.x2) << 16);
        yp[i] = uint32_t(q.y2) | (uint32_t(q.portid2) << 16);
#endif
    }
    Query query(size_t i) const {
#ifdef COMPACT_CSV_ROLE_IDS
        return {uint16_t(xy1[i]), uint16_t(xy1[i] >> 16), uint16_t(role_ids::source_raw[uint16_t(px[i])]),
                uint16_t(px[i] >> 16), uint16_t(yp[i]), uint16_t(role_ids::target_raw[yp[i] >> 16])};
#else
        return {uint16_t(xy1[i]), uint16_t(xy1[i] >> 16), uint16_t(px[i]),
                uint16_t(px[i] >> 16), uint16_t(yp[i]), uint16_t(yp[i] >> 16)};
#endif
    }
};
inline void store_parsed(Query& out, __m128i words) { _mm_store_si128((__m128i*)&out, words); }
inline void store_parsed(ParsedWords& out, __m128i words) { out.value = words; }
#endif
// The 496 architecture port names share 200 distinct four-byte prefixes.
// A collision-free prefix hash stores ID bases, lengths and digit positions.
// This LUT stores port grammar, never query answers. IDs match the architecture.
class PortMap {
    std::array<uint32_t, 512> codes_{};
#ifdef COMPACT_CSV_ROLE_IDS
    role_ids::Descriptors roles_;
#endif
    static inline unsigned key(const char *p) {
        uint32_t v;
        std::memcpy(&v, p, 4);
        return (v * 460097415u) >> 23;
    }
    inline unsigned descriptor(const char *p) const {
        return codes_[key(p)];
    }

  public:
#ifdef COMPACT_CSV_ROLE_IDS
    PortMap() {
        // A default-constructed raw map returns port zero and consumes no bytes.
        roles_.from.fill((15u<<20)|role_ids::source_code[0]);
        roles_.to.fill((15u<<20)|role_ids::target_code[0]);
    }
#else
    PortMap() = default;
#endif
    template <class Names> explicit PortMap(const Names &) {
        codes_[324] = 252014592u;
        codes_[82] = 252014600u;
        codes_[204] = 252014608u;
        codes_[474] = 252014616u;
        codes_[23] = 252014624u;
        codes_[293] = 252014632u;
        codes_[83] = 252014640u;
        codes_[353] = 252014648u;
        codes_[416] = 252014656u;
        codes_[174] = 252014664u;
        codes_[296] = 252014672u;
        codes_[54] = 252014680u;
        codes_[115] = 252014688u;
        codes_[385] = 252014696u;
        codes_[175] = 252014704u;
        codes_[445] = 252014712u;
        codes_[505] = 251945088u;
        codes_[384] = 251945096u;
        codes_[203] = 251945104u;
        codes_[264] = 251945112u;
        codes_[84] = 251945120u;
        codes_[476] = 251945128u;
        codes_[295] = 251945136u;
        codes_[355] = 251945144u;
        codes_[254] = 251945152u;
        codes_[134] = 251945160u;
        codes_[465] = 251945168u;
        codes_[13] = 251945176u;
        codes_[346] = 251945184u;
        codes_[225] = 251945192u;
        codes_[45] = 251945200u;
        codes_[105] = 251945208u;
        codes_[193] = 251945216u;
        codes_[73] = 251945224u;
        codes_[404] = 251945232u;
        codes_[464] = 251945240u;
        codes_[285] = 251945248u;
        codes_[164] = 251945256u;
        codes_[495] = 251945264u;
        codes_[44] = 251945272u;
        codes_[492] = 16704u;
        codes_[250] = 16705u;
        codes_[8] = 16706u;
        codes_[278] = 16707u;
        codes_[36] = 16708u;
        codes_[306] = 16709u;
        codes_[260] = 16710u;
        codes_[130] = 16711u;
        codes_[186] = 251941192u;
        codes_[298] = 16714u;
        codes_[251] = 16715u;
        codes_[9] = 16716u;
        codes_[279] = 16717u;
        codes_[37] = 16718u;
        codes_[307] = 16719u;
        codes_[65] = 16720u;
        codes_[19] = 16721u;
        codes_[401] = 16722u;
        codes_[457] = 251941203u;
        codes_[57] = 16725u;
        codes_[10] = 16726u;
        codes_[280] = 16727u;
        codes_[38] = 16728u;
        codes_[308] = 16729u;
        codes_[66] = 16730u;
        codes_[336] = 16731u;
        codes_[290] = 16732u;
        codes_[160] = 16733u;
        codes_[216] = 251941214u;
        codes_[328] = 16736u;
        codes_[281] = 16737u;
        codes_[39] = 16738u;
        codes_[309] = 16739u;
        codes_[67] = 16740u;
        codes_[337] = 16741u;
        codes_[95] = 16742u;
        codes_[49] = 16743u;
        codes_[431] = 16744u;
        codes_[487] = 251941225u;
        codes_[87] = 16747u;
        codes_[40] = 16748u;
        codes_[310] = 16749u;
        codes_[68] = 16750u;
        codes_[338] = 16751u;
        codes_[96] = 16752u;
        codes_[366] = 16753u;
        codes_[320] = 16754u;
        codes_[190] = 16755u;
        codes_[246] = 251941236u;
        codes_[358] = 16758u;
        codes_[311] = 16759u;
        codes_[69] = 16760u;
        codes_[339] = 16761u;
        codes_[97] = 16762u;
        codes_[367] = 16763u;
        codes_[125] = 16764u;
        codes_[79] = 16765u;
        codes_[461] = 16766u;
        codes_[5] = 251941247u;
        codes_[117] = 16769u;
        codes_[70] = 16770u;
        codes_[340] = 16771u;
        codes_[98] = 16772u;
        codes_[368] = 16773u;
        codes_[126] = 16774u;
        codes_[396] = 16775u;
        codes_[350] = 16776u;
        codes_[220] = 16777u;
        codes_[276] = 251941258u;
        codes_[388] = 16780u;
        codes_[341] = 16781u;
        codes_[99] = 16782u;
        codes_[369] = 16783u;
        codes_[127] = 16784u;
        codes_[397] = 16785u;
        codes_[155] = 16786u;
        codes_[109] = 16787u;
        codes_[491] = 16788u;
        codes_[35] = 251941269u;
        codes_[147] = 16791u;
        codes_[455] = 16792u;
        codes_[213] = 16793u;
        codes_[483] = 16794u;
        codes_[241] = 16795u;
        codes_[511] = 16796u;
        codes_[269] = 16797u;
        codes_[223] = 16798u;
        codes_[93] = 16799u;
        codes_[149] = 251941280u;
        codes_[261] = 16802u;
        codes_[214] = 16803u;
        codes_[484] = 16804u;
        codes_[242] = 16805u;
        codes_[0] = 16806u;
        codes_[270] = 16807u;
        codes_[28] = 16808u;
        codes_[494] = 16809u;
        codes_[364] = 16810u;
        codes_[420] = 251941291u;
        codes_[20] = 16813u;
        codes_[485] = 16814u;
        codes_[243] = 16815u;
        codes_[1] = 16816u;
        codes_[271] = 16817u;
        codes_[29] = 16818u;
        codes_[299] = 16819u;
        codes_[253] = 16820u;
        codes_[123] = 16821u;
        codes_[179] = 251941302u;
        codes_[291] = 16824u;
        codes_[244] = 16825u;
        codes_[2] = 16826u;
        codes_[272] = 16827u;
        codes_[30] = 16828u;
        codes_[300] = 16829u;
        codes_[58] = 16830u;
        codes_[12] = 16831u;
        codes_[394] = 16832u;
        codes_[450] = 251941313u;
        codes_[50] = 16835u;
        codes_[3] = 16836u;
        codes_[273] = 16837u;
        codes_[31] = 16838u;
        codes_[301] = 16839u;
        codes_[59] = 16840u;
        codes_[329] = 16841u;
        codes_[283] = 16842u;
        codes_[153] = 16843u;
        codes_[209] = 251941324u;
        codes_[321] = 16846u;
        codes_[274] = 16847u;
        codes_[32] = 16848u;
        codes_[302] = 16849u;
        codes_[60] = 16850u;
        codes_[330] = 16851u;
        codes_[88] = 16852u;
        codes_[42] = 16853u;
        codes_[424] = 16854u;
        codes_[480] = 251941335u;
        codes_[80] = 16857u;
        codes_[33] = 16858u;
        codes_[303] = 16859u;
        codes_[61] = 16860u;
        codes_[331] = 16861u;
        codes_[89] = 16862u;
        codes_[359] = 16863u;
        codes_[313] = 16864u;
        codes_[183] = 16865u;
        codes_[239] = 251941346u;
        codes_[351] = 16868u;
        codes_[304] = 16869u;
        codes_[62] = 16870u;
        codes_[332] = 16871u;
        codes_[90] = 16872u;
        codes_[360] = 16873u;
        codes_[118] = 16874u;
        codes_[72] = 16875u;
        codes_[454] = 16876u;
        codes_[510] = 251941357u;
        codes_[110] = 16879u;
#ifdef COMPACT_CSV_ROLE_IDS
        roles_.build(codes_);
#endif
    }
#ifdef COMPACT_CSV_ROLE_IDS
    template<bool Source>
    inline const char* parse_role(const char* text,uint16_t& id) const {
        const unsigned desc=(Source?roles_.from:roles_.to)[key(text)];
        const unsigned digit=unsigned(text[(desc>>16)&7])&15;
        if(__builtin_expect((desc>>31)!=0 || digit>((desc>>20)&15),false))
            id=role_ids::encode<Source>(get(text));
        else
            id=uint16_t((desc&1023)+digit*(desc>>24));
        return text+((desc>>12)&15);
    }
#endif
    inline uint16_t get(const char *p) const {
        unsigned v = descriptor(p);
        return (v & 4095) + ((unsigned(p[(v >> 16) & 7]) & 15) & (v >> 24));
    }
    inline const char *parse(const char *p, uint16_t &id) const {
        unsigned v = descriptor(p);
        id = (v & 4095) + ((unsigned(p[(v >> 16) & 7]) & 15) & (v >> 24));
        return p + ((v >> 12) & 15);
    }
#ifdef CSV_IO_INDEXED_BATCH
    // Check the four-byte hash load and the decoded digit/length before using
    // an LF-indexed field. The old, padded-buffer parser keeps its own path.
    inline bool parse_within(const char *p, size_t available, uint16_t &id,
                             const char *&after) const {
        if (available < 4) return false;
        const unsigned v = descriptor(p), pos = (v >> 16) & 7, len = (v >> 12) & 15;
        if (!len || len > available || pos >= available) return false;
        id = (v & 4095) + ((unsigned(p[pos]) & 15) & (v >> 24));
        after = p + len;
        return true;
    }
#endif
};

#ifdef CSV_IO_DECIMAL_LUT
#include "csv_decimal_pair.hpp"
#endif
#ifdef CSV_IO_MASKED_SHAPE
#if defined(CSV_IO_DECIMAL_LUT) || defined(CSV_IO_INDEXED_BATCH) || defined(RING_CSV_NORMALIZE_LAYOUT)
#error "Test the masked coordinate shape parser independently"
#endif
#include "csv_masked_shape.hpp"
#endif
struct NumericShuffles {
    alignas(16) uint8_t data[9][16];
    NumericShuffles() {
        for (int nx = 1; nx <= 3; nx++)
            for (int ny = 1; ny <= 3; ny++) {
                auto *p = data[(nx - 1) * 3 + ny - 1];
                std::memset(p, 144, 16);
                for (int i = 0; i < nx; i++)
                    p[3 - nx + i] = 4 + i;
                for (int i = 0; i < ny; i++)
                    p[4 + 3 - ny + i] = 5 + nx + i;
            }
    }
};
inline const NumericShuffles numeric_shuffles;
#ifdef CSV_IO_FULL_ROW_SHUFFLE
#if defined(CSV_IO_MASKED_SHAPE) || defined(CSV_IO_DECIMAL_LUT) || defined(CSV_IO_INDEXED_BATCH)
#error "Test the complete row mask separately from other coordinate decoders"
#endif
#include "csv_full_row_shuffle.hpp"
#endif
#ifdef RING_CSV_NORMALIZE_LAYOUT
template <bool Indexed = false, class Output>
inline bool simd_parse_pair(const char *p, const PortMap &ports, Output &q, const char *&end,
                            size_t line_bytes = 0) {
#else
template <bool Indexed = false>
inline bool simd_parse_pair(const char *p, const PortMap &ports, Query &q, const char *&end,
                            size_t line_bytes = 0) {
#endif
#ifdef CSV_IO_DECIMAL_LUT
    if constexpr (!Indexed)
        if (decimal_lut_pair(p, ports, q, end)) return true;
#endif
#ifdef CSV_IO_MASKED_SHAPE
    if constexpr (!Indexed)
        if (masked_shape::parse(p, ports, q, end)) return true;
#endif
    if (p[0] != 'S')
        return false;
    auto bytes = _mm256_loadu_si256((const __m256i *)p);
    unsigned sm = _mm256_movemask_epi8(_mm256_cmpeq_epi8(bytes, _mm256_set1_epi8('/'))),
             sm2 = sm & (sm - 1);
    if (!sm2)
        return false;
    unsigned s1 = __builtin_ctz(sm), s2 = __builtin_ctz(sm2);
    const char *firstport = p + s1 + 1;
    unsigned commas = _mm256_movemask_epi8(_mm256_cmpeq_epi8(bytes, _mm256_set1_epi8(',')));
    if (!commas)
        return false;
    unsigned c = __builtin_ctz(commas);
#ifdef CSV_IO_INDEXED_BATCH
    if constexpr (Indexed) {
        // c+5 is a shift count below. The first port hash can inspect up
        // to eight bytes, which must stay on this side of the indexed LF.
        if (c > 26 || c + 1 >= line_bytes || s1 + 8 >= line_bytes ||
            s1 >= c || c >= s2 || s2 + 1 >= line_bytes) return false;
    }
#endif
    if (p[c + 1] != 'S')
        return false;
    uint16_t id1;
#ifdef COMPACT_CSV_ROLE_IDS
    if constexpr (std::is_same_v<Output,ParsedWords>)ports.parse_role<true>(firstport,id1);
    else
#endif
        id1=ports.get(firstport);
    unsigned um = _mm256_movemask_epi8(_mm256_cmpeq_epi8(bytes, _mm256_set1_epi8('_')));
#ifdef CSV_IO_INDEXED_BATCH
    if constexpr (Indexed) {
        if (!(um & ~8u) || !(um & (~0u << (c + 5)))) return false;
    }
#endif
#ifdef CSV_IO_FULL_ROW_SHUFFLE
    __m256i shuffle;
    if (!full_row_shuffle::lookup(um, c, s1, s2, shuffle)) return false;
#else
    unsigned u1 = __builtin_ctz(um & ~8u), u2 = __builtin_ctz(um & (~0u << (c + 5)));
    unsigned nx1 = u1 - 4, ny1 = s1 - u1 - 1, nx2 = u2 - c - 5, ny2 = s2 - u2 - 1;
#ifdef CSV_IO_INDEXED_BATCH
    if constexpr (Indexed) {
        if (nx1-1 > 2 || ny1-1 > 2 || nx2-1 > 2 || ny2-1 > 2) return false;
    }
#endif
    auto lo = _mm_load_si128((const __m128i *)numeric_shuffles.data[(nx1 - 1) * 3 + ny1 - 1]);
    auto hi = _mm_load_si128((const __m128i *)numeric_shuffles.data[(nx2 - 1) * 3 + ny2 - 1]);
    hi = _mm_add_epi8(hi, _mm_set1_epi8(int(c) - 15));
    auto shuffle = _mm256_set_m128i(hi, lo);
#endif
    auto digits = _mm256_shuffle_epi8(_mm256_sub_epi8(bytes, _mm256_set1_epi8('0')), shuffle);
    auto weights = _mm256_set1_epi32(0x00010a64);
    auto pairs = _mm256_maddubs_epi16(digits, weights);
    auto values = _mm256_madd_epi16(pairs, _mm256_set1_epi16(1));
#ifdef CSV_IO_FULL_ROW_SHUFFLE
    auto xy32 = _mm_unpacklo_epi64(_mm256_castsi256_si128(values), _mm256_extracti128_si256(values, 1));
    auto record = _mm_shuffle_epi8(xy32,
        _mm_setr_epi8(0, 1, 4, 5, -128, -128, 8, 9, 12, 13, -128, -128, -128, -128, -128, -128));
#else
    lo = _mm256_castsi256_si128(values);
    hi = _mm256_extracti128_si256(values, 1);
    auto xy = _mm_packus_epi32(_mm_unpacklo_epi64(lo, hi), _mm_setzero_si128());
    auto record = _mm_shuffle_epi8(
        xy, _mm_setr_epi8(0, 1, 2, 3, -128, -128, 4, 5, 6, 7, -128, -128, -128, -128, -128, -128));
#endif
    record = _mm_insert_epi16(record, id1, 2);
    const char *t = p + s2 + 1;
    uint16_t id2;
#ifdef CSV_IO_INDEXED_BATCH
    if constexpr (Indexed) {
        if (!ports.parse_within(t, line_bytes - (s2 + 1), id2, end)) return false;
    } else
#endif
#ifdef COMPACT_CSV_ROLE_IDS
    if constexpr (std::is_same_v<Output,ParsedWords>)end=ports.parse_role<false>(t,id2);
    else
#endif
        end = ports.parse(t, id2);
    record = _mm_insert_epi16(record, id2, 5);
#ifdef RING_CSV_NORMALIZE_LAYOUT
    store_parsed(q, record);
#else
    _mm_store_si128((__m128i *)&q, record);
#endif
    return true;
}

static inline unsigned decimal(const char *&p) {
    unsigned a = p[0] - '0';
    if ((p[1] & 15) == 15) {
        p += 2;
        return a;
    }
    a = a * 10 + (p[1] - '0');
    if ((p[2] & 15) == 15) {
        p += 3;
        return a;
    }
    a = a * 10 + (p[2] - '0');
    p += 4;
    return a;
}
static inline const char *parse_pin(const char *p, const PortMap &ports, uint16_t &x, uint16_t &y,
                                    uint16_t &id) {
    while (*p == ' ' || *p == '\t')
        ++p;
    p += 4;
    unsigned a = decimal(p), b = decimal(p);
    x = a;
    y = b;
    return ports.parse(p, id);
}
struct Row {
    Query query;
    const char *text;
    size_t text_size;
};
// Pointers in a Row are valid until the next Reader::next call.
#ifdef RING_CSV_NORMALIZE_LAYOUT
#include "sprint_slash.hpp"
#endif
class Reader {
    size_t read_quantum_;
    FILE *file_;
    std::vector<char> buffer_;
    char *at_;
    char *end_;
    bool eof_ = false;
#ifdef CSV_IO_WINDOW_MMAP
    csv_window_mmap::Window window_;
#endif
#ifdef CSV_IO_INDEXED_BATCH
    static inline bool parse_indexed_row(Row &row, const PortMap &ports) {
        const size_t line_bytes = row.text_size; // excludes LF, may include CR/label
        if (line_bytes < 24 || row.text[0] != 'S') return false;
        const char *begin = row.text, *after = nullptr;
        // Only the 32-byte delimiter load needs padding on a short row. Do
        // not read the following row in order to manufacture that padding.
        alignas(32) char padded[32];
        if (line_bytes < sizeof padded) {
            std::memset(padded, 0, sizeof padded);
            std::memcpy(padded, begin, line_bytes);
            begin = padded;
        }
        if (!simd_parse_pair<true>(begin, ports, row.query, after, line_bytes)) return false;
        row.text_size = size_t(after - begin); // original From,To only, even on three-column input
        return true;
    }

    size_t indexed_batch(Row *rows, size_t capacity, const PortMap &ports) {
        if (capacity < 4 || end_ - at_ < 256) return 0;
        char *line = at_, *scan = at_;
        size_t indexed = 0;
        // Store line starts in the caller's Row slots, not a file-wide index.
        // Every vector load is within actual buffered bytes, including on mmap.
        while (end_ - scan >= 256) {
            unsigned masks[8];
            for (unsigned k = 0; k < 8; ++k) {
                const auto b = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(scan + 32*k));
                masks[k] = unsigned(_mm256_movemask_epi8(_mm256_cmpeq_epi8(b, _mm256_set1_epi8('\n'))));
            }
            for (unsigned k = 0; k < 8; ++k) {
                for (unsigned m = masks[k]; m; m &= m - 1) {
                    char *lf = scan + 32*k + __builtin_ctz(m);
                    const size_t length = size_t(lf - line);
                    if (length > 63) goto framed; // preserve original long-line/refill path
                    rows[indexed].text = line;
                    rows[indexed++].text_size = length;
                    line = lf + 1;
                    if (indexed == capacity) goto framed;
                }
            }
            scan += 256;
            if (scan - line >= 64) break;
        }
      framed:
        if (indexed < 4) return 0;
        size_t done = 0;
        for (; done + 4 <= indexed; done += 4) {
            // Four independent starts: decoding lane 0's second port does not
            // determine the address of lane 1. Keep the four calls independent.
            const bool a = parse_indexed_row(rows[done], ports);
            const bool b = parse_indexed_row(rows[done+1], ports);
            const bool c = parse_indexed_row(rows[done+2], ports);
            const bool d = parse_indexed_row(rows[done+3], ports);
            if (!(a & b & c & d)) break;
        }
        if (done + 4 > indexed)
            while (done < indexed && parse_indexed_row(rows[done], ports)) ++done;
        // A failed group is wholly uncommitted and is reparsed by the old
        // code. No buffer refill or move occurs while any Row.text is live.
        if (done) at_ = done == indexed ? line : const_cast<char *>(rows[done].text);
        return done;
    }
#endif
    bool refill() {
#ifdef CSV_IO_WINDOW_MMAP
        if(window_.enabled)return window_.refill(at_,end_,eof_,buffer_.data());
#endif
        size_t carry = end_ - at_;
        if(carry<=4096) {
            char* aligned=buffer_.data()+4096;
            if(carry)std::memmove(aligned-carry,at_,carry);
            const size_t got=std::fread(aligned,1,read_quantum_,file_);
            if(!got) {
                if(std::ferror(file_))throw std::runtime_error("CSV read failed");
                eof_=true;
            }
            at_=aligned-carry;end_=aligned+got;
            std::memset(end_,0,64);
            return got>0;
        }
        if (carry)
            std::memmove(buffer_.data(), at_, carry);
#ifdef RING_STAGE_PROFILE
        ring_stage_profile::IOProbe profile_io(ring_stage_profile::reads);
#endif
        size_t got = std::fread(buffer_.data() + carry, 1, buffer_.size() - 65 - carry, file_);
#ifdef RING_STAGE_PROFILE
        profile_io.finish(got);
#endif
        if (!got) {
            if (std::ferror(file_))
                throw std::runtime_error("CSV read failed");
            eof_ = true;
        }
        at_ = buffer_.data();
        end_ = at_ + carry + got;
        std::memset(end_, 0, 64);
        return got > 0;
    }
    bool next_line(const char *&first, const char *&last) {
        for (;;) {
            char *nl = static_cast<char *>(std::memchr(at_, '\n', end_ - at_));
            if (nl) {
                first = at_;
                last = nl;
                at_ = nl + 1;
                return true;
            }
            if (eof_) {
#ifdef CSV_IO_WINDOW_MMAP
                // fread learns EOF only after another read: a full buffer
                // without LF is rejected before that read. Preserve this edge.
                if(window_.enabled && static_cast<size_t>(end_-at_)==buffer_.size()-65)
                    throw std::runtime_error("CSV row exceeds read buffer");
#endif
                if (at_ == end_)
                    return false;
                first = at_;
                last = end_;
                at_ = end_;
                return true;
            }
            if (static_cast<size_t>(end_ - at_) == buffer_.size() - 65)
                throw std::runtime_error("CSV row exceeds read buffer");
            refill();
        }
    }

  public:
    explicit Reader(const char *path, size_t buffer_bytes = 16 * 1024 * 1024)
        : read_quantum_(buffer_bytes), file_(std::fopen(path, "rb")), buffer_(buffer_bytes + 4096 + 65) {
        if (!file_)
            throw std::runtime_error("cannot open input CSV");
        std::setvbuf(file_, nullptr, _IONBF, 0);
        at_ = end_ = buffer_.data();
#ifdef CSV_IO_WINDOW_MMAP
        window_.configure(file_,buffer_bytes);
#endif
        const char *a, *b;
        if (!next_line(a, b) || b - a < 7 || std::memcmp(a, "From,To", 7))
            throw std::runtime_error("missing From,To CSV header");
    }
    ~Reader() {
        if (file_)
            std::fclose(file_);
    }
    // Optimized valid-input path: the fixed pin grammar identifies both fields;
    // scanning for a newline is unnecessary except at a refill boundary.
    bool next_fast(Row &row, const PortMap &ports) {
        if (end_ - at_ < 64)
            return next(row, ports);
#ifdef CSV_IO_WINDOW_MMAP
        if(window_.enabled && !std::memchr(at_,'\n',64))return next(row,ports);
#endif
        row.text = at_;
        auto &q = row.query;
        const char *p;
        if (!simd_parse_pair(at_, ports, q, p)) {
            p = parse_pin(at_, ports, q.x1, q.y1, q.portid1);
            while (*p == ' ' || *p == '\t')
                ++p;
            p = parse_pin(p + 1, ports, q.x2, q.y2, q.portid2);
        }
        row.text_size = p - at_;
        while (*p != '\n')
            ++p;
        at_ = const_cast<char *>(p + 1);
        return true;
    }
    size_t next_batch_fast(Row *rows, size_t capacity, const PortMap &ports) {
        size_t count = 0;
#ifdef CSV_IO_INDEXED_BATCH
        if (!capacity) return 0;
#endif
        if (end_ - at_ < 64) {
            if (!next(rows[0], ports))
                return 0;
            count = 1;
        }
#ifdef CSV_IO_INDEXED_BATCH
        count += indexed_batch(rows + count, capacity - count, ports);
#endif
        while (count < capacity && end_ - at_ >= 64) {
#ifdef CSV_IO_TWO_COLUMN_FAST
            // Keep the existing 64-byte readable guard and valid-pin grammar.
            // A completed two-column row needs no separate newline scan.
            const char *p = nullptr;
            const bool pair_parsed = simd_parse_pair(at_, ports, rows[count].query, p);
            if (pair_parsed && p >= at_ && p < at_ + 64) {
                const char *next_at = nullptr;
                if (*p == '\n')
                    next_at = p + 1;
                else if (*p == '\r' && p + 1 < at_ + 64 && p[1] == '\n')
                    next_at = p + 2;
                if (next_at) {
                    Row &row = rows[count++];
                    row.text = at_;
                    row.text_size = p - at_;
                    at_ = const_cast<char *>(next_at);
                    continue;
                }
            }
            // Third columns, whitespace and incomplete lines use the original
            // bounded scan. Never refill while earlier Row.text pointers live.
#endif
            auto b0 = _mm256_loadu_si256((const __m256i *)at_);
            auto b1 = _mm256_loadu_si256((const __m256i *)(at_ + 32));
            uint64_t mask =
                uint32_t(_mm256_movemask_epi8(_mm256_cmpeq_epi8(b0, _mm256_set1_epi8('\n'))));
            mask |= uint64_t(uint32_t(
                        _mm256_movemask_epi8(_mm256_cmpeq_epi8(b1, _mm256_set1_epi8('\n')))))
                    << 32;
            if (!mask)
                break;
            char *next_at = at_ + __builtin_ctzll(mask) + 1;
            Row &row = rows[count++];
            row.text = at_;
            auto &q = row.query;
#ifdef CSV_IO_TWO_COLUMN_FAST
            if (!pair_parsed) {
#else
            const char *p;
            if (!simd_parse_pair(at_, ports, q, p)) {
#endif
                p = parse_pin(at_, ports, q.x1, q.y1, q.portid1);
                while (*p == ' ' || *p == '\t')
                    ++p;
                p = parse_pin(p + 1, ports, q.x2, q.y2, q.portid2);
            }
            row.text_size = p - at_;
            at_ = next_at;
        }
        if (!count) {
            if (!next(rows[0], ports))
                return 0;
            return 1;
        }
        return count;
    }
#ifdef RING_CSV_NORMALIZE_LAYOUT
    size_t next_batch_layout(Row* rows, size_t capacity, const PortMap& ports, NormalizeLayout& layout) {
        if (capacity == 0) return 0;
        layout.span_rows=0;layout.shared_source=false;
        if(layout.prefix_tail) {
            capacity=std::min(capacity,layout.prefix_tail);
            layout.prefix_tail=0;
        }
        if (capacity > NormalizeLayout::capacity) throw std::invalid_argument("CSV layout capacity exceeded");
        size_t count = 0;
        if (__builtin_cpu_supports("bmi2") && end_ - at_ >= 256) {
            count = slash_reader::batch(at_,end_,rows,capacity,ports,layout);
            if (count) {
                for(size_t j=count/8*8; j<count; ++j) rows[j].query=layout.query(j);
                return count;
            }
        }
#ifdef CSV_IO_PAIR_ANCHOR
        // Find one prospective boundary for two consecutive records. The
        // regular first parser validates the boundary before either row can
        // advance the reader. Both calls have a complete readable 64B window.
        while (count + 2 <= capacity && end_ - at_ >= 112) {
            const auto region = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(at_ + 16));
            const unsigned lf = unsigned(_mm256_movemask_epi8(_mm256_cmpeq_epi8(region, _mm256_set1_epi8('\n'))));
            if (!lf) break;
            char* const second = at_ + 17 + __builtin_ctz(lf);
            ParsedWords a, b;
            const char *end_a = nullptr, *end_b = nullptr;
            const bool first_ok = simd_parse_pair(at_, ports, a, end_a);
            if (!first_ok || !(end_a == second-1 || (end_a == second-2 && *end_a == '\r'))) break;
            // Only call the regular grammar decoder on a proven row start.
            // The predicted-success path still uses the independent LF-derived
            // address, so out-of-order execution can issue the second loads early.
            const bool second_ok = simd_parse_pair(second, ports, b, end_b);
            layout.store(count, a);
            rows[count].text = at_;
            rows[count++].text_size = size_t(end_a-at_);
            at_ = second;
            if (!second_ok || end_b < second || end_b >= second + 64) break;
            const char* next = end_b + 1;
            if (*end_b != '\n') {
                if (*end_b != '\r' || next == second + 64 || *next != '\n') break;
                ++next;
            }
            layout.store(count, b);
            rows[count].text = second;
            rows[count++].text_size = size_t(end_b-second);
            at_ = const_cast<char*>(next);
        }
#endif
        while (count < capacity && end_ - at_ >= 64) {
            ParsedWords parsed;
            const char* after = nullptr;
            if (!simd_parse_pair(at_, ports, parsed, after)) break;
            if (after < at_ || after >= at_ + 64) break;
            const char* next_at = after + 1;
            if (*after != '\n') {
                if (*after != '\r' || next_at >= at_ + 64 || *next_at != '\n') break;
                ++next_at;
            }
            layout.store(count, parsed);
            rows[count].text = at_;
            rows[count].text_size = size_t(after - at_);
            at_ = const_cast<char*>(next_at);
            ++count;
        }
        if (!count) {
            // No outstanding spans. The normal reader can refill and may
            // accept a mixture of two/three columns and boundary records.
            count = next_batch_fast(rows, capacity, ports);
            for (size_t i = 0; i < count; ++i) layout.store(i, rows[i].query);
        } else {
            // Only the scalar normalizer and scalar address tail need Row.query.
            for (size_t i = count / 8 * 8; i < count; ++i) rows[i].query = layout.query(i);
        }
        return count;
    }
#endif
    // All returned text pointers stay valid until the next next/next_batch call.
    // A batch stops at a refill boundary, avoiding copies of original CSV fields.
    size_t next_batch(Row *rows, size_t capacity, const PortMap &ports) {
        size_t count = 0;
        while (count < capacity) {
            const char *first;
            const char *last;
            if (count == 0) {
                if (!next_line(first, last))
                    break;
            } else {
                char *nl = static_cast<char *>(std::memchr(at_, '\n', end_ - at_));
                if (!nl)
                    break;
                first = at_;
                last = nl;
                at_ = nl + 1;
            }
            Row &row = rows[count++];
            row.text = first;
            auto &q = row.query;
            const char *p = parse_pin(first, ports, q.x1, q.y1, q.portid1);
            while (*p == ' ' || *p == '\t')
                ++p;
            p = parse_pin(p + 1, ports, q.x2, q.y2, q.portid2);
            row.text_size = p - first;
        }
        return count;
    }
    bool next(Row &row, const PortMap &ports) {
        const char *last;
        if (!next_line(row.text, last))
            return false;
        auto &q = row.query;
        const char *p = parse_pin(row.text, ports, q.x1, q.y1, q.portid1);
        while (*p == ' ' || *p == '\t')
            ++p;
        p = parse_pin(p + 1, ports, q.x2, q.y2, q.portid2);
        row.text_size = p - row.text;
        return true;
    }
};
inline const auto format_codes = []() {
    std::array<uint64_t, 16384> codes{};
    for (unsigned i = 0; i < codes.size(); i++) {
        char b[8] = {};
        char *p = b;
        *p++ = ',';
        p = std::to_chars(p, b + 8, i).ptr;
        *p++ = '\n';
        std::memcpy(&codes[i], b, 8);
        codes[i] |= uint64_t(p - b) << 56;
    }
    return codes;
}();
class Writer {
    FILE *file_;
    std::vector<char> buffer_;
    size_t used_ = 0;
    uint64_t bytes_ = 0;
    bool reserved_ = false;
    void close_failed() noexcept {
        if(!file_)return;
        // used_ may contain a partially written block. Keep the previously
        // confirmed prefix. Never retry that block or report a complete run.
        if(reserved_ && bytes_<=uint64_t(std::numeric_limits<off_t>::max()))
            csv_output_reservation::truncate_to(file_,off_t(bytes_));
        std::fclose(file_);
        file_=nullptr;
    }

  public:
    explicit Writer(const char *path, size_t buffer_bytes = 16 * 1024 * 1024)
        : file_(std::fopen(path, "wb")), buffer_(buffer_bytes + 128) {
        if (!file_)
            throw std::runtime_error("cannot open output CSV");
        std::setvbuf(file_, nullptr, _IONBF, 0);
        std::memcpy(buffer_.data(), "From,To,delay\n", 14);
        used_ = 14;
    }
    void reserve_for_input(const char* input_path) noexcept {
        if(file_ && !bytes_ && used_==14 && !reserved_)
            reserved_=csv_output_reservation::reserve(file_,input_path);
    }
    void finish() {
        if(!file_)return;
        try {
            flush(true);
            csv_output_reservation::check_final(file_,bytes_,reserved_);
        } catch (...) {close_failed();throw;}
        FILE* completed=file_;
        file_=nullptr;
        if(std::fclose(completed)!=0)throw std::runtime_error("close CSV output");
    }
    ~Writer() {
        if(std::uncaught_exceptions()){close_failed();return;}
        try {finish();}catch(...){close_failed();}
    }
    void flush(bool final=false) {
        const size_t count=(final || used_<4096)?used_:(used_&~size_t(4095));
        if (count) {
#ifdef RING_STAGE_PROFILE
            ring_stage_profile::IOProbe profile_io(ring_stage_profile::writes);
#endif
            if (std::fwrite(buffer_.data(), 1, count, file_) != count) {
                close_failed();
                throw std::runtime_error("CSV write failed");
            }
#ifdef RING_STAGE_PROFILE
            profile_io.finish(used_);
#endif
            bytes_+=count;
            used_-=count;
            if(used_)std::memmove(buffer_.data(),buffer_.data()+count,used_);
        }
    }
    inline void write(const Row &row, uint32_t delay) {
        if (used_ + row.text_size + 16 > buffer_.size())
            flush();
        char *p = buffer_.data() + used_;
        size_t len = row.text_size;
        if (len >= 32 && len <= 48) {
            _mm256_storeu_si256((__m256i *)p, _mm256_loadu_si256((const __m256i *)row.text));
            _mm_storeu_si128((__m128i *)(p + len - 16),
                             _mm_loadu_si128((const __m128i *)(row.text + len - 16)));
        } else if (len >= 16 && len < 32) {
            _mm_storeu_si128((__m128i *)p, _mm_loadu_si128((const __m128i *)row.text));
            _mm_storeu_si128((__m128i *)(p + len - 16),
                             _mm_loadu_si128((const __m128i *)(row.text + len - 16)));
        } else
            std::memcpy(p, row.text, len);
        p += len;
        if (delay < 16384) {
            auto c = format_codes[delay];
            std::memcpy(p, &c, 8);
            p += c >> 56;
        } else {
            *p++ = ',';
            p = std::to_chars(p, buffer_.data() + buffer_.size(), delay).ptr;
            *p++ = '\n';
        }
        used_ = p - buffer_.data();
    }
#ifdef CSV_IO_BATCH_WRITER
    void write_spans(const Row* rows,const int* delays,size_t count,const NormalizeLayout& layout) {
        size_t i=0;
        const size_t n=layout.span_rows;
        if(n) {
            if(buffer_.size()-used_ < n*48+48) flush();
            char* cursor=buffer_.data()+used_;
            for(;i<n;++i) {
                const char* text=layout.span_base+layout.boundaries[i];
                const size_t length=layout.boundaries[i+1]-layout.boundaries[i]-1;
                const unsigned value=unsigned(delays[i]);
                if(length>40 || value>=format_codes.size())break;
                std::memcpy(cursor,text,32);
                std::memcpy(cursor+32,text+32,8);
                const uint64_t code=format_codes[value];
                std::memcpy(cursor+length,&code,8);
                cursor+=length+(code>>56);
            }
            used_=cursor-buffer_.data();
            for(;i<n;++i) {
                Row r{};
                r.text=layout.span_base+layout.boundaries[i];
                r.text_size=layout.boundaries[i+1]-layout.boundaries[i]-1;
                write(r,unsigned(delays[i]));
            }
        }
        write_batch(rows+i,delays+i,count-i);
    }

    void write_batch(const Row* rows, const int* delays, size_t n) {
        if (n<=512 && buffer_.size()-used_>=n*48+48) {
            char* cursor=buffer_.data()+used_;
            size_t i=0;
            for(;i<n;++i) {
                const auto len=rows[i].text_size;
                const unsigned delay=unsigned(delays[i]);
                if(len>40 || delay>=format_codes.size())break;
                std::memcpy(cursor,rows[i].text,32);
                std::memcpy(cursor+32,rows[i].text+32,8);
                const uint64_t code=format_codes[delay];
                std::memcpy(cursor+len,&code,8);
                cursor+=len+(code>>56);
            }
            used_=size_t(cursor-buffer_.data());rows+=i;delays+=i;n-=i;
        }
        while(n) {
            auto r=csv_batch_writer::append_prefix(buffer_.data()+used_,buffer_.size()-used_,
                                                   rows,delays,n,format_codes);
            used_+=r.bytes;rows+=r.rows;delays+=r.rows;n-=r.rows;
            if(r.next==csv_batch_writer::Next::flush) flush();
            else if(r.next==csv_batch_writer::Next::scalar_row) {
                write(*rows++,uint32_t(*delays++));--n;
            }
        }
    }
#endif
    uint64_t bytes() const {
        return bytes_ + used_;
    }
};
} // namespace csv_io
