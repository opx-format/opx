#include <opx/opx.hpp>

#include <cstdint>
#include <exception>
#include <filesystem>
#include <iostream>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void print_usage() {
    std::cerr << "Usage: opx-query-box <file.opx> "
                 "minx miny minz maxx maxy maxz [--count-points] "
                 "[--lod full|coarse|adaptive] [--lod-level N] "
                 "[--max-points N] [--cache-bytes N]\n";
}

std::int64_t parse_i64(const std::string& text, const char* field_name) {
    std::size_t parsed = 0;
    const long long value = std::stoll(text, &parsed, 10);
    if (parsed != text.size()) {
        throw std::invalid_argument(std::string(field_name) +
                                    " must be a signed integer.");
    }
    static_assert(sizeof(long long) >= sizeof(std::int64_t));
    return static_cast<std::int64_t>(value);
}

opx::Box3i parse_box(int argc, char** argv) {
    if (argc < 8) {
        throw std::invalid_argument("Missing query bounds.");
    }

    opx::Box3i box;
    box.min.x = parse_i64(argv[2], "minx");
    box.min.y = parse_i64(argv[3], "miny");
    box.min.z = parse_i64(argv[4], "minz");
    box.max.x = parse_i64(argv[5], "maxx");
    box.max.y = parse_i64(argv[6], "maxy");
    box.max.z = parse_i64(argv[7], "maxz");
    return box;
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

opx::LodMode parse_lod_mode(const std::string& text) {
    if (text == "full") {
        return opx::LodMode::FullResolution;
    }
    if (text == "coarse") {
        return opx::LodMode::Coarse;
    }
    if (text == "adaptive") {
        return opx::LodMode::Adaptive;
    }
    throw std::invalid_argument("Unsupported LOD mode: " + text);
}

} // namespace

int main(int argc, char** argv) {
    if (argc == 2 &&
        (std::string(argv[1]) == "--help" || std::string(argv[1]) == "-h")) {
        print_usage();
        return 0;
    }

    if (argc < 8) {
        print_usage();
        return 2;
    }

    try {
        bool count_points = false;
        std::uint64_t cache_bytes = 0;
        opx::QueryOptions query_options;
        for (int i = 8; i < argc; ++i) {
            const std::string option(argv[i]);
            const auto require_value = [&](const char* option_name) {
                if (i + 1 >= argc) {
                    throw std::invalid_argument(std::string(option_name) +
                                                " requires a value.");
                }
                ++i;
                return std::string(argv[i]);
            };

            if (option == "--count-points") {
                count_points = true;
            } else if (option == "--lod") {
                query_options.lod_mode = parse_lod_mode(
                    require_value("--lod"));
            } else if (option == "--lod-level") {
                query_options.requested_lod_level = static_cast<std::uint32_t>(
                    parse_u64(require_value("--lod-level"), "--lod-level"));
            } else if (option == "--max-points") {
                query_options.max_points =
                    parse_u64(require_value("--max-points"), "--max-points");
            } else if (option == "--cache-bytes") {
                cache_bytes =
                    parse_u64(require_value("--cache-bytes"),
                              "--cache-bytes");
            } else {
                throw std::invalid_argument("Unknown option: " + option);
            }
        }

        const std::filesystem::path path(argv[1]);
        const opx::Box3i bounds = parse_box(argc, argv);
        std::shared_ptr<opx::CachedRangeReader> cached_reader;
        opx::Dataset dataset = [&]() {
            if (cache_bytes == 0) {
                return opx::open_dataset(path);
            }
            cached_reader = std::make_shared<opx::CachedRangeReader>(
                std::make_shared<opx::FileRangeReader>(path),
                opx::CachePolicy{cache_bytes});
            return opx::open_dataset(cached_reader);
        }();
        const std::vector<opx::SpatialNodeDescriptor> nodes =
            dataset.query_tiles(bounds);

        std::uint64_t node_point_count_sum = 0;
        for (const opx::SpatialNodeDescriptor& node : nodes) {
            if (node.point_count >
                std::numeric_limits<std::uint64_t>::max() -
                    node_point_count_sum) {
                throw std::overflow_error("Summed node point count overflowed.");
            }
            node_point_count_sum += node.point_count;
        }

        std::cout << "matching_tile_count: " << nodes.size() << '\n';
        std::cout << "node_point_count_sum: " << node_point_count_sum << '\n';
        std::cout << "lod_mode: " << opx::lod_mode_name(query_options.lod_mode)
                  << '\n';

        if (count_points) {
            const std::uint64_t actual_point_count =
                dataset.count_points(bounds, query_options);
            std::cout << "actual_point_count: " << actual_point_count << '\n';
        }
        if (cached_reader) {
            const opx::RangeCacheStats stats = cached_reader->cache_stats();
            std::cout << "cache_hits: " << stats.hit_count << '\n';
            std::cout << "cache_misses: " << stats.miss_count << '\n';
            std::cout << "cache_bytes: " << stats.cached_bytes << '\n';
            std::cout << "cache_entries: " << stats.entry_count << '\n';
        }
    } catch (const std::exception& error) {
        std::cerr << "opx-query-box: " << error.what() << '\n';
        return 1;
    }

    return 0;
}
