#pragma once
// Lossless runtime-only packing. The frozen phase asset and every table value
// remain unchanged; the decoder writes directly to its final packed arena.
#include "../decoder_separate.hpp"
#include <limits>

namespace ring12 {
inline constexpr size_t ELEMENTS = size_t(208) * 73 * 24 * 288;
inline constexpr size_t PACKED_BYTES = ELEMENTS / 2 * 3;
inline constexpr size_t PADDING_BYTES = 3;
static_assert(ELEMENTS % 2 == 0, "complete packed pairs");

inline constexpr size_t byte_offset(size_t index) noexcept {
    return index + (index >> 1);
}
inline constexpr unsigned shift(size_t index) noexcept {
    return unsigned(index & 1) * 4;
}
inline uint16_t read_scalar(const void *address, unsigned bits) noexcept {
    uint32_t word;
    std::memcpy(&word, address, sizeof(word));
    return uint16_t((word >> bits) & 4095);
}
inline void store(uint8_t *destination, size_t index, unsigned value) {
    ring_codec_separate::require(value <= 4095, "ring12 value exceeds lossless width");
    uint8_t *p = destination + index / 2 * 3;
    if (index & 1) {
        p[1] = uint8_t((p[1] & 15) | ((value & 15) << 4));
        p[2] = uint8_t(value >> 4);
    } else {
        p[0] = uint8_t(value);
        p[1] = uint8_t((p[1] & 240) | (value >> 8));
    }
}

// The C36 predictor is unchanged. A source consumes only its residual stream
// and escapes; no complete u16 ring or second permanent arena is allocated.
inline void load(const std::string &path, const uint16_t *core73, uint8_t *packed) {
    using namespace ring_codec_separate;
    std::unique_ptr<FILE, decltype(&fclose)> f(fopen(path.c_str(), "rb"), &fclose);
    require(bool(f), "missing ring edge codec");
    char magic[8];
    read(f.get(), magic, 8);
    require(!memcmp(magic, "RPHAv1\0\0", 8), "bad ring phase magic");
    require(u32(f.get()) == 208 && u32(f.get()) == 73 && u32(f.get()) == 24 &&
                u32(f.get()) == 288 && u32(f.get()) == 2,
            "ring phase dimensions/predictor mismatch");
    std::vector<int8_t> codes(VALUES);
    std::vector<int16_t> escapes;
    for (size_t source = 0; source < SOURCES; ++source) {
        require(u32(f.get()) == source, "ring source order mismatch");
        uint32_t count = u32(f.get());
        require(count <= VALUES, "ring escape count overflow");
        read(f.get(), codes.data(), codes.size());
        escapes.resize(count);
        read(f.get(), escapes.data(), count * 2);
        size_t k = 0, escape = 0;
        for (int t = 0; t < int(T); ++t)
            for (int x = 0; x < int(X); ++x) {
                const uint16_t *row = core73 + (source * X + x) * 73 * T;
                for (int yi = 0; yi < int(Y); ++yi) {
                    int residual = codes[k++];
                    if (residual == -128) {
                        require(escape < escapes.size(), "missing ring escape");
                        residual = escapes[escape++];
                        require(residual < -127 || residual > 127, "noncanonical ring escape");
                    }
                    int edge = row[size_t(reference_dy(yi) + 36) * T + t];
                    int value = prediction(edge, yi) + residual;
                    require(value >= 0 && value <= 4095, "ring12 value overflow");
                    size_t index = ((source * X + x) * Y + yi) * T + t;
                    store(packed, index, unsigned(value));
                }
            }
        require(k == VALUES && escape == escapes.size(), "unused ring codes/escapes");
    }
    require(fgetc(f.get()) == EOF && !ferror(f.get()), "trailing ring edge data");
    std::memset(packed + PACKED_BYTES, 0, PADDING_BYTES);
}
}
