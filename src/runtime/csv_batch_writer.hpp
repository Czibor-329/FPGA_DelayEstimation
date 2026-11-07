#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace csv_batch_writer {

enum class Next { continue_batch, flush, scalar_row };

struct Result {
    std::size_t rows;
    std::size_t bytes;
    Next next;
};

inline constexpr std::size_t max_batch_rows = 256;
inline constexpr std::size_t min_text_bytes = 24;
inline constexpr std::size_t max_text_bytes = 40;
inline constexpr std::size_t format_count = 16384;
inline constexpr std::size_t max_suffix_bytes = 7; // ",16383\n"
inline constexpr std::size_t max_row_bytes = max_text_bytes + max_suffix_bytes;

// Encode a prefix of up to 256 rows (also accepts 128-row batches and tails).
// rows[].text points to exactly text_size readable bytes, disjoint from output.
// Use csv_io::format_codes, whose high byte gives the logical suffix length.
// Output holds capacity WRITABLE bytes including scratch past the returned
// logical end. Commit only result.bytes to Writer::used_. A scalar_row stop
// leaves that row unconsumed. A flush stop makes no writes and consumes no rows.
template <class Row, class Delay>
inline Result append_prefix(char* output, std::size_t capacity,
                            const Row* rows, const Delay* delays, std::size_t count,
                            const std::array<std::uint64_t, format_count>& codes) {
    if (count == 0)
        return {0, 0, Next::continue_batch};

    std::size_t limit = std::min(count, max_batch_rows);
    // Each row advances by at most 47 bytes. Its last store touches at most
    // 48 bytes from that row's start. Only the final row needs a guard byte
    // beyond the worst-case aggregate size. limit <= 256 prevents overflow.
    if (capacity < limit * max_row_bytes + 1) {
        if (capacity < max_row_bytes + 1)
            return {0, 0, Next::flush};
        limit = (capacity - 1) / max_row_bytes;
    }

    char* cursor = output;
    for (std::size_t i = 0; i < limit; ++i) {
        const std::size_t length = rows[i].text_size;
        const auto delay = static_cast<std::uint32_t>(delays[i]);
        if ((length - min_text_bytes > max_text_bytes - min_text_bytes) |
            (delay >= format_count))
            return {i, static_cast<std::size_t>(cursor - output), Next::scalar_row};

        // The first 24 and final 16 bytes cover every length in [24, 40].
        // All three constant-size reads stay within this row, including when
        // it ends at a protected page. The overlap copies identical bytes.
        const char* source = rows[i].text;
        std::memcpy(cursor, source, 16);
        std::memcpy(cursor + 16, source + 16, 8);
        std::memcpy(cursor + length - 16, source + length - 16, 16);

        const std::uint64_t suffix = codes[delay];
        std::memcpy(cursor + length, &suffix, sizeof(suffix));
        cursor += length + (suffix >> 56);
    }
    return {limit, static_cast<std::size_t>(cursor - output), Next::continue_batch};
}

} // namespace csv_batch_writer
