#include "../src/components/endpoint/endpoint-exact.hpp"
#include "../src/components/forest/features2.hpp"
#include "../src/components/endpoint/near_features.hpp"
#include <fstream>
#include <iostream>
#include <string>

namespace {
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
void selftest() {
    auto upper = near_correction::block_descriptor(75, 348, 90, 349, 1, 1, 256, true, false);
    require(upper.eligible && upper.escape_row == 350 && upper.source_distance == 2 &&
            upper.target_distance == 1 && upper.gap_extra == 16, "upper block-edge contract");
    auto lower = near_correction::block_descriptor(75, 301, 90, 302, 1, 1, 256, true, false);
    require(lower.eligible && lower.escape_row == 299 && lower.source_distance == 2 &&
            lower.target_distance == 3 && lower.gap_extra == 0, "lower block-edge contract");
    require(!near_correction::block_descriptor(75, 548, 90, 549, 1, 1, 256, true, false).eligible,
            "row 550 is outside the board");
    require(!near_correction::block_descriptor(109, 548, 110, 549, 1, 1, 256, true, false).eligible,
            "ordinary board edge is not a block crossing");
    require(!near_correction::block_descriptor(75, 348, 90, 349, 15, 1, 256, true, false).eligible,
            "unprojected displacement must not enter compressed branch");
    require(!near_correction::block_descriptor(75, 348, 90, 349, 1, 1, 256, false, false).eligible,
            "invalid gate");
    require(near_correction::open_distances(0).lower == 999 &&
            near_correction::open_distances(549).upper == 999 &&
            near_correction::open_distances(348).upper == 2, "open-line sentinel contract");
    require(!near_correction::broad_near_gate(1, 1, true, true), "identity gate");
}
}

int main(int argc, char** argv) {
    try {
        selftest();
        if (argc == 2 && std::string(argv[1]) == "--selftest") {
            std::cout << "{\"contract_version\":1,\"status\":\"passed\",\"labels_used\":0,\"path_search\":0}\n";
            return 0;
        }
        if (argc != 3) throw std::runtime_error("usage: export_near_features output.csv output.hpp | --selftest");
        require(!std::ifstream(argv[1]).good() && !std::ifstream(argv[2]).good(), "refusing to overwrite output");
        endpoint_distill::Features features;
        dual150::Context context(features.class_ids(), features.groups, features.class_ids());
        std::vector<int> side(features.groups, -1);
        for (int q = 0; q < 8; ++q) for (int site = 0; site < arch::W * arch::H; ++site) {
            if (!arch::exists[site]) continue;
            auto id = features.class_ids()[q * arch::W * arch::H + site];
            require(side[id] == -1 || side[id] == q, "class shared across side/quadrant unexpectedly");
            side[id] = q;
        }
        std::ofstream csv(argv[1]), header(argv[2]);
        require(bool(csv) && bool(header), "cannot open export output");
        csv << "class_id,sideq,profile,boundary_code,fee_code,min_positive_fee,valid_mask,change_mask,max_fee,min_fee";
        for (int type = 0; type < 16; ++type) csv << ",valid_" << type << ",change_" << type << ",fee_" << type;
        csv << '\n';
        header << "#pragma once\n#include <cstdint>\nnamespace near_correction_export {\n"
               << "inline constexpr int CONTRACT_VERSION=1;\ninline constexpr int CLASS_COUNT=" << features.groups << ";\n"
               << "inline constexpr uint8_t CLASS_PROFILE[CLASS_COUNT]={\n";
        for (size_t id = 0; id < features.groups; ++id) {
            require(side[id] >= 0, "class has no physical representative");
            const auto& profile = context.profile[id];
            auto code = near_correction::compact_profile(profile, side[id] & 3);
            csv << id << ',' << side[id] << ',' << int(code.profile) << ',' << int(code.boundary) << ',' << int(code.fee)
                << ',' << code.min_positive_fee << ',' << profile.valid_mask << ',' << profile.change_mask
                << ',' << profile.max_fee << ',' << profile.min_fee;
            for (auto net : profile.net) csv << ',' << net[0] << ',' << net[1] << ',' << net[2];
            csv << '\n';
            header << int(code.profile) << ',';
            if ((id & 31) == 31) header << '\n';
        }
        header << "\n};\n}\n";
        csv.flush(); header.flush();
        require(bool(csv) && bool(header), "export write failure");
        std::cout << "{\"contract_version\":1,\"classes\":" << features.groups
                  << ",\"profile_limit\":128,\"labels_used\":0,\"path_search\":0,\"geometry_selftest\":\"passed\"}\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
