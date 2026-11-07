#pragma once
#include "huge_allocator_pool.hpp"
#include <vector>
#include <string>
#include <cstdio>
#include <stdexcept>
namespace expanded_slopes {
inline void load(HugeVector<uint16_t> &out, const std::string &path) {
    constexpr size_t N = size_t(208) * 2 * 10 * 12 * 288;
    std::vector<uint8_t> bytes(N * 2);
    FILE *f = fopen(path.c_str(), "rb");
    if (!f)
        throw std::runtime_error("missing expanded slopes " + path);
    bool good =
        fread(bytes.data(), 1, bytes.size(), f) == bytes.size() && fgetc(f) == EOF && !ferror(f);
    fclose(f);
    if (!good)
        throw std::runtime_error("expanded slope size/read " + path);
    out.resize(N);
    for (size_t src = 0; src < 208; src++)
        for (size_t t = 0; t < 288; t++)
            for (size_t sg = 0; sg < 2; sg++)
                for (size_t rx = 0; rx < 10; rx++)
                    for (size_t ry = 0; ry < 12; ry++) {
                        size_t k = ((((src * 288 + t) * 2 + sg) * 10 + rx) * 12 + ry),
                               index = (((src * 2 + sg) * 10 + rx) * 12 + ry) * 288 + t;
                        out[index] = uint16_t(bytes[k]) | (uint16_t(bytes[N + k]) << 8);
                    }
}
}
