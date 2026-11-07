#pragma once
#include "winners.hpp"
#include <cstdio>
#include <memory>
#include <string>

namespace logic_winners {
constexpr size_t ELEMENTS = size_t(48) * 139 * 12;
constexpr size_t HEADER_BYTES = 64;
inline void require(bool ok, const char *message) { if (!ok) throw std::runtime_error(message); }
inline void write(FILE *file, const void *data, size_t bytes) { require(fwrite(data, 1, bytes, file) == bytes, "winner mask write failed"); }
inline void read(FILE *file, void *data, size_t bytes) { require(fread(data, 1, bytes, file) == bytes, "short winner mask"); }
inline void put32(FILE *file, uint32_t value) {
    uint8_t bytes[4] = {uint8_t(value), uint8_t(value >> 8), uint8_t(value >> 16), uint8_t(value >> 24)};
    write(file, bytes, 4);
}
inline uint32_t get32(FILE *file) {
    uint8_t bytes[4]; read(file, bytes, 4);
    return uint32_t(bytes[0]) | (uint32_t(bytes[1]) << 8) | (uint32_t(bytes[2]) << 16) | (uint32_t(bytes[3]) << 24);
}
inline void put64(FILE *file, uint64_t value) { put32(file, uint32_t(value)); put32(file, uint32_t(value >> 32)); }
inline uint64_t get64(FILE *file) { uint64_t value = get32(file); return value | (uint64_t(get32(file)) << 32); }
inline void validate(const std::vector<uint32_t> &masks) {
    require(masks.size() == ELEMENTS, "winner mask dimensions");
    const auto &hops = source_derived::logic_hops();
    for (size_t source = 0; source < 48; ++source) {
        require(hops[source].size() > 0 && hops[source].size() < 32, "winner static hop count");
        const uint32_t allowed = (uint32_t(1) << hops[source].size()) - 1;
        for (size_t point = 0; point < 139 * 12; ++point) {
            uint32_t mask = masks[source * 139 * 12 + point];
            require(mask && !(mask & ~allowed), "winner mask has invalid hop bits");
        }
    }
}
inline void save(const std::string &path, int sign, const std::vector<uint32_t> &masks) {
    validate(masks);
    std::unique_ptr<FILE, decltype(&fclose)> file(fopen(path.c_str(), "wbx"), &fclose);
    require(bool(file), "winner mask exclusive open failed");
    write(file.get(), "LVWMSK1\0", 8);
    for (uint32_t field : {1u, uint32_t(sign), 160u, 208u, 139u, 12u, 160u, 4u}) put32(file.get(), field);
    put64(file.get(), ELEMENTS); put64(file.get(), ELEMENTS * 4); put64(file.get(), 0);
    for (uint32_t mask : masks) put32(file.get(), mask);
    require(fflush(file.get()) == 0, "winner mask flush failed");
}
inline std::vector<uint32_t> load(const std::string &path, int sign) {
    std::unique_ptr<FILE, decltype(&fclose)> file(fopen(path.c_str(), "rb"), &fclose);
    require(bool(file), "winner mask missing");
    char magic[8]; read(file.get(), magic, 8);
    require(!memcmp(magic, "LVWMSK1\0", 8), "winner mask magic");
    for (uint32_t field : {1u, uint32_t(sign), 160u, 208u, 139u, 12u, 160u, 4u})
        require(get32(file.get()) == field, "winner mask schema/sign/architecture fields");
    require(get64(file.get()) == ELEMENTS && get64(file.get()) == ELEMENTS * 4 && get64(file.get()) == 0,
            "winner mask payload length/reserved fields");
    std::vector<uint32_t> masks(ELEMENTS);
    for (uint32_t &mask : masks) mask = get32(file.get());
    require(fgetc(file.get()) == EOF && !ferror(file.get()), "winner mask trailing bytes");
    validate(masks);
    return masks;
}
}
