// Streaming golden CSV -> request CSV. No sorting, sampling, or deduplication.
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <fcntl.h>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <unistd.h>
#include <vector>

int main(int argc, char **argv) {
    FILE *output = nullptr;
    std::vector<char> input_buffer, output_buffer;
    try {
        if (argc != 3) throw std::runtime_error("usage: strip-labels golden.csv request.partial");
        input_buffer.resize(4 << 20);
        output_buffer.resize(4 << 20);
        std::ifstream input;
        input.rdbuf()->pubsetbuf(input_buffer.data(), input_buffer.size());
        input.open(argv[1], std::ios::binary);
        if (!input) throw std::runtime_error("cannot open golden input");
        std::string line;
        if (!std::getline(input, line)) throw std::runtime_error("missing golden header");
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line != "From,To,delay") throw std::runtime_error("expected From,To,delay golden header");
        int fd = open(argv[2], O_WRONLY | O_CREAT | O_EXCL, 0644);
        if (fd < 0) throw std::runtime_error("cannot create new request output");
        output = fdopen(fd, "wb");
        if (!output) { close(fd); throw std::runtime_error("fdopen failed"); }
        if (setvbuf(output, output_buffer.data(), _IOFBF, output_buffer.size()))
            throw std::runtime_error("output buffering failed");
        if (fwrite("From,To\n", 1, 8, output) != 8) throw std::runtime_error("header write failed");
        uint64_t rows = 0, bytes = 8;
        while (std::getline(input, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            size_t first = line.find(','), last = line.rfind(',');
            if (first == std::string::npos || first == 0 || first + 1 >= last ||
                line.find(',', first + 1) != last)
                throw std::runtime_error("invalid golden query fields at row " + std::to_string(rows + 1));
            int delay = -1;
            auto number = std::from_chars(line.data() + last + 1, line.data() + line.size(), delay);
            if (number.ec != std::errc() || number.ptr != line.data() + line.size() || delay < 0)
                throw std::runtime_error("invalid golden delay at row " + std::to_string(rows + 1));
            if (fwrite(line.data(), 1, last, output) != last || fputc('\n', output) == EOF)
                throw std::runtime_error("request row write failed");
            ++rows;
            bytes += last + 1;
        }
        if (!input.eof() || !rows) throw std::runtime_error("input read error or empty golden dataset");
        if (fflush(output) || fsync(fileno(output))) throw std::runtime_error("request flush failed");
        int closed = fclose(output);
        output = nullptr;
        if (closed) throw std::runtime_error("request close failed");
        std::cout << "{\"rows\":" << rows << ",\"request_bytes\":" << bytes
                  << ",\"query_fields_and_order_preserved\":true}\n";
    } catch (const std::exception &error) {
        if (output) fclose(output);
        std::cerr << error.what() << '\n';
        return 1;
    }
}
