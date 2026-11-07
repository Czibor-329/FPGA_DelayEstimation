#include "../src/runtime/csv_io_packed_query.hpp"
#include "../src/runtime/csv_batch_writer.hpp"

#include <sys/mman.h>
#include <unistd.h>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
using csv_batch_writer::Next;

void check(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

// The requested range is either immediately before or immediately after a
// protected page. This catches a speculative 32-byte copy on a 24-byte row
// and an unchecked 8-byte suffix store at the physical buffer boundary.
class GuardedRegion {
    char* mapping_ = nullptr;
    std::size_t mapping_bytes_ = 0;
    char* start_ = nullptr;
public:
    GuardedRegion(std::size_t bytes, bool guard_end) {
        const long system_page = ::sysconf(_SC_PAGESIZE);
        check(system_page > 0 && bytes > 0, "invalid guard allocation");
        const auto page = static_cast<std::size_t>(system_page);
        const std::size_t writable = ((bytes + page - 1) / page) * page;
        mapping_bytes_ = writable + 2 * page;
        mapping_ = static_cast<char*>(::mmap(nullptr, mapping_bytes_, PROT_NONE,
                                             MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        check(mapping_ != MAP_FAILED, "mmap failed");
        char* middle = mapping_ + page;
        if (::mprotect(middle, writable, PROT_READ | PROT_WRITE) != 0) {
            ::munmap(mapping_, mapping_bytes_);
            throw std::runtime_error("mprotect failed");
        }
        start_ = guard_end ? middle + writable - bytes : middle;
    }
    GuardedRegion(const GuardedRegion&) = delete;
    GuardedRegion& operator=(const GuardedRegion&) = delete;
    ~GuardedRegion() { ::munmap(mapping_, mapping_bytes_); }
    char* data() const { return start_; }
};

void check_guarded_row(std::size_t length, int delay) {
    for (bool guard_end : {false, true}) {
        GuardedRegion source(length, guard_end), output(48, true);
        for (std::size_t i = 0; i < length; ++i)
            source.data()[i] = static_cast<char>('!' + (i * 17) % 90);
        csv_io::Row row{};
        row.text = source.data();
        row.text_size = length;
        const auto result = csv_batch_writer::append_prefix(
            output.data(), 48, &row, &delay, 1, csv_io::format_codes);
        const std::string expected = std::string(row.text, length) + "," +
                                     std::to_string(delay) + "\n";
        check(result.rows == 1 && result.bytes == expected.size() &&
              result.next == Next::continue_batch, "guarded row incomplete");
        check(std::memcmp(output.data(), expected.data(), expected.size()) == 0,
              "guarded output text mismatch");
    }
}

void check_capacity(std::size_t row_count, std::size_t capacity) {
    // Maximum text and suffix lengths make the final speculative suffix byte
    // land exactly at the physical end for capacity=47*count+1.
    const std::string text(40, 'q');
    const std::string line = text + ",16383\n";
    std::vector<csv_io::Row> rows(row_count);
    std::vector<int> delays(row_count, 16383);
    for (auto& row : rows) { row.text = text.data(); row.text_size = text.size(); }
    GuardedRegion out(std::max(capacity, std::size_t(1)), true);
    const auto result = csv_batch_writer::append_prefix(
        out.data(), capacity, rows.data(), delays.data(), row_count, csv_io::format_codes);
    const std::size_t expected_rows = capacity ? std::min({row_count, std::size_t(256),
                                                            (capacity - 1) / 47}) : 0;
    check(result.rows == expected_rows && result.bytes == expected_rows * line.size(),
          "capacity prefix count mismatch");
    check(result.next == (expected_rows == 0 && row_count != 0 ? Next::flush : Next::continue_batch),
          "capacity stop reason mismatch");
    for (std::size_t i = 0; i < result.rows; ++i)
        check(std::memcmp(out.data() + i * line.size(), line.data(), line.size()) == 0,
              "capacity prefix text mismatch");
}

void check_fallback(std::size_t bad_length, int bad_delay) {
    const std::string ordinary(33, 'p'), exceptional(bad_length, 'r');
    csv_io::Row rows[3]{};
    int delays[] = {0, bad_delay, 123};
    for (auto& row : rows) { row.text = ordinary.data(); row.text_size = ordinary.size(); }
    rows[1].text = exceptional.data(); rows[1].text_size = exceptional.size();
    GuardedRegion out(3 * 47 + 1, true);
    const auto result = csv_batch_writer::append_prefix(
        out.data(), 3 * 47 + 1, rows, delays, 3, csv_io::format_codes);
    const std::string first = ordinary + ",0\n";
    check(result.next == Next::scalar_row && result.rows == 1 && result.bytes == first.size(),
          "exceptional row was consumed");
    check(std::memcmp(out.data(), first.data(), first.size()) == 0, "prefix before fallback differs");
    const auto next = csv_batch_writer::append_prefix(
        out.data(), 3 * 47 + 1, rows + 2, delays + 2, 1, csv_io::format_codes);
    const std::string last = ordinary + ",123\n";
    check(next.rows == 1 && next.bytes == last.size() &&
          std::memcmp(out.data(), last.data(), last.size()) == 0, "could not resume after scalar row");
}

void check_mixed_batch(std::size_t count) {
    std::vector<std::string> text(count);
    std::vector<csv_io::Row> rows(count);
    std::vector<int> delays(count);
    std::string expected;
    for (std::size_t i = 0; i < count; ++i) {
        text[i].assign(24 + i % 17, static_cast<char>('a' + i % 26));
        rows[i].text = text[i].data();
        rows[i].text_size = text[i].size();
        delays[i] = static_cast<int>(i * 7919 % 16384);
        expected += text[i] + "," + std::to_string(delays[i]) + "\n";
    }
    const std::size_t capacity = count * 47 + 1;
    GuardedRegion output(capacity, true);
    std::size_t consumed = 0, bytes = 0;
    while (consumed < count) {
        const auto result = csv_batch_writer::append_prefix(
            output.data() + bytes, capacity - bytes, rows.data() + consumed,
            delays.data() + consumed, count - consumed, csv_io::format_codes);
        check(result.next == Next::continue_batch && result.rows > 0, "mixed batch stopped early");
        consumed += result.rows;
        bytes += result.bytes;
    }
    check(bytes == expected.size() && std::memcmp(output.data(), expected.data(), bytes) == 0,
          "mixed lengths or suffixes changed output");
}
} // namespace

int main() {
    try {
        for (std::size_t length = 24; length <= 40; ++length)
            for (int delay : {0, 9, 10, 99, 100, 999, 1000, 9999, 10000, 16383})
                check_guarded_row(length, delay);
        for (std::size_t rows : {0, 1, 2, 127, 128, 255, 256, 257})
            for (std::size_t bytes : {std::size_t(0), std::size_t(47), std::size_t(48),
                                      std::size_t(94), std::size_t(95), 47 * rows, 47 * rows + 1})
                check_capacity(rows, bytes);
        check_fallback(23, 10);
        check_fallback(41, 10);
        check_fallback(4096, 10);
        check_fallback(32, 16384);
        check_fallback(32, -1);
        for (std::size_t rows : {128, 256, 257})
            check_mixed_batch(rows);
        std::cout << "CSV batch writer equivalence and guard-page checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
