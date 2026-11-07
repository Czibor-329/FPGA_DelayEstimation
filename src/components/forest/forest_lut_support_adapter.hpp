#pragma once
// NEW FITTED MODEL, not a lossless representation of the original four trees.
// U01..05 fixed-table fit: 1895 changed keys, no new feature/key/lookup.
// fitted_lut.i8 SHA256:
// 958eeeeeb63b6098c03974a8d92ce904cdcc169ce69b609bf3de54f34b8b6df5
// Select only through RING_FOREST_LUT_TABLE_HEADER, before any default LUT
// include. The original header is retained under a private identity namespace.
// Its TABLE is never odr-used here: production lookup refers to the one fitted
// array below. Check emitted symbols/sections in the eventual release build.
#ifdef compact_forest4_lut
#error "Do not predefine compact_forest4_lut when including the fitted adapter"
#endif
#define compact_forest4_lut compact_forest4_lut_base_identity
#include "forest_lut_table.hpp"
#undef compact_forest4_lut
#include "forest_lut_support_u50m.hpp"

namespace compact_forest4_lut {
// This fingerprint binds the ORIGINAL key/base-model contract only.
// It does NOT assert that fitted TABLE values equal original forest leaves.
using compact_forest4_lut_base_identity::MODEL_FINGERPRINT;
using compact_forest4_lut_base_identity::model_fingerprint;
using fitted_lut_support::TABLE_SIZE;
using fitted_lut_support::TABLE; // Alias, not a second array or indirection.
inline constexpr bool IS_FITTED_U50M = true;
inline constexpr bool EQUIVALENT_TO_ORIGINAL_FOREST = false;
inline constexpr int VALUE_MIN = -24, VALUE_MAX = 61;
inline constexpr uint64_t FITTED_TABLE_FINGERPRINT = 0x94d4384094a2d52dULL;

constexpr uint64_t fitted_table_fingerprint() {
    uint64_t h = 14695981039346656037ULL;
    for (int8_t value : TABLE) {
        h ^= uint8_t(value);
        h *= 1099511628211ULL;
    }
    return h;
}
static_assert(MODEL_FINGERPRINT == 0xf8c8fc67ea6bb35cULL,
              "Fixed fitted LUT requires its registered original model identity");
static_assert(TABLE_SIZE == 72576 && sizeof(TABLE) == TABLE_SIZE + 3,
              "Fitted LUT layout or gather guard changed");
static_assert(TABLE[TABLE_SIZE] == 0 && TABLE[TABLE_SIZE + 1] == 0 && TABLE[TABLE_SIZE + 2] == 0,
              "Three zero bytes must guard the final byte-offset AVX2 gather");
static_assert(fitted_table_fingerprint() == FITTED_TABLE_FINGERPRINT,
              "Frozen U50M fitted values changed; register and validate a new model");
}
