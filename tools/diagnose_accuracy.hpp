#pragma once
// Optional, compile-time-only instrumentation. The shipping executable does
// not include this file unless ACCURACY_DIAGNOSTICS is explicitly defined.
#include <array>
#include <cstdio>
#include <cstdint>
#include <stdexcept>
#include <string>

namespace accuracy_diagnostics {
class Writer {
    FILE *file_ = nullptr;
public:
    static constexpr uint32_t COLUMNS = 72;
    explicit Writer(const std::string &path) {
        if (path.empty()) return;
        file_ = std::fopen(path.c_str(), "wbx");
        if (!file_) throw std::runtime_error("cannot create diagnostics: " + path);
        const char magic[8] = {'R','D','D','I','A','G','0','1'};
        const uint32_t header[2] = {COLUMNS, sizeof(float)};
        if (std::fwrite(magic, 1, 8, file_) != 8 ||
            std::fwrite(header, sizeof(uint32_t), 2, file_) != 2)
            throw std::runtime_error("diagnostic header write failed");
    }
    Writer(const Writer &) = delete;
    ~Writer() { if (file_) std::fclose(file_); }
    explicit operator bool() const { return file_ != nullptr; }
    template<class Normalized, class Offsets, class Row>
    void append(const dual150::Context &ctx, const Normalized &n,
                const Offsets &offsets, size_t count, const char *arena,
                const int *direct, const int *any, const uint32_t *source,
                const uint32_t *target, const uint8_t *corrections,
                const int *values, const Row *rows) {
        static_assert(dual150::NF == 64, "diagnostic feature contract changed");
        std::array<float, COLUMNS * 256> records{};
        if (count > 256) throw std::runtime_error("diagnostic batch overflow");
        for (size_t i = 0; i < count; ++i) {
            auto *r = records.data() + i * COLUMNS;
            const auto d = ring12_details::core_details(offsets, i, arena, direct);
            const int sm = any[i] ? int(corrections[source[i]]) : 0;
            const int tm = any[i] ? int(corrections[target[i]]) : 0;
            const int median = std::max(sm, tm);
            ctx.extract(r, n, i, d.core_plus_geo + median, median, d);
            r[64] = float(values[i]);
            r[65] = float(sm);
            r[66] = float(tm);
            r[67] = float(n.valid[i] != 0);
            r[68] = float(n.zero[i] != 0);
            r[69] = float(offsets.m1[i] >> 24);
            r[70] = float(rows[i].query.portid1);
            r[71] = float(rows[i].query.portid2);
        }
        if (std::fwrite(records.data(), sizeof(float) * COLUMNS, count, file_) != count)
            throw std::runtime_error("diagnostic data write failed");
    }
    void flush() {
        if (file_ && std::fflush(file_)) throw std::runtime_error("diagnostic flush failed");
    }
};
}
