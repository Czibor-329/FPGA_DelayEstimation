// All combinations of the four coordinate digit widths, every architecture
// port as both source and target, and exactly 64 readable input bytes.
#include "../src/architecture/arch_data.hpp"
#include "../src/runtime/csv_io_packed_query.hpp"
#include <sys/mman.h>
#include <unistd.h>
#include <iostream>

int main() {
    const long page = sysconf(_SC_PAGESIZE);
    if (page < 64) return 1;
    auto* mapping = static_cast<char*>(mmap(nullptr, 2 * page, PROT_READ | PROT_WRITE,
                                           MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    if (mapping == MAP_FAILED || mprotect(mapping + page, page, PROT_NONE)) return 2;
    char* input = mapping + page - 64;
    csv_io::PortMap ports(arch::names);
    uint64_t rows = 0, direct = 0, fallback = 0;
    const int xs[] = {0, 19, 119}, ys[] = {9, 99, 549};
    for (int x1 : xs) for (int y1 : ys) for (int x2 : xs) for (int y2 : ys) {
        for (int a = 0; a < arch::NP; ++a) {
            const int b = (a * 251 + 3) % arch::NP;
            const auto pin = [](int x, int y, const char* port) {
                return "SRB_" + std::to_string(x) + "_" + std::to_string(y) + "/" + port;
            };
            const std::string pair = pin(x1, y1, arch::names[a]) + "," + pin(x2, y2, arch::names[b]);
            const std::string line = pair + ((a & 1) ? "\r\n" : "\n");
            if (line.size() > 64) return 3;
            std::memset(input, 0, 64); std::memcpy(input, line.data(), line.size());
            csv_io::Query got{};
            const char* end = nullptr;
#ifdef CSV_IO_FULL_ROW_SHUFFLE
            if (csv_io::simd_parse_pair(input, ports, got, end)) ++direct;
#else
            if (csv_io::masked_shape::parse(input, ports, got, end)) ++direct;
#endif
            else {
                ++fallback;
                if (!csv_io::simd_parse_pair(input, ports, got, end)) {
                    end = csv_io::parse_pin(input, ports, got.x1, got.y1, got.portid1);
                    end = csv_io::parse_pin(end + 1, ports, got.x2, got.y2, got.portid2);
                }
            }
            if (got.x1 != x1 || got.y1 != y1 || got.x2 != x2 || got.y2 != y2 ||
                got.portid1 != a || got.portid2 != b || end != input + pair.size()) {
                std::cerr << "decoded query mismatch at " << pair << '\n'; return 4;
            }
            ++rows;
        }
    }
#ifdef CSV_IO_FULL_ROW_SHUFFLE
    if (direct != rows) return 5;
    constexpr unsigned noncanonical = 0; // Tail equivalence exercises the general Reader.
#else
    for (const char* bad : {" SRB_2_11/A_B0,SRB_3_44/A_B0\n", "SRB_2_11/A_B0,SRB_3_44/A_B0,726\n",
                            "SRB_2_11/A_B0,SRB_3_44/A_B0 \r\n", "SRB_2 11/A_B0,SRB_3_44/A_B0\n"}) {
        std::memset(input, 0, 64); std::memcpy(input, bad, std::strlen(bad));
        csv_io::Query query{}; const char* end = nullptr;
        if (csv_io::masked_shape::parse(input, ports, query, end)) return 5;
    }
    constexpr unsigned noncanonical = 4;
#endif
    if (direct == 0 || munmap(mapping, 2 * page)) return 6;
    std::cout << "{\"status\":\"passed\",\"rows\":" << rows << ",\"direct_hits\":" << direct
              << ",\"fallback\":" << fallback << ",\"guard_bytes\":64,\"malformed_or_noncanonical\":" << noncanonical << "}\n";
}
