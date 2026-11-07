#pragma once

// Include inside namespace csv_io, after Query and PortMap. The caller has
// already established that p points to at least 64 readable bytes.
namespace decimal_pair_detail {

// The key is (first low nibble, second low nibble, third low nibble).
// Both '_' and '/' have low nibble 15. The caller checks the exact byte.
inline constexpr auto decimal_codes = [] {
    std::array<uint16_t, 4096> table{};
    for (unsigned key = 0; key < table.size(); ++key) {
        const unsigned a = key >> 8, b = (key >> 4) & 15, c = key & 15;
        if (a > 9) continue;
        if (b == 15) table[key] = uint16_t((1u << 10) | a);
        else if (b <= 9 && c == 15) table[key] = uint16_t((2u << 10) | (10*a + b));
        else if (b <= 9 && c <= 9) table[key] = uint16_t((3u << 10) | (100*a + 10*b + c));
    }
    return table;
}();

struct Decimal {
    uint32_t word;
    uint16_t code;

    unsigned width() const { return code >> 10; }
    uint16_t value() const { return code & 1023u; }

    bool matches(unsigned separator, unsigned maximum) const {
        const unsigned bits = 8 * width(); // 0, 8, 16 or 24
        const uint32_t digit_bytes = (uint32_t(1) << bits) - 1;
        const uint32_t wrong_high_nibble = (word ^ 0x30303030u) & 0xf0f0f0f0u;
        return code != 0 && value() <= maximum && !(wrong_high_nibble & digit_bytes) &&
               ((word >> bits) & 255u) == separator;
    }
};

inline uint32_t load_word(const char *p) {
    uint32_t value;
    std::memcpy(&value, p, sizeof value);
    return value;
}

inline Decimal decode(const char *p) {
    const uint32_t word = load_word(p);
    // On little-endian x86 the three source nibbles occupy bits 0, 8 and
    // 16. The multiply moves them into bits 24, 20 and 16 respectively.
    const unsigned key = (((word & 0x000f0f0fu) * 0x01001001u) >> 16) & 4095u;
    return {word, decimal_codes[key]};
}

} // namespace decimal_pair_detail

inline bool decimal_lut_pair(const char *p, const PortMap &ports, Query &q, const char *&end) {
    using namespace decimal_pair_detail;
    const auto first = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(p));
    const unsigned commas = unsigned(_mm256_movemask_epi8(
        _mm256_cmpeq_epi8(first, _mm256_set1_epi8(','))));
    if (!commas) return false;

    const char *comma = p + __builtin_ctz(commas);
    const char *second = comma + 1;
    constexpr uint32_t pin_prefix = uint32_t('S') | (uint32_t('R') << 8) |
                                    (uint32_t('B') << 16) | (uint32_t('_') << 24);
    if (load_word(p) != pin_prefix || load_word(second) != pin_prefix) return false;

    // Both starts are known before either endpoint's port lookup. A rejected
    // decimal has width zero, so speculative y loads also stay in the window.
    const Decimal x1 = decode(p + 4), x2 = decode(second + 4);
    const char *y1_start = p + 5 + x1.width();
    const char *y2_start = second + 5 + x2.width();
    const Decimal y1 = decode(y1_start), y2 = decode(y2_start);
    if (!x1.matches('_', 119) || !x2.matches('_', 119) ||
        !y1.matches('/', 549) || !y2.matches('/', 549)) return false;

    const char *port1 = y1_start + y1.width() + 1;
    const char *port2 = y2_start + y2.width() + 1;
    uint16_t id1, id2;
    const char *end1 = ports.parse(port1, id1);
    const char *end2 = ports.parse(port2, id2);
    // A descriptor length fits four bits. Even with the comma at byte 31,
    // end2 is at most p+59, leaving room for the CRLF check.
    if (end1 == port1 || end1 != comma || end2 == port2) return false;
    if (*end2 != '\n' && !(*end2 == '\r' && end2[1] == '\n')) return false;

    q = Query{x1.value(), y1.value(), id1, x2.value(), y2.value(), id2};
    end = end2;
    return true;
}
