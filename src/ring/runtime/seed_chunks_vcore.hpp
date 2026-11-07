// Frozen lossless ring100 seed load; query and packed fields are unchanged.
#pragma once
#define corepack legacy_corepack
#include "../../tables/core_packed.hpp"
#undef corepack
#include "seed_compact_chunks/codec.hpp"
#include "seed_meta_tile/meta.hpp"
#include "logic_selected/winners.hpp"
namespace corepack {
class Tables : public legacy_corepack::Tables {
  public:
    void load(const std::string& directory, const std::string& suffix, bool need_slopes) {
        if (suffix != "_q2" || need_slopes)
            throw std::runtime_error("ring100 exact seed V requires q2 without slopes");
        for (int sign = 0; sign < 2; ++sign) {
            auto& output = value[sign];
            seed_compact_chunks::decode_canonical_fast(sign, directory, output);
            const std::string stem = directory + "/core69b_s" + std::to_string(sign);
            {
                auto meta = seed_meta_tile::read_meta(stem + "_s160_meta_q2.pack", 2 * seed_compact_chunks::CANONICAL_RECORDS);
                seed_meta_tile::merge(meta, output);
            }
            {
                auto masks = logic_winners::load(directory + "/logic-selected-s" + std::to_string(sign) + ".lwm", sign);
                source_derived::predict_logic_sources_selected(sign, output, masks);
            }
            auto patch = source_derived::read_file(stem + "_derived.sderive");
            source_derived::apply_vertical_patch(sign, patch, output);
        }
    }
};
}
