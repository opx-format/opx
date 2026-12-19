#include <opx/opx.hpp>

#include <cstdint>
#include <exception>
#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

struct RequestedRange {
    std::uint64_t offset = 0;
    std::uint64_t size = 0;
};

void print_usage() {
    std::cerr << "Usage: opx-fetch-ranges <file.opx> [--cache-bytes N] "
                 "offset:size [offset:size ...]\n";
}

std::uint64_t parse_u64(const std::string& text, const char* field_name) {
    std::size_t parsed = 0;
    const unsigned long long value = std::stoull(text, &parsed, 10);
    if (parsed != text.size()) {
        throw std::invalid_argument(std::string(field_name) +
                                    " must be an unsigned integer.");
    }
    return static_cast<std::uint64_t>(value);
}

RequestedRange parse_range(const std::string& text) {
    const std::size_t separator = text.find(':');
    if (separator == std::string::npos) {
        throw std::invalid_argument(
            "Range arguments must use offset:size syntax.");
    }
    if (separator == 0 || separator + 1 == text.size()) {
        throw std::invalid_argument(
            "Range arguments require both offset and size.");
    }

    RequestedRange range;
    range.offset = parse_u64(text.substr(0, separator), "range offset");
    range.size = parse_u64(text.substr(separator + 1), "range size");
    return range;
}

} // namespace

int main(int argc, char** argv) {
    if (argc == 2 &&
        (std::string(argv[1]) == "--help" || std::string(argv[1]) == "-h")) {
        print_usage();
        return 0;
    }

    if (argc < 3) {
        print_usage();
        return 2;
    }

    try {
        const std::filesystem::path path(argv[1]);
        std::uint64_t cache_bytes = 0;
        std::vector<RequestedRange> ranges;

        for (int i = 2; i < argc; ++i) {
            const std::string argument(argv[i]);
            if (argument == "--cache-bytes") {
                if (i + 1 >= argc) {
                    throw std::invalid_argument(
                        "--cache-bytes requires a value.");
                }
                ++i;
                cache_bytes = parse_u64(argv[i], "--cache-bytes");
            } else {
                ranges.push_back(parse_range(argument));
            }
        }

        if (ranges.empty()) {
            throw std::invalid_argument("At least one range is required.");
        }

        std::shared_ptr<opx::RangeReader> reader =
            std::make_shared<opx::FileRangeReader>(path);
        std::shared_ptr<opx::CachedRangeReader> cached_reader;
        if (cache_bytes != 0) {
            cached_reader = std::make_shared<opx::CachedRangeReader>(
                reader, opx::CachePolicy{cache_bytes});
            reader = cached_reader;
        }

        std::cout << "file_size: " << reader->size() << '\n';
        std::cout << "range_count: " << ranges.size() << '\n';

        for (std::size_t i = 0; i < ranges.size(); ++i) {
            const RequestedRange& range = ranges[i];
            const std::vector<std::uint8_t> bytes =
                reader->read_range(range.offset, range.size);
            std::cout << "range[" << i << "].offset: " << range.offset
                      << '\n';
            std::cout << "range[" << i
                      << "].requested_size: " << range.size << '\n';
            std::cout << "range[" << i
                      << "].read_size: " << bytes.size() << '\n';
        }

        if (cached_reader) {
            const opx::RangeCacheStats stats = cached_reader->cache_stats();
            std::cout << "cache_hits: " << stats.hit_count << '\n';
            std::cout << "cache_misses: " << stats.miss_count << '\n';
            std::cout << "cache_bytes: " << stats.cached_bytes << '\n';
            std::cout << "cache_entries: " << stats.entry_count << '\n';
        }
    } catch (const std::exception& error) {
        std::cerr << "opx-fetch-ranges: " << error.what() << '\n';
        return 1;
    }

    return 0;
}
