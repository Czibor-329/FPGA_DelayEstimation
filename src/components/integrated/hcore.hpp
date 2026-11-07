#include "../../tables/sprint_core_words.hpp"
#include "../source-derived/hdecoder.hpp"
// 横向磁盘字典加载器；恢复完全相同的uint32表，查询逻辑不变。
#define hcorepack legacy_hcorepack
#include "../../model/hcore_packed.hpp"
#undef hcorepack
#pragma once
#include <array>
#include <vector>
#include <string>
#include <fstream>
#include <stdexcept>
#include <cstdint>
#include <lzma.h>
#include <cstring>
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
        for (int s = 0; s < 1; s++) {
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
                // HMDICT1保存(c,d)联合值的L1小字典；不展开双字节平面。
                if (meta_dy_delta || !normalize_dominant || radius != 48 || quant != 4)
                    throw std::runtime_error("HMDICT1 requires normalized H48q4");
                const auto path = stem + "_meta0.hmdict";
                std::ifstream f(path, std::ios::binary | std::ios::ate);
                if (!f) throw std::runtime_error("missing " + path);
                const size_t size = size_t(f.tellg());
                f.seekg(0);
                std::vector<uint8_t> bytes(size);
                if (size < 64 || !f.read((char*)bytes.data(), size))
                    throw std::runtime_error("short HMDICT1");
                auto read32 = [&](size_t at) {
                    return uint32_t(bytes[at]) | uint32_t(bytes[at+1])<<8 |
                        uint32_t(bytes[at+2])<<16 | uint32_t(bytes[at+3])<<24;
                };
                auto read64 = [&](size_t at) {
                    return uint64_t(read32(at)) | uint64_t(read32(at+4))<<32;
                };
                const unsigned dictionary_count = read32(12);
                if (std::memcmp(bytes.data(), "HMDICT1\0", 8) || read32(8) != 1 ||
                    dictionary_count == 0 || dictionary_count > 255 || read64(16) != N ||
                    read64(24) != 0 || size != 64 + 2*dictionary_count + N)
                    throw std::runtime_error("unsupported HMDICT1 header");
                // 将小字典直接展开成运行时位字段，逐记录只需一次L1查表。
                uint32_t dictionary[256];
                std::fill(std::begin(dictionary),std::end(dictionary),uint32_t(1)<<31);
                static constexpr unsigned cd[2][7] = {{0,1,2,3,8,9,9},{0,4,6,7,8,9,10}};
                for (unsigned j=0;j<dictionary_count;++j) {
                    unsigned d=bytes[64+2*j], c=bytes[65+2*j];
                    if(c>6) throw std::runtime_error("HMDICT1 cost overflow");
                    unsigned runtime_delta=d==255 ? 6*cd[s][c] : 2*d;
                    if(runtime_delta>255) throw std::runtime_error("HMDICT1 delta overflow");
                    dictionary[j]=(uint32_t(c)<<12)|(uint32_t(runtime_delta)<<16);
                }
                const uint8_t* ranks = bytes.data() + 64 + 2*dictionary_count;
                for (size_t src = 0; src < 208; src++)
                    for (size_t p = 0; p < 160; p++)
                        for (size_t y = 0; y < Y; y++)
                            for (size_t r = 0; r < 10; r++) {
                                size_t k = ((src * 160 + p) * Y + y) * 10 + r,
                                       index = ((src * Y + y) * 10 + r) * 160 + p;
                                const unsigned rank = ranks[k];
                                if (rank >= dictionary_count)
                                    throw std::runtime_error("HMDICT1 rank overflow");
                                value[s][index] |= dictionary[rank];
                            }
            }
        }
        hsource_derived::load_horizontal(1, dir, value[1]);
    }
};
}
