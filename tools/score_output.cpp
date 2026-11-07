#include <fstream>
#include <string>
#include <charconv>
#include <cmath>
#include <iostream>
#include <iomanip>
#include <stdexcept>
#include <cstdint>
#include <array>
#include <algorithm>
#include <limits>
#include <string_view>
#include <condition_variable>
#include <mutex>
#include <exception>
#ifdef SCORE_ROW_VIEWS
#include "score_rows.hpp"
#else
class ScoreRows {
    std::istream& input_;
public:
    explicit ScoreRows(std::istream& input, bool = false) : input_(input) {}
    bool next(std::string& row) { return bool(std::getline(input_, row)); }
};
#endif
#if defined(SCORE_GROUP_ROWS) || defined(SCORE_BUFFER_BYTES)
#include <vector>
#endif
#ifdef SCORE_GROUP_ROWS
static_assert(SCORE_GROUP_ROWS > 0, "Group width must be positive");
#endif
struct Stats {
    uint64_t rows = 0, exact = 0, under = 0, over = 0;
    long double score = 0, absolute_error = 0, signed_error = 0;
    static double points(int gold, int value) {
        return gold ? 1 - std::tanh(4 * std::abs(double(value) - gold) / gold) : (value == 0 ? 1 : 0);
    }
    void add_points(int gold, int value, double points) {
        double error = double(value) - gold;
        ++rows;
        exact += value == gold;
        under += value < gold;
        over += value > gold;
        score += points;
        absolute_error += std::abs(error);
        signed_error += error;
    }
    void print(bool close = true) const {
        std::cout << "{\"rows\":" << rows << ",\"score_sum\":" << score
                  << ",\"accuracy\":" << (rows ? score * 100 / rows : 0)
                  << ",\"mae\":" << (rows ? absolute_error / rows : 0)
                  << ",\"mean_signed_error\":" << (rows ? signed_error / rows : 0)
                  << ",\"exact\":" << exact << ",\"under\":" << under << ",\"over\":" << over;
        if (close) std::cout << '}';
    }
};
struct Comparison {
    Stats reference;
    uint64_t improved_absolute_error = 0, harmed_absolute_error = 0, equal_absolute_error = 0;
    uint64_t official_score_improved = 0, official_score_harmed = 0, official_score_equal = 0;
    uint64_t original_exact_harmed = 0, new_overestimate = 0;
    uint64_t prediction_lowered = 0, prediction_raised = 0, prediction_unchanged = 0;
    long double score_delta_sum = 0;
    void add(int gold, int value, int previous, double points, double old_points) {
        reference.add_points(gold, previous, old_points);
        const double error = std::abs(double(value) - gold), old_error = std::abs(double(previous) - gold);
        improved_absolute_error += error < old_error;
        harmed_absolute_error += error > old_error;
        equal_absolute_error += error == old_error;
        official_score_improved += points > old_points;
        official_score_harmed += points < old_points;
        official_score_equal += points == old_points;
        original_exact_harmed += previous == gold && value != gold;
        new_overestimate += previous <= gold && value > gold;
        prediction_lowered += value < previous;
        prediction_raised += value > previous;
        prediction_unchanged += value == previous;
        score_delta_sum += points - old_points;
    }
    void print() const {
        std::cout << "{\"rows\":" << reference.rows << ",\"reference\":";
        reference.print();
        std::cout << ",\"improved_absolute_error\":" << improved_absolute_error
                  << ",\"harmed_absolute_error\":" << harmed_absolute_error
                  << ",\"equal_absolute_error\":" << equal_absolute_error
                  << ",\"official_score_improved\":" << official_score_improved
                  << ",\"official_score_harmed\":" << official_score_harmed
                  << ",\"official_score_equal\":" << official_score_equal
                  << ",\"score_delta_sum\":" << score_delta_sum
                  << ",\"accuracy_delta\":" << (reference.rows ? 100 * score_delta_sum / reference.rows : 0)
                  << ",\"original_exact_harmed\":" << original_exact_harmed
                  << ",\"new_overestimate\":" << new_overestimate
                  << ",\"prediction_lowered\":" << prediction_lowered
                  << ",\"prediction_raised\":" << prediction_raised
                  << ",\"prediction_unchanged\":" << prediction_unchanged << '}';
    }
};
static int number(std::string_view s, size_t pos) {
    const char *end = s.data() + s.size();
    if (end > s.data() && end[-1] == '\r')
        --end;
    int result = -1;
    auto parse = std::from_chars(s.data() + pos, end, result);
    if (parse.ec != std::errc() || parse.ptr != end || result < 0)
        throw std::runtime_error("invalid delay");
    return result;
}
static size_t query_end(std::string_view g, std::string_view a, uint64_t row) {
    size_t first = g.find(',');
    size_t gp = g.find(',', first + 1);
    if (first == std::string_view::npos || gp == std::string_view::npos || first == 0 ||
        first + 1 == gp || a.size() <= gp || g.compare(0, gp + 1, a, 0, gp + 1))
        throw std::runtime_error("query fields/order differ at row " + std::to_string(row));
    return gp;
}

#ifdef SCORE_PARALLEL
struct CheckedPrediction { int gold, prediction; double points; };

static std::string_view next_line(std::string_view& remaining) {
    const auto end = remaining.find('\n');
    const auto line = remaining.substr(0, end);
    remaining.remove_prefix(line.size() + (end != std::string_view::npos));
    return line;
}
#include "score_compact.hpp"

static void check_batch(const std::string& expected, const std::string& predictions,
                        uint64_t before, std::vector<CheckedPrediction>& result) {
    std::string_view gold(expected), actual(predictions);
    result.clear();
    while (!gold.empty()) {
        if (actual.empty()) throw std::runtime_error("missing output row");
        auto g = next_line(gold), a = next_line(actual);
        const auto gp = query_end(g, a, before + result.size() + 1);
        int label = number(g, gp + 1), value = number(a, gp + 1);
        result.push_back({label, value, Stats::points(label, value)});
    }
    if (!actual.empty()) throw std::runtime_error("extra output row");
}
#endif
int main(int argc, char **argv) {
    try {
        bool progress_requested = false;
#ifdef SCORE_PARALLEL
        if (argc == 4 && std::string_view(argv[1]) == "--pack-gold") {
            compact_gold::prepare(argv[2], argv[3]);
            return 0;
        }
        const bool compact = argc > 1 && std::string_view(argv[1]) == "--compact";
        if (compact) { ++argv; --argc; }
        progress_requested = argc == 5 && std::string_view(argv[3]) == "--progress";
#endif
        if (argc != 3 && argc != 4 && !progress_requested)
            throw std::runtime_error("usage: score_output golden.csv output.csv [reference.csv]");
        const bool compare = argc == 4;
#ifdef SCORE_BUFFER_BYTES
        static_assert(SCORE_BUFFER_BYTES > 0, "Input buffer must be positive");
        // Evaluation-only I/O buffering, configured before either file opens.
        // Does not affect estimator timing or the scoring arithmetic.
        std::vector<char> golden_buffer(SCORE_BUFFER_BYTES), actual_buffer(SCORE_BUFFER_BYTES), reference_buffer(compare ? SCORE_BUFFER_BYTES : 0);
#endif
        // File streams are destroyed before their external input buffers.
        std::ifstream golden, actual_file, reference_file;
#ifdef SCORE_BUFFER_BYTES
        golden.rdbuf()->pubsetbuf(golden_buffer.data(), golden_buffer.size());
        actual_file.rdbuf()->pubsetbuf(actual_buffer.data(), actual_buffer.size());
        if (compare) reference_file.rdbuf()->pubsetbuf(reference_buffer.data(), reference_buffer.size());
#endif
        golden.open(argv[1], std::ios::binary);
        if (std::string(argv[2]) != "-") actual_file.open(argv[2], std::ios::binary);
        if (compare) reference_file.open(argv[3], std::ios::binary);
        std::istream &actual = std::string(argv[2]) == "-" ? std::cin : actual_file;
        ScoreRows gold_rows(golden), actual_rows(actual, true), ref_rows(reference_file);
#ifdef SCORE_ROW_VIEWS
        std::string_view g, a, r;
#else
        std::string g, a, r;
#endif
        auto header = [](std::string_view row) {
            if (!row.empty() && row.back() == '\r') row.remove_suffix(1);
            return row == "From,To,delay";
        };
        bool golden_header = false;
#ifdef SCORE_PARALLEL
        if (compact) {
            if (compare) throw std::runtime_error("compact gold supports single prediction scoring");
            compact_gold::read_header(golden);
            golden_header = true;
        } else
#endif
        golden_header = golden && gold_rows.next(g) && header(g);
        if (!golden_header || !actual || !actual_rows.next(a) || !header(a))
            throw std::runtime_error("invalid CSV/header");
        if (compare) {
            if (!reference_file || !ref_rows.next(r) || !header(r)) throw std::runtime_error("invalid reference CSV/header");
        }
        uint64_t sum = 0;
        Stats total;
        Comparison comparison;
#ifdef SCORE_GROUP_ROWS
        // Development datasets have a predeclared, fixed-size port rectangle
        // for each coordinate pair. This does not infer independent samples.
        std::vector<Stats> fixed_groups;
        std::vector<Comparison> fixed_comparisons;
#endif
        std::array<Stats, 6> delay_buckets;
        std::array<uint64_t, 7> relative_buckets{};
        double max_absolute_error = 0;
        auto collect = [&](int gold, int value, double points, int previous) {
            double error = std::abs(double(value) - gold);
            // Preserve the original global summation order and double tanh.
            // Absolute-error comparisons remain distinct when tanh saturates.
            total.add_points(gold, value, points);
            double old_points = compare ? Stats::points(gold, previous) : 0;
            if (compare) comparison.add(gold, value, previous, points, old_points);
#ifdef SCORE_GROUP_ROWS
            if ((total.rows - 1) % SCORE_GROUP_ROWS == 0) {
                fixed_groups.emplace_back();
                if (compare) fixed_comparisons.emplace_back();
            }
            fixed_groups.back().add_points(gold, value, points);
            if (compare) fixed_comparisons.back().add(gold, value, previous, points, old_points);
#endif
            size_t bucket = gold == 0 ? 0 : gold < 1000 ? 1 : gold < 2000 ? 2 : gold < 4000 ? 3 : gold < 8000 ? 4 : 5;
            delay_buckets[bucket].add_points(gold, value, points);
            double relative = gold ? error / gold : (error ? std::numeric_limits<double>::infinity() : 0);
            size_t rb = relative == 0 ? 0 : relative <= .001 ? 1 : relative <= .005 ? 2 : relative <= .01 ? 3 : relative <= .05 ? 4 : relative <= .1 ? 5 : 6;
            ++relative_buckets[rb];
            max_absolute_error = std::max(max_absolute_error, error);
            sum += value;
        };
#ifdef SCORE_PARALLEL
        if (!compare) {
            constexpr unsigned batch_rows = compact_gold::block_rows;
            std::ofstream progress;
            if (progress_requested) {
                progress.open(argv[4], std::ios::binary);
                if (!progress) throw std::runtime_error("cannot open score progress");
            }
            // Recycle large allocations across batches. Returning tens of GB
            // of buffers to Windows between reads adds substantial kernel time.
            struct Work {
                std::string labels, predictions;
                std::vector<CheckedPrediction> rows;
                std::future<void> task;
            };
            // All workers parse independently, then reduce in exactly the
            // original row order while the reader fills the next free slot.
            // Keep this state alive until every future has joined, including
            // when a read, parse, hash, or reduction fails.
            std::mutex reduce_mutex;
            std::condition_variable reduce_ready;
            uint64_t next_before = 0;
            std::exception_ptr failure;
            std::array<Work, 4> queue;
            unsigned head = 0, pending = 0;
            auto finish = [&] {
                auto& work = queue[head];
                work.task.get();
                head = (head + 1) % queue.size();
                --pending;
            };
            try {
            for (uint64_t before = 0; ; before += batch_rows) {
                auto& work = queue[(head + pending) % queue.size()];
                unsigned count = batch_rows;
                if (compact) {
                    count = compact_gold::read_block(golden, work.labels);
                    if (!count) break;
                } else if (!gold_rows.batch(batch_rows, work.labels)) break;
                actual_rows.batch(count, work.predictions);
                work.rows.reserve(batch_rows);
                work.task = std::async(std::launch::async, [&, before, slot = &work] {
                    try {
                        (compact ? compact_gold::check : check_batch)(slot->labels, slot->predictions, before, slot->rows);
                        std::unique_lock<std::mutex> lock(reduce_mutex);
                        reduce_ready.wait(lock, [&] { return failure || before == next_before; });
                        if (failure) std::rethrow_exception(failure);
                        for (const auto& row : slot->rows) collect(row.gold, row.prediction, row.points, 0);
                        next_before = before + batch_rows;
                        if (progress_requested && total.rows % (16 * batch_rows) == 0) {
                            progress.seekp(0);
                            progress << total.rows << '\n' << std::flush;
                        }
                        lock.unlock();
                        reduce_ready.notify_all();
                    } catch (...) {
                        {
                            std::lock_guard<std::mutex> lock(reduce_mutex);
                            if (!failure) failure = std::current_exception();
                        }
                        reduce_ready.notify_all();
                        throw;
                    }
                });
                if (++pending == queue.size()) finish();
            }
            while (pending) finish();
            } catch (...) {
                {
                    std::lock_guard<std::mutex> lock(reduce_mutex);
                    if (!failure) failure = std::current_exception();
                }
                reduce_ready.notify_all();
                throw;
            }
        } else
#endif
        while (gold_rows.next(g)) {
            if (!actual_rows.next(a)) throw std::runtime_error("missing output row");
            size_t gp = query_end(g, a, total.rows + 1);
            int gold = number(g, gp + 1), value = number(a, gp + 1);
            int previous = 0;
            if (compare) {
                if (!ref_rows.next(r)) throw std::runtime_error("missing reference row");
                size_t rp = r.rfind(',');
                if (rp != gp || g.compare(0, gp, r, 0, rp))
                    throw std::runtime_error("reference query fields/order differ at row " + std::to_string(total.rows + 1));
                previous = number(r, rp + 1);
            }
            collect(gold, value, Stats::points(gold, value), previous);
        }
        if (!golden.eof() || actual_rows.next(a) || !actual.eof() || !total.rows)
            throw std::runtime_error("CSV read error/extra output/empty dataset");
        if (compare && (ref_rows.next(r) || !reference_file.eof()))
            throw std::runtime_error("reference CSV read error/extra row");
        std::cout << std::setprecision(17) << "{\"rows\":" << total.rows << ",\"checksum\":" << sum
                  << ",\"score_sum\":" << total.score << ",\"accuracy\":" << total.score * 100 / total.rows
                  << ",\"mae\":" << total.absolute_error / total.rows
                  << ",\"mean_signed_error\":" << total.signed_error / total.rows
                  << ",\"exact\":" << total.exact << ",\"under\":" << total.under << ",\"over\":" << total.over
                  << ",\"max_absolute_error\":" << max_absolute_error
                  << ",\"all_query_fields_match\":true,\"relative_error_buckets\":{";
        constexpr const char *relative_names[] = {"exact", "(0,0.001]", "(0.001,0.005]", "(0.005,0.01]", "(0.01,0.05]", "(0.05,0.1]", "(0.1,infinity]"};
        for (size_t i = 0; i < relative_buckets.size(); ++i)
            std::cout << (i ? "," : "") << '"' << relative_names[i] << "\":" << relative_buckets[i];
        std::cout << "},\"gold_delay_buckets\":{";
        constexpr const char *delay_names[] = {"0", "1..999", "1000..1999", "2000..3999", "4000..7999", "8000+"};
        for (size_t i = 0; i < delay_buckets.size(); ++i) {
            std::cout << (i ? "," : "") << '"' << delay_names[i] << "\":";
            delay_buckets[i].print();
        }
        std::cout << '}';
#if defined(SCORE_WINDOWS_SHA256) || defined(SCORE_LINUX_SHA256)
        std::cout << ",\"output_sha256\":\"" << actual_rows.digest() << '"';
#endif
#ifdef SCORE_PARALLEL
        if (compact) std::cout << ",\"query_verification\":\"ordered-block-sha256\"";
#endif
        if (compare) {
            std::cout << ",\"all_reference_query_fields_match\":true,\"comparison\":";
            comparison.print();
        }
#ifdef SCORE_GROUP_ROWS
        std::cout << ",\"fixed_group_rows\":" << SCORE_GROUP_ROWS << ",\"fixed_row_groups\":[";
        for (size_t i = 0; i < fixed_groups.size(); ++i) {
            if (i) std::cout << ',';
            fixed_groups[i].print(!compare);
            if (compare) { std::cout << ",\"comparison\":"; fixed_comparisons[i].print(); std::cout << '}'; }
        }
        std::cout << ']';
#endif
        std::cout << "}\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
