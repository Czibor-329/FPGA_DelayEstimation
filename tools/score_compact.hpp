#pragma once
// Host-side golden cache. Numerical scoring and ordered reduction are shared
// with score_output.cpp. Only the representation of the expected rows changes.
namespace compact_gold {
constexpr std::string_view magic = "RDGOLD1\n";
constexpr uint32_t block_rows = 262144;

static uint32_t unpack(const char* data, unsigned width) {
    uint32_t value = 0;
    for (unsigned i = 0; i < width; ++i)
        value |= uint32_t(static_cast<unsigned char>(data[i])) << (8 * i);
    return value;
}

static void append_le(std::string& data, uint32_t value, unsigned width) {
    for (unsigned i = 0; i < width; ++i) data += static_cast<char>(value >> (8 * i));
}

static void prepare(const char* golden_file, const char* index_file) {
    std::ifstream input(golden_file, std::ios::binary);
    std::ofstream output(index_file, std::ios::binary);
    ScoreRows lines(input, true);
    std::string_view row;
    if (!output || !lines.next(row) || (row != "From,To,delay" && row != "From,To,delay\r"))
        throw std::runtime_error("invalid golden CSV/header or cache destination");
    output.write(magic.data(), magic.size());
    ScoreSha256 request_hash, index_hash;
    index_hash.update(magic);
    request_hash.update("From,To\n");
    std::string queries, encoded;
    std::vector<uint32_t> labels;
    uint64_t total = 0;
    auto write_block = [&] {
        if (labels.empty()) return;
        unsigned width = *std::max_element(labels.begin(), labels.end()) <= 65535 ? 2 : 4;
        request_hash.update(queries);
        ScoreSha256 block_hash;
        block_hash.update(queries);
        encoded.clear();
        append_le(encoded, static_cast<uint32_t>(labels.size()), 4);
        encoded += static_cast<char>(width);
        encoded += block_hash.digest();
        for (auto label : labels) append_le(encoded, label, width);
        index_hash.update(encoded);
        output.write(encoded.data(), encoded.size());
        if (!output) throw std::runtime_error("golden cache write failed");
        labels.clear();
        queries.clear();
    };
    while (lines.next(row)) {
        const size_t split = query_end(row, row, ++total);
        labels.push_back(number(row, split + 1));
        queries.append(row.data(), split);
        queries += '\n';
        if (labels.size() == block_rows) write_block();
    }
    write_block();
    output.close();
    if (!input.eof() || !output || !total) throw std::runtime_error("incomplete golden cache");
    std::cout << "{\"rows\":" << total << ",\"gold_sha256\":\"" << lines.digest()
              << "\",\"request_sha256\":\"" << request_hash.digest()
              << "\",\"index_sha256\":\"" << index_hash.digest() << "\"}\n";
}

static void read_header(std::istream& input) {
    char header[8];
    if (!input.read(header, sizeof(header)) || std::string_view(header, sizeof(header)) != magic)
        throw std::runtime_error("invalid compact golden header");
}

static uint32_t read_block(std::istream& input, std::string& block) {
    char head[5];
    if (!input.read(head, sizeof(head))) {
        if (input.gcount() == 0 && input.eof() && !input.bad()) return 0;
        throw std::runtime_error("truncated compact golden header");
    }
    const uint32_t count = unpack(head, 4);
    const unsigned width = static_cast<unsigned char>(head[4]);
    if (!count || count > block_rows || (width != 2 && width != 4))
        throw std::runtime_error("invalid compact golden block");
    block.resize(1 + 64 + count * width);
    block[0] = head[4];
    if (!input.read(block.data() + 1, block.size() - 1))
        throw std::runtime_error("truncated compact golden labels");
    return count;
}

static void check(const std::string& labels, const std::string& predictions,
                  uint64_t before, std::vector<CheckedPrediction>& rows) {
    std::string_view remaining(predictions);
    const unsigned width = static_cast<unsigned char>(labels[0]);
    std::string queries;
    queries.reserve(predictions.size());
    rows.clear();
    for (size_t i = 65; i < labels.size(); i += width) {
        if (remaining.empty()) throw std::runtime_error("missing output row");
        auto row = next_line(remaining);
        const size_t split = query_end(row, row, before + rows.size() + 1);
        const int value = number(row, split + 1);
        const uint32_t label = unpack(labels.data() + i, width);
        if (label > static_cast<uint32_t>(std::numeric_limits<int>::max()))
            throw std::runtime_error("invalid compact golden delay");
        queries.append(row.data(), split);
        queries += '\n';
        rows.push_back({static_cast<int>(label), value, Stats::points(label, value)});
    }
    if (!remaining.empty()) throw std::runtime_error("extra output row");
    ScoreSha256 hash;
    hash.update(queries);
    if (hash.digest() != std::string_view(labels.data() + 1, 64))
        throw std::runtime_error("query fields/order differ in block starting at row " + std::to_string(before + 1));
}
}
