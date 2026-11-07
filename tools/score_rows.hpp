#pragma once
#include <array>
#include <cstring>
#include <istream>
#include <stdexcept>
#include <string_view>
#include <vector>
#ifdef SCORE_PARALLEL
#include <future>
#include <immintrin.h>
#endif
#include "score_sha256.hpp"

// Retain the original byte order, including CRLF, for the prediction digest.
// Return views into each read block so the scorer need not copy every row.
class ScoreRows {
    std::istream& input_;
    std::vector<char> bytes_;
    size_t pos_ = 0, limit_ = 0;
    std::string partial_;
    ScoreSha256 hash_;
    bool refill() {
        input_.read(bytes_.data(), bytes_.size());
        limit_ = static_cast<size_t>(input_.gcount());
        pos_ = 0;
        if (input_.bad() || (!limit_ && !input_.eof()))
            throw std::runtime_error("CSV read error");
        hash_.update({bytes_.data(), limit_});
        return limit_ != 0;
    }
public:
    explicit ScoreRows(std::istream& input, bool hash = false)
        : input_(input), bytes_(2 << 20), hash_(hash) {}
    bool next(std::string_view& row) {
        partial_.clear();
        for (;;) {
            if (pos_ == limit_ && !refill()) { row = partial_; return !row.empty(); }
            const char* start = bytes_.data() + pos_;
            const char* end = static_cast<const char*>(std::memchr(start, '\n', limit_ - pos_));
            if (end) {
                const size_t length = end - start;
                pos_ += length + 1;
                if (partial_.empty()) row = {start, length};
                else { partial_.append(start, length); row = partial_; }
                return true;
            }
            partial_.append(start, limit_ - pos_);
            pos_ = limit_;
        }
    }
#ifdef SCORE_PARALLEL
    // Find the same number of complete rows in both files, independently of
    // the widths of golden and predicted delay fields. Copy by block, not by row.
    bool batch(unsigned count, std::string& result) {
        result.clear();
        result.reserve(count * 42u);
        while (count && (pos_ != limit_ || refill())) {
            const size_t start = pos_;
            while (limit_ - pos_ >= 16) {
                auto chunk = _mm_loadu_si128(reinterpret_cast<const __m128i*>(bytes_.data() + pos_));
                auto mask = _mm_movemask_epi8(_mm_cmpeq_epi8(chunk, _mm_set1_epi8('\n')));
                unsigned lines = static_cast<unsigned>(__builtin_popcount(static_cast<unsigned>(mask)));
                if (lines >= count) break;
                count -= lines;
                pos_ += 16;
            }
            while (count && pos_ < limit_) {
                if (bytes_[pos_++] == '\n') --count;
            }
            result.append(bytes_.data() + start, pos_ - start);
        }
        return !result.empty();
    }
#endif
#if defined(SCORE_WINDOWS_SHA256) || defined(SCORE_LINUX_SHA256)
    std::string digest() { return hash_.digest(); }
#endif
};
