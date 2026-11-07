#include "../tables/sprint_core_words.hpp"
#pragma once
#include <array>
#include <vector>
#include <string>
#include <fstream>
#include <stdexcept>
#include <cstdint>
#include <lzma.h>
namespace hcorepack {
class Tables {
    static std::vector<uint8_t> read_xz(const std::string &name, size_t expected) {
        // Prefer already unpacked transformed arrays when supplied with the model.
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
    std::array<sprint_storage::CoreWords,2> value;
    int radius = 36, quant = 4;
    // Runtime word: low12=fast intercept+64, bits12..15=slow cost index,
    // bits16..23=(fast-slow intercept)/2. H slope cost arrays are in hfamily.cpp.
    void load(const std::string &dir = "runtime/assets", int requested_radius = 36,
              int requested_quant = 4, bool meta_dy_delta = false,
              bool normalize_dominant = false) {
        radius = requested_radius;
        quant = requested_quant;
        const size_t Y = 2 * radius + 1, N = size_t(208) * Y * 10 * 160;
        const unsigned ds = quant > 1 ? quant / 2 : 1;
        for (int s = 0; s < 2; s++) {
            auto stem = dir + "/hcore" + std::to_string(radius) + "q" + std::to_string(quant) +
                        (normalize_dominant ? "n" : "") + "_s" + std::to_string(s);
            value[s].resize(N);
            {
                auto bytes = read_xz(stem + "_fast.pack.xz", N * 2);
                for (size_t src = 0; src < 208; src++)
                    for (size_t p = 0; p < 160; p++)
                        for (size_t y = 0; y < Y; y++)
                            for (size_t r = 0; r < 10; r++) {
                                size_t k = ((src * 160 + p) * Y + y) * 10 + r,
                                       index = ((src * Y + y) * 10 + r) * 160 + p;
                                int v = int16_t(uint16_t(bytes[k]) | (uint16_t(bytes[N + k]) << 8));
                                if (y >= 12)
                                    v += value[s][index - 12 * 10 * 160] / quant;
                                v *= quant;
                                if (v < 0 || v >= 4096)
                                    throw std::runtime_error("hcore base overflow");
                                value[s][index] = v;
                            }
            }
            {
                auto bytes =
                    read_xz(stem + (meta_dy_delta ? "_meta.pack.xz" : "_meta0.pack.xz"), N * 2);
                for (size_t src = 0; src < 208; src++)
                    for (size_t p = 0; p < 160; p++)
                        for (size_t y = 0; y < Y; y++)
                            for (size_t r = 0; r < 10; r++) {
                                size_t k = ((src * 160 + p) * Y + y) * 10 + r,
                                       index = ((src * Y + y) * 10 + r) * 160 + p;
                                uint8_t d = bytes[k], c = bytes[N + k];
                                if (meta_dy_delta && y >= 12) {
                                    auto prev = value[s][index - 12 * 10 * 160];
                                    d = uint8_t(d + ((prev >> 16) & 255) / ds);
                                    c = uint8_t(c + ((prev >> 12) & 15));
                                }
                                static constexpr unsigned cd[2][7] = {{0, 1, 2, 3, 8, 9, 9},
                                                                      {0, 4, 6, 7, 8, 9, 10}};
                                if (c > 6)
                                    throw std::runtime_error("hcore cost index overflow");
                                unsigned runtime_delta = (normalize_dominant && d == 255)
                                                             ? 6 * cd[s][c]
                                                             : unsigned(d) * ds;
                                if (runtime_delta > 255)
                                    throw std::runtime_error("hcore meta overflow");
                                value[s][index] |= (uint32_t(c) << 12) | (runtime_delta << 16);
                            }
            }
        }
    }
};
}
