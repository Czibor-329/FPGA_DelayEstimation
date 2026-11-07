#pragma once

// Included inside csv_io. Each canonical endpoint has 1..3 digits per axis.
// The first port occupies 4..7 bytes, fixing the second endpoint's lane offset.
namespace full_row_shuffle {
struct alignas(32) Mask { uint8_t byte[32]{}; };
inline constexpr auto masks = [] {
    std::array<Mask, 9 * 9 * 4> table{};
    for (unsigned nx = 1; nx <= 3; ++nx) for (unsigned ny = 1; ny <= 3; ++ny) {
        const unsigned first = 3 * (nx - 1) + ny - 1;
        for (unsigned tx = 1; tx <= 3; ++tx) for (unsigned ty = 1; ty <= 3; ++ty) {
            const unsigned second = 3 * (tx - 1) + ty - 1;
            for (unsigned port = 4; port <= 7; ++port) {
                const unsigned comma = 6 + nx + ny + port;
                auto& m = table[(first * 9 + second) * 4 + port - 4];
                for (auto& byte : m.byte) byte = 0x80;
                for (unsigned i = 0; i < nx; ++i) m.byte[3-nx+i] = 4+i;
                for (unsigned i = 0; i < ny; ++i) m.byte[7-ny+i] = 5+nx+i;
                for (unsigned i = 0; i < tx; ++i) m.byte[16+3-tx+i] = comma+5+i-16;
                for (unsigned i = 0; i < ty; ++i) m.byte[16+7-ty+i] = comma+6+tx+i-16;
            }
        }
    }
    return table;
}();

inline bool lookup(unsigned underscores, unsigned comma, unsigned slash1, unsigned slash2,
                   __m256i& shuffle) {
    // In bytes [5,7] the coordinate underscore is one-hot (1,2,4).
    // Dropping its low bit gives x_width-1 without counting trailing zeros.
    // A first-port whitespace suffix longer than the 4..7-byte shapes must
    // take the legacy parser; it can still be a valid noncanonical row.
    const unsigned span = comma - slash1 - 1;
    if (span-4 > 3 || comma > 24) return false;
    const unsigned x1 = (underscores >> 6) & 3;
    const unsigned x2 = (underscores >> (comma+7)) & 3;
    // For an endpoint starting at byte zero, slash=5+nx+ny. Consequently
    // 2*(nx-1)+slash-7 equals its dense (nx-1)*3+(ny-1) shape index.
    const unsigned first = 2*x1 + slash1-7;
    const unsigned second = 2*x2 + slash2-comma-8;
    if (first >= 9 || second >= 9) return false;
    const auto& m = masks[(first*9+second)*4 + span-4];
    shuffle = _mm256_load_si256(reinterpret_cast<const __m256i*>(m.byte));
    return true;
}
} // namespace full_row_shuffle
