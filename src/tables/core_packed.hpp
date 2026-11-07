#include "sprint_core_words.hpp"
#pragma once
#include <array>
#include <vector>
#include <string>
#include <fstream>
#include <stdexcept>
#include <cstdint>
#include <lzma.h>
namespace corepack {
class Tables {
    static constexpr size_t N = size_t(208) * 139 * 12 * 160, NS = size_t(208) * 2 * 10 * 12 * 160;
    static std::vector<uint8_t> read_xz(const std::string &name, size_t expected) {
        // Submission unpacking may already have decompressed the transformed arrays.
        // Prefer those bytes; the in-process XZ path remains an identical fallback.
        if (name.size() > 3 && name.compare(name.size() - 3, 3, ".xz") == 0) {
            std::string raw_name = name.substr(0, name.size() - 3);
            std::ifstream raw(raw_name, std::ios::binary | std::ios::ate);
            if (raw) {
                if (size_t(raw.tellg()) != expected)
                    throw std::runtime_error("raw size " + raw_name);
                raw.seekg(0);
                std::vector<uint8_t> out(expected);
                if (!raw.read((char *)out.data(), expected))
                    throw std::runtime_error("read " + raw_name);
                return out;
            }
        }
        std::ifstream f(name, std::ios::binary | std::ios::ate);
        if (!f)
            throw std::runtime_error("missing " + name);
        size_t n = f.tellg();
        f.seekg(0);
        std::vector<uint8_t> compressed(n), out(expected);
        if (!f.read((char *)compressed.data(), n))
            throw std::runtime_error("read " + name);
        uint64_t memory = uint64_t(1) << 31;
        size_t inpos = 0, outpos = 0;
        auto e = lzma_stream_buffer_decode(&memory, 0, nullptr, compressed.data(), &inpos, n,
                                           out.data(), &outpos, expected);
        if (e != LZMA_OK || outpos != expected || inpos != n)
            throw std::runtime_error("xz decode " + name);
        return out;
    }

  public:
    // Each entry: bits0..11=fast intercept+64; bits12..14=slow slope index;
    // bits16..23=half of (fast-slow intercept). Slope indexes use the six-cost arrays.
    std::array<sprint_storage::CoreWords,2> value;
    // Each slope word: low8=fast positive-X slope, high8=slow positive-X slope.
    std::array<std::vector<uint16_t>, 2> slope;
    void load_sign(int s, const std::string &dir = "runtime/assets",
                   const std::string &meta_suffix = "", bool need_slopes = true) {
        {
            auto stem = dir + "/core69b_s" + std::to_string(s);
            value[s].resize(N);
            {
                auto bytes = read_xz(stem + "_fast.pack.xz", N * 2);
                for (size_t src = 0; src < 208; src++)
                    for (size_t p = 0; p < 160; p++)
                        for (size_t x = 0; x < 139; x++)
                            for (size_t r = 0; r < 12; r++) {
                                size_t k = ((src * 160 + p) * 139 + x) * 12 + r,
                                       index = ((src * 139 + x) * 12 + r) * 160 + p;
                                int v = int16_t(uint16_t(bytes[k]) | (uint16_t(bytes[N + k]) << 8));
                                if (x >= 10)
                                    v += value[s][index - 10 * 12 * 160];
                                if (v < 0 || v >= 4096)
                                    throw std::runtime_error("base overflow");
                                value[s][index] = v;
                            }
            }
            {
                auto bytes = read_xz(stem + "_meta" + meta_suffix + ".pack.xz", N * 2);
                for (size_t src = 0; src < 208; src++)
                    for (size_t p = 0; p < 160; p++)
                        for (size_t x = 0; x < 139; x++)
                            for (size_t r = 0; r < 12; r++) {
                                size_t k = ((src * 160 + p) * 139 + x) * 12 + r,
                                       index = ((src * 139 + x) * 12 + r) * 160 + p;
                                value[s][index] |=
                                    (uint32_t(bytes[N + k]) << 12) | (uint32_t(bytes[k]) << 16);
                            }
            }
            if (need_slopes) {
                auto bytes = read_xz(stem + "_slopes.pack.xz", NS * 2);
                slope[s].resize(NS);
                for (size_t src = 0; src < 208; src++)
                    for (size_t sign = 0; sign < 2; sign++)
                        for (size_t p = 0; p < 160; p++)
                            for (size_t rx = 0; rx < 10; rx++)
                                for (size_t ry = 0; ry < 12; ry++) {
                                    size_t k = ((((src * 2 + sign) * 160 + p) * 10 + rx) * 12 +
                                                ry) *
                                               2,
                                           index =
                                               (((src * 2 + sign) * 10 + rx) * 12 + ry) * 160 + p;
                                    int a = int(int8_t(bytes[k])) + 125,
                                        b = int(int8_t(bytes[k + 1])) + 125;
                                    slope[s][index] = uint16_t(a) | (uint16_t(b) << 8);
                                }
            }
        }
    }
    void release_sign(int s) {
        sprint_storage::CoreWords().swap(value[s]);
        std::vector<uint16_t>().swap(slope[s]);
    }
    void load(const std::string &dir = "runtime/assets", const std::string &meta_suffix = "",
              bool need_slopes = true) {
        for (int s = 0; s < 2; s++)
            load_sign(s, dir, meta_suffix, need_slopes);
    }
};
}
