#include <opx/opx.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;

struct BenchmarkReport {
    std::filesystem::path input_file;
    std::uint64_t file_size = 0;
    std::uint64_t block_count = 0;
    std::uint64_t tile_count = 0;
    std::uint64_t spatial_node_count = 0;
    std::uint64_t point_count = 0;
    std::uint64_t largest_block_payload_size = 0;
    std::string largest_block_type = "none";
    std::uint64_t lod_summary_block_count = 0;
    std::uint64_t lod_summary_payload_bytes = 0;
    std::uint64_t largest_lod_summary_payload_bytes = 0;
    std::string lod_summary_status = "none";
    std::uint64_t largest_point_tile_payload_bytes = 0;
    std::uint64_t largest_point_tile_point_count = 0;
    std::uint64_t average_point_tile_point_count = 0;
    std::uint64_t point_tile_payload_bytes = 0;
    std::uint64_t average_point_tile_payload_bytes = 0;
    std::uint64_t int32_position_tile_count = 0;
    std::uint64_t int64_position_tile_count = 0;
    std::uint64_t position_stream_uncompressed_bytes = 0;
    std::uint64_t position_stream_int64_baseline_bytes = 0;
    std::uint64_t position_stream_bytes_saved_vs_int64 = 0;
    std::uint64_t point_tile_uncompressed_stream_bytes = 0;
    std::uint64_t point_tile_compressed_stream_bytes = 0;
    double point_tile_compression_ratio = 1.0;
    std::string compression_status = "none";
    std::uint64_t viewer_tile_budget = 0;
    std::uint64_t viewer_point_budget = 500000;
    std::uint64_t viewer_payload_budget_bytes = 128U * 1024U * 1024U;
    std::uint64_t selected_viewer_overview_tiles = 0;
    std::uint64_t selected_viewer_overview_source_points = 0;
    std::uint64_t selected_viewer_overview_payload_bytes = 0;
    std::uint64_t estimated_viewer_overview_sample_stride = 1;
    std::uint64_t estimated_viewer_overview_point_count = 0;
    std::uint64_t estimated_viewer_overview_decoded_stream_bytes = 0;
    std::uint64_t estimated_viewer_overview_gpu_buffer_bytes = 0;
    std::uint64_t estimated_viewer_overview_memory_bytes = 0;
    std::uint64_t estimated_viewer_decoded_stream_bytes = 0;
    std::uint64_t estimated_viewer_gpu_buffer_bytes = 0;
    std::uint64_t estimated_viewer_memory_bytes = 0;
    std::uint64_t queried_tile_count = 0;
    std::uint64_t streamed_tile_count = 0;
    std::uint64_t streamed_point_count = 0;
    std::uint64_t streamed_payload_bytes = 0;
    double stream_payload_mib_per_second = 0.0;
    double stream_points_per_second = 0.0;
    double open_seconds = 0.0;
    double query_seconds = 0.0;
    double stream_seconds = 0.0;
};

void print_usage() {
    std::cerr << "Usage: opx-benchmark [--stream-tiles N] [--viewer-point-budget N] [--viewer-tile-budget N] [--viewer-payload-budget-mb N] [--json report.json] <file.opx>\n";
}

double elapsed_seconds(Clock::time_point start, Clock::time_point end) {
    return std::chrono::duration<double>(end - start).count();
}

std::uint64_t checked_add(std::uint64_t left, std::uint64_t right) {
    if (right > std::numeric_limits<std::uint64_t>::max() - left) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return left + right;
}

std::uint64_t checked_mul(std::uint64_t left, std::uint64_t right) {
    if (left != 0 &&
        right > std::numeric_limits<std::uint64_t>::max() / left) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return left * right;
}

std::uint64_t estimated_viewer_gpu_buffer_bytes(std::uint64_t point_count) {
    // Mirrors the WebGPU viewer's compact resident buffers: x/y/z Float32
    // positions plus one packed RGBA8 color value per point.
    constexpr std::uint64_t kViewerGpuBytesPerPoint = 16U;
    return checked_mul(point_count, kViewerGpuBytesPerPoint);
}

std::uint64_t ceil_div(std::uint64_t value, std::uint64_t divisor) {
    if (divisor == 0) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return value / divisor + ((value % divisor) != 0 ? 1U : 0U);
}

std::vector<std::size_t> select_evenly_distributed_indices(std::size_t count,
                                                           std::uint64_t limit) {
    if (limit == 0 || count == 0) {
        return {};
    }
    if (limit >= count) {
        std::vector<std::size_t> all;
        all.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            all.push_back(i);
        }
        return all;
    }
    std::vector<std::size_t> selected;
    selected.reserve(static_cast<std::size_t>(limit));
    std::vector<bool> used(count, false);
    for (std::uint64_t i = 0; i < limit; ++i) {
        std::size_t index = static_cast<std::size_t>(
            (i * static_cast<std::uint64_t>(count)) / limit);
        while (index + 1U < count && used[index]) {
            ++index;
        }
        while (index > 0U && used[index]) {
            --index;
        }
        if (!used[index]) {
            used[index] = true;
            selected.push_back(index);
        }
    }
    return selected;
}

std::vector<std::size_t> select_overview_indices(
    const std::vector<opx::BlockDescriptor>& tiles,
    std::uint64_t tile_budget,
    std::uint64_t payload_budget_bytes) {
    std::uint64_t limit = std::min<std::uint64_t>(tile_budget, tiles.size());
    limit = std::max<std::uint64_t>(1U, limit);
    while (limit > 1U) {
        std::vector<std::size_t> selected =
            select_evenly_distributed_indices(tiles.size(), limit);
        std::uint64_t payload_bytes = 0;
        for (const std::size_t index : selected) {
            payload_bytes = checked_add(payload_bytes, tiles[index].payload_size);
        }
        if (payload_bytes <= payload_budget_bytes) {
            return selected;
        }
        const long double proportional =
            static_cast<long double>(limit) *
            static_cast<long double>(payload_budget_bytes) /
            static_cast<long double>(std::max<std::uint64_t>(1U, payload_bytes));
        const std::uint64_t next_limit = static_cast<std::uint64_t>(proportional);
        limit = std::max<std::uint64_t>(
            1U, std::min<std::uint64_t>(limit - 1U, next_limit));
    }
    return select_evenly_distributed_indices(tiles.size(), 1U);
}

const opx::BlockDescriptor* find_block(const opx::RootDirectory& directory,
                                       opx::BlockType type) {
    const std::uint32_t value = opx::block_type_value(type);
    for (const opx::BlockDescriptor& descriptor : directory.descriptors) {
        if (descriptor.block_type == value) {
            return &descriptor;
        }
    }
    return nullptr;
}

std::vector<opx::BlockDescriptor> point_tile_blocks(
    const opx::RootDirectory& directory) {
    std::vector<opx::BlockDescriptor> blocks;
    const std::uint32_t value = opx::block_type_value(opx::BlockType::PointTile);
    for (const opx::BlockDescriptor& descriptor : directory.descriptors) {
        if (descriptor.block_type == value) {
            blocks.push_back(descriptor);
        }
    }
    return blocks;
}

opx::PointTile read_point_tile_metadata_from_file(
    const std::filesystem::path& path,
    const opx::BlockDescriptor& descriptor) {
    if (descriptor.payload_offset > static_cast<std::uint64_t>(
                                        std::numeric_limits<std::streamoff>::max())) {
        throw std::runtime_error("PointTile offset is too large to seek.");
    }
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("Failed to open OPX file for PointTile metadata.");
    }
    input.seekg(static_cast<std::streamoff>(descriptor.payload_offset));
    if (!input) {
        throw std::runtime_error("Failed to seek to PointTile metadata.");
    }
    return opx::read_point_tile_metadata(input, descriptor.payload_size);
}

std::string compression_status(bool saw_rle, bool saw_zstd, bool saw_other) {
    if (saw_other) {
        return "contains unsupported/unknown codec";
    }
    if (saw_zstd && saw_rle) {
        return "mixed rle+zstd";
    }
    if (saw_zstd) {
        return "zstd";
    }
    if (saw_rle) {
        return "rle";
    }
    return "none";
}

std::string lod_summary_status(std::uint64_t block_count,
                               std::uint64_t largest_payload_bytes) {
    constexpr std::uint64_t kLargeLodSummaryPayloadBytes =
        64ULL * 1024ULL * 1024ULL;
    if (block_count == 0) {
        return "none";
    }
    if (largest_payload_bytes > kLargeLodSummaryPayloadBytes) {
        return "large";
    }
    return "compact";
}

std::string json_escape(const std::string& value) {
    std::ostringstream out;
    for (const unsigned char ch : value) {
        switch (ch) {
        case '\\':
            out << "\\\\";
            break;
        case '"':
            out << "\\\"";
            break;
        case '\n':
            out << "\\n";
            break;
        case '\r':
            out << "\\r";
            break;
        case '\t':
            out << "\\t";
            break;
        default:
            if (ch < 0x20U) {
                out << "\\u" << std::hex << std::setw(4)
                    << std::setfill('0') << static_cast<unsigned int>(ch)
                    << std::dec;
            } else {
                out << static_cast<char>(ch);
            }
        }
    }
    return out.str();
}

std::string to_json(const BenchmarkReport& report) {
    std::ostringstream out;
    out << "{\n";
    out << "  \"input_file\":\"" << json_escape(report.input_file.string())
        << "\",\n";
    out << "  \"file_size\":" << report.file_size << ",\n";
    out << "  \"block_count\":" << report.block_count << ",\n";
    out << "  \"tile_count\":" << report.tile_count << ",\n";
    out << "  \"spatial_node_count\":" << report.spatial_node_count << ",\n";
    out << "  \"point_count\":" << report.point_count << ",\n";
    out << "  \"largest_block_type\":\""
        << json_escape(report.largest_block_type) << "\",\n";
    out << "  \"largest_block_payload_size\":"
        << report.largest_block_payload_size << ",\n";
    out << "  \"lod_summary_block_count\":"
        << report.lod_summary_block_count << ",\n";
    out << "  \"lod_summary_payload_bytes\":"
        << report.lod_summary_payload_bytes << ",\n";
    out << "  \"largest_lod_summary_payload_bytes\":"
        << report.largest_lod_summary_payload_bytes << ",\n";
    out << "  \"lod_summary_status\":\""
        << json_escape(report.lod_summary_status) << "\",\n";
    out << "  \"largest_point_tile_payload_bytes\":"
        << report.largest_point_tile_payload_bytes << ",\n";
    out << "  \"largest_point_tile_point_count\":"
        << report.largest_point_tile_point_count << ",\n";
    out << "  \"average_point_tile_point_count\":"
        << report.average_point_tile_point_count << ",\n";
    out << "  \"point_tile_payload_bytes\":"
        << report.point_tile_payload_bytes << ",\n";
    out << "  \"average_point_tile_payload_bytes\":"
        << report.average_point_tile_payload_bytes << ",\n";
    out << "  \"int32_position_tile_count\":"
        << report.int32_position_tile_count << ",\n";
    out << "  \"int64_position_tile_count\":"
        << report.int64_position_tile_count << ",\n";
    out << "  \"position_stream_uncompressed_bytes\":"
        << report.position_stream_uncompressed_bytes << ",\n";
    out << "  \"position_stream_int64_baseline_bytes\":"
        << report.position_stream_int64_baseline_bytes << ",\n";
    out << "  \"position_stream_bytes_saved_vs_int64\":"
        << report.position_stream_bytes_saved_vs_int64 << ",\n";
    out << "  \"point_tile_uncompressed_stream_bytes\":"
        << report.point_tile_uncompressed_stream_bytes << ",\n";
    out << "  \"point_tile_compressed_stream_bytes\":"
        << report.point_tile_compressed_stream_bytes << ",\n";
    out << "  \"point_tile_compression_ratio\":"
        << report.point_tile_compression_ratio << ",\n";
    out << "  \"compression_status\":\""
        << json_escape(report.compression_status) << "\",\n";
    out << "  \"viewer_tile_budget\":" << report.viewer_tile_budget
        << ",\n";
    out << "  \"viewer_point_budget\":" << report.viewer_point_budget
        << ",\n";
    out << "  \"viewer_payload_budget_bytes\":"
        << report.viewer_payload_budget_bytes << ",\n";
    out << "  \"selected_viewer_overview_tiles\":"
        << report.selected_viewer_overview_tiles << ",\n";
    out << "  \"selected_viewer_overview_source_points\":"
        << report.selected_viewer_overview_source_points << ",\n";
    out << "  \"selected_viewer_overview_payload_bytes\":"
        << report.selected_viewer_overview_payload_bytes << ",\n";
    out << "  \"estimated_viewer_overview_sample_stride\":"
        << report.estimated_viewer_overview_sample_stride << ",\n";
    out << "  \"estimated_viewer_overview_point_count\":"
        << report.estimated_viewer_overview_point_count << ",\n";
    out << "  \"estimated_viewer_overview_decoded_stream_bytes\":"
        << report.estimated_viewer_overview_decoded_stream_bytes << ",\n";
    out << "  \"estimated_viewer_overview_gpu_buffer_bytes\":"
        << report.estimated_viewer_overview_gpu_buffer_bytes << ",\n";
    out << "  \"estimated_viewer_overview_memory_bytes\":"
        << report.estimated_viewer_overview_memory_bytes << ",\n";
    out << "  \"estimated_viewer_decoded_stream_bytes\":"
        << report.estimated_viewer_decoded_stream_bytes << ",\n";
    out << "  \"estimated_viewer_gpu_buffer_bytes\":"
        << report.estimated_viewer_gpu_buffer_bytes << ",\n";
    out << "  \"estimated_viewer_memory_bytes\":"
        << report.estimated_viewer_memory_bytes << ",\n";
    out << "  \"queried_tile_count\":" << report.queried_tile_count << ",\n";
    out << "  \"streamed_tile_count\":" << report.streamed_tile_count
        << ",\n";
    out << "  \"streamed_point_count\":" << report.streamed_point_count
        << ",\n";
    out << "  \"streamed_payload_bytes\":" << report.streamed_payload_bytes
        << ",\n";
    out << "  \"stream_payload_mib_per_second\":"
        << report.stream_payload_mib_per_second << ",\n";
    out << "  \"stream_points_per_second\":"
        << report.stream_points_per_second << ",\n";
    out << "  \"open_seconds\":" << report.open_seconds << ",\n";
    out << "  \"query_seconds\":" << report.query_seconds << ",\n";
    out << "  \"stream_seconds\":" << report.stream_seconds << "\n";
    out << "}\n";
    return out.str();
}

void write_json(const BenchmarkReport& report,
                const std::filesystem::path& path) {
    if (!path.parent_path().empty()) {
        std::filesystem::create_directories(path.parent_path());
    }
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        throw std::runtime_error("Failed to write benchmark JSON: " +
                                 path.string());
    }
    output << to_json(report);
}

void print_report(const BenchmarkReport& report) {
    std::cout << "input: " << report.input_file.string() << '\n';
    std::cout << "file_size: " << report.file_size << '\n';
    std::cout << "block_count: " << report.block_count << '\n';
    std::cout << "tile_count: " << report.tile_count << '\n';
    std::cout << "spatial_node_count: " << report.spatial_node_count << '\n';
    std::cout << "point_count: " << report.point_count << '\n';
    std::cout << "largest_block_type: " << report.largest_block_type << '\n';
    std::cout << "largest_block_payload_size: "
              << report.largest_block_payload_size << '\n';
    std::cout << "lod_summary_block_count: "
              << report.lod_summary_block_count << '\n';
    std::cout << "lod_summary_payload_bytes: "
              << report.lod_summary_payload_bytes << '\n';
    std::cout << "largest_lod_summary_payload_bytes: "
              << report.largest_lod_summary_payload_bytes << '\n';
    std::cout << "lod_summary_status: " << report.lod_summary_status << '\n';
    std::cout << "largest_point_tile_payload_bytes: "
              << report.largest_point_tile_payload_bytes << '\n';
    std::cout << "largest_point_tile_point_count: "
              << report.largest_point_tile_point_count << '\n';
    std::cout << "average_point_tile_point_count: "
              << report.average_point_tile_point_count << '\n';
    std::cout << "point_tile_payload_bytes: "
              << report.point_tile_payload_bytes << '\n';
    std::cout << "average_point_tile_payload_bytes: "
              << report.average_point_tile_payload_bytes << '\n';
    std::cout << "int32_position_tile_count: "
              << report.int32_position_tile_count << '\n';
    std::cout << "int64_position_tile_count: "
              << report.int64_position_tile_count << '\n';
    std::cout << "position_stream_uncompressed_bytes: "
              << report.position_stream_uncompressed_bytes << '\n';
    std::cout << "position_stream_int64_baseline_bytes: "
              << report.position_stream_int64_baseline_bytes << '\n';
    std::cout << "position_stream_bytes_saved_vs_int64: "
              << report.position_stream_bytes_saved_vs_int64 << '\n';
    std::cout << "point_tile_uncompressed_stream_bytes: "
              << report.point_tile_uncompressed_stream_bytes << '\n';
    std::cout << "point_tile_compressed_stream_bytes: "
              << report.point_tile_compressed_stream_bytes << '\n';
    std::cout << "point_tile_compression_ratio: "
              << report.point_tile_compression_ratio << '\n';
    std::cout << "compression_status: " << report.compression_status << '\n';
    std::cout << "viewer_tile_budget: " << report.viewer_tile_budget << '\n';
    std::cout << "viewer_point_budget: " << report.viewer_point_budget << '\n';
    std::cout << "viewer_payload_budget_bytes: "
              << report.viewer_payload_budget_bytes << '\n';
    std::cout << "selected_viewer_overview_tiles: "
              << report.selected_viewer_overview_tiles << '\n';
    std::cout << "selected_viewer_overview_source_points: "
              << report.selected_viewer_overview_source_points << '\n';
    std::cout << "selected_viewer_overview_payload_bytes: "
              << report.selected_viewer_overview_payload_bytes << '\n';
    std::cout << "estimated_viewer_overview_sample_stride: "
              << report.estimated_viewer_overview_sample_stride << '\n';
    std::cout << "estimated_viewer_overview_point_count: "
              << report.estimated_viewer_overview_point_count << '\n';
    std::cout << "estimated_viewer_overview_decoded_stream_bytes: "
              << report.estimated_viewer_overview_decoded_stream_bytes << '\n';
    std::cout << "estimated_viewer_overview_gpu_buffer_bytes: "
              << report.estimated_viewer_overview_gpu_buffer_bytes << '\n';
    std::cout << "estimated_viewer_overview_memory_bytes: "
              << report.estimated_viewer_overview_memory_bytes << '\n';
    std::cout << "estimated_viewer_decoded_stream_bytes: "
              << report.estimated_viewer_decoded_stream_bytes << '\n';
    std::cout << "estimated_viewer_gpu_buffer_bytes: "
              << report.estimated_viewer_gpu_buffer_bytes << '\n';
    std::cout << "estimated_viewer_memory_bytes: "
              << report.estimated_viewer_memory_bytes << '\n';
    std::cout << "queried_tile_count: " << report.queried_tile_count << '\n';
    std::cout << "streamed_tile_count: " << report.streamed_tile_count << '\n';
    std::cout << "streamed_point_count: " << report.streamed_point_count
              << '\n';
    std::cout << "streamed_payload_bytes: " << report.streamed_payload_bytes
              << '\n';
    std::cout << "stream_payload_mib_per_second: "
              << report.stream_payload_mib_per_second << '\n';
    std::cout << "stream_points_per_second: "
              << report.stream_points_per_second << '\n';
    std::cout << "open_seconds: " << report.open_seconds << '\n';
    std::cout << "query_seconds: " << report.query_seconds << '\n';
    std::cout << "stream_seconds: " << report.stream_seconds << '\n';
}

} // namespace

int main(int argc, char** argv) {
    if (argc == 2 &&
        (std::string(argv[1]) == "--help" || std::string(argv[1]) == "-h")) {
        print_usage();
        return 0;
    }

    std::filesystem::path input_path;
    std::filesystem::path json_path;
    std::uint64_t stream_tiles = 8;
    std::uint64_t viewer_point_budget = 500000;
    std::uint64_t viewer_tile_budget = 64;
    std::uint64_t viewer_payload_budget_bytes = 128U * 1024U * 1024U;

    try {
        for (int i = 1; i < argc; ++i) {
            const std::string arg(argv[i]);
            auto require_value = [&](const char* name) -> std::string {
                if (i + 1 >= argc) {
                    throw std::invalid_argument(std::string(name) +
                                                " requires a value.");
                }
                return argv[++i];
            };
            if (arg == "--stream-tiles") {
                stream_tiles =
                    static_cast<std::uint64_t>(
                        std::stoull(require_value("--stream-tiles")));
            } else if (arg == "--viewer-point-budget") {
                viewer_point_budget =
                    static_cast<std::uint64_t>(
                        std::stoull(require_value("--viewer-point-budget")));
                if (viewer_point_budget == 0) {
                    throw std::invalid_argument(
                        "--viewer-point-budget must be greater than zero.");
                }
            } else if (arg == "--viewer-tile-budget") {
                viewer_tile_budget =
                    static_cast<std::uint64_t>(
                        std::stoull(require_value("--viewer-tile-budget")));
                if (viewer_tile_budget == 0) {
                    throw std::invalid_argument(
                        "--viewer-tile-budget must be greater than zero.");
                }
            } else if (arg == "--viewer-payload-budget-mb") {
                const std::uint64_t payload_budget_mb =
                    static_cast<std::uint64_t>(
                        std::stoull(require_value("--viewer-payload-budget-mb")));
                if (payload_budget_mb == 0) {
                    throw std::invalid_argument(
                        "--viewer-payload-budget-mb must be greater than zero.");
                }
                viewer_payload_budget_bytes =
                    checked_mul(payload_budget_mb, 1024U * 1024U);
            } else if (arg == "--json") {
                json_path = require_value("--json");
            } else if (!arg.empty() && arg[0] == '-') {
                print_usage();
                return 2;
            } else if (input_path.empty()) {
                input_path = arg;
            } else {
                print_usage();
                return 2;
            }
        }
        if (input_path.empty()) {
            print_usage();
            return 2;
        }

        BenchmarkReport report;
        report.input_file = input_path;
        report.file_size =
            static_cast<std::uint64_t>(std::filesystem::file_size(input_path));

        const auto open_start = Clock::now();
        const opx::OpxSuperblock superblock =
            opx::read_superblock_file(input_path);
        const opx::RootDirectory directory =
            opx::read_root_directory_file(input_path,
                                          superblock.root_directory_offset);
        const std::vector<opx::BlockDescriptor> tiles =
            point_tile_blocks(directory);
        std::optional<opx::SpatialIndex> spatial_index;
        if (const opx::BlockDescriptor* descriptor =
                find_block(directory, opx::BlockType::SpatialIndex);
            descriptor != nullptr) {
            spatial_index = opx::read_spatial_index_file(input_path,
                                                         *descriptor);
        }
        report.open_seconds = elapsed_seconds(open_start, Clock::now());
        report.block_count =
            static_cast<std::uint64_t>(directory.descriptors.size());
        report.tile_count = static_cast<std::uint64_t>(tiles.size());
        report.viewer_tile_budget = viewer_tile_budget;
        report.viewer_point_budget = viewer_point_budget;
        report.viewer_payload_budget_bytes = viewer_payload_budget_bytes;

        for (const opx::BlockDescriptor& descriptor : directory.descriptors) {
            if (descriptor.payload_size > report.largest_block_payload_size) {
                report.largest_block_payload_size = descriptor.payload_size;
                report.largest_block_type =
                    opx::block_type_name(descriptor.block_type);
            }
            if (descriptor.block_type ==
                opx::block_type_value(opx::BlockType::LodSummary)) {
                ++report.lod_summary_block_count;
                report.lod_summary_payload_bytes =
                    checked_add(report.lod_summary_payload_bytes,
                                descriptor.payload_size);
                report.largest_lod_summary_payload_bytes =
                    std::max(report.largest_lod_summary_payload_bytes,
                             descriptor.payload_size);
            }
            if (descriptor.block_type ==
                opx::block_type_value(opx::BlockType::PointTile)) {
                report.point_tile_payload_bytes =
                    checked_add(report.point_tile_payload_bytes,
                                descriptor.payload_size);
            }
        }
        report.lod_summary_status =
            lod_summary_status(report.lod_summary_block_count,
                               report.largest_lod_summary_payload_bytes);
        if (report.tile_count != 0) {
            report.average_point_tile_payload_bytes =
                report.point_tile_payload_bytes / report.tile_count;
        }

        bool saw_rle = false;
        bool saw_zstd = false;
        bool saw_other = false;
        std::uint64_t tiles_estimated = 0;
        std::uint64_t point_count_from_tile_metadata = 0;
        std::vector<std::uint64_t> tile_point_counts;
        std::vector<std::uint64_t> tile_decoded_stream_bytes;
        tile_point_counts.reserve(tiles.size());
        tile_decoded_stream_bytes.reserve(tiles.size());
        for (const opx::BlockDescriptor& descriptor : tiles) {
            const opx::PointTile tile =
                read_point_tile_metadata_from_file(input_path, descriptor);
            point_count_from_tile_metadata =
                checked_add(point_count_from_tile_metadata, tile.point_count);
            tile_point_counts.push_back(tile.point_count);
            const std::uint64_t position_width =
                tile.position_delta_type == opx::PositionDeltaType::Int32
                    ? 4U
                    : 8U;
            if (tile.position_delta_type == opx::PositionDeltaType::Int32) {
                ++report.int32_position_tile_count;
            } else {
                ++report.int64_position_tile_count;
            }
            report.position_stream_uncompressed_bytes = checked_add(
                report.position_stream_uncompressed_bytes,
                checked_mul(tile.point_count, checked_mul(3U, position_width)));
            report.position_stream_int64_baseline_bytes = checked_add(
                report.position_stream_int64_baseline_bytes,
                checked_mul(tile.point_count, 3U * 8U));
            report.largest_point_tile_payload_bytes =
                std::max(report.largest_point_tile_payload_bytes,
                         descriptor.payload_size);
            report.largest_point_tile_point_count =
                std::max(report.largest_point_tile_point_count,
                         tile.point_count);
            std::uint64_t decoded_stream_bytes = 0;
            for (const opx::CompressionDescriptor& compression :
                 tile.stream_compression) {
                report.point_tile_uncompressed_stream_bytes = checked_add(
                    report.point_tile_uncompressed_stream_bytes,
                    compression.uncompressed_size);
                report.point_tile_compressed_stream_bytes = checked_add(
                    report.point_tile_compressed_stream_bytes,
                    compression.compressed_size);
                decoded_stream_bytes =
                    checked_add(decoded_stream_bytes,
                                compression.uncompressed_size);
                if (compression.codec == opx::CompressionCodec::RleUInt8) {
                    saw_rle = true;
                } else if (compression.codec == opx::CompressionCodec::Zstd) {
                    saw_zstd = true;
                } else if (compression.codec != opx::CompressionCodec::None) {
                    saw_other = true;
                }
            }
            tile_decoded_stream_bytes.push_back(decoded_stream_bytes);
            if (tiles_estimated < stream_tiles) {
                const std::uint64_t gpu_buffer_bytes =
                    estimated_viewer_gpu_buffer_bytes(tile.point_count);
                report.estimated_viewer_decoded_stream_bytes = checked_add(
                    report.estimated_viewer_decoded_stream_bytes,
                    decoded_stream_bytes);
                report.estimated_viewer_gpu_buffer_bytes = checked_add(
                    report.estimated_viewer_gpu_buffer_bytes,
                    gpu_buffer_bytes);
                report.estimated_viewer_memory_bytes = checked_add(
                    report.estimated_viewer_memory_bytes,
                    checked_add(decoded_stream_bytes, gpu_buffer_bytes));
                ++tiles_estimated;
            }
        }
        if (report.position_stream_int64_baseline_bytes >=
            report.position_stream_uncompressed_bytes) {
            report.position_stream_bytes_saved_vs_int64 =
                report.position_stream_int64_baseline_bytes -
                report.position_stream_uncompressed_bytes;
        }
        if (report.tile_count != 0) {
            report.average_point_tile_point_count =
                point_count_from_tile_metadata / report.tile_count;
        }
        if (point_count_from_tile_metadata != 0) {
            const std::vector<std::size_t> overview_indices =
                select_overview_indices(tiles, viewer_tile_budget,
                                        viewer_payload_budget_bytes);
            report.selected_viewer_overview_tiles =
                static_cast<std::uint64_t>(overview_indices.size());
            for (const std::size_t index : overview_indices) {
                report.selected_viewer_overview_source_points = checked_add(
                    report.selected_viewer_overview_source_points,
                    tile_point_counts[index]);
                report.selected_viewer_overview_payload_bytes = checked_add(
                    report.selected_viewer_overview_payload_bytes,
                    tiles[index].payload_size);
            }
            const std::uint64_t overview_source_points =
                report.selected_viewer_overview_source_points != 0
                    ? report.selected_viewer_overview_source_points
                    : point_count_from_tile_metadata;
            report.estimated_viewer_overview_sample_stride =
                overview_source_points > viewer_point_budget
                    ? ceil_div(overview_source_points, viewer_point_budget)
                    : 1;
            for (const std::size_t index : overview_indices) {
                const std::uint64_t sampled_points =
                    ceil_div(tile_point_counts[index],
                             report.estimated_viewer_overview_sample_stride);
                report.estimated_viewer_overview_point_count = checked_add(
                    report.estimated_viewer_overview_point_count,
                    sampled_points);
                const std::uint64_t sampled_decoded_stream_bytes =
                    ceil_div(tile_decoded_stream_bytes[index],
                             report.estimated_viewer_overview_sample_stride);
                report.estimated_viewer_overview_decoded_stream_bytes =
                    checked_add(
                        report.estimated_viewer_overview_decoded_stream_bytes,
                        sampled_decoded_stream_bytes);
            }
            report.estimated_viewer_overview_gpu_buffer_bytes =
                estimated_viewer_gpu_buffer_bytes(
                    report.estimated_viewer_overview_point_count);
            report.estimated_viewer_overview_memory_bytes = checked_add(
                report.estimated_viewer_overview_decoded_stream_bytes,
                report.estimated_viewer_overview_gpu_buffer_bytes);
        }
        if (report.point_tile_uncompressed_stream_bytes != 0) {
            report.point_tile_compression_ratio =
                static_cast<double>(report.point_tile_compressed_stream_bytes) /
                static_cast<double>(report.point_tile_uncompressed_stream_bytes);
        }
        report.compression_status =
            compression_status(saw_rle, saw_zstd, saw_other);
        report.point_count = point_count_from_tile_metadata;

        if (spatial_index) {
            report.spatial_node_count =
                static_cast<std::uint64_t>(spatial_index->nodes.size());
            std::uint64_t point_count_from_index = 0;
            for (const opx::SpatialNodeDescriptor& node :
                 spatial_index->nodes) {
                point_count_from_index =
                    checked_add(point_count_from_index, node.point_count);
            }
            if (point_count_from_index != 0) {
                report.point_count = point_count_from_index;
            }
            const auto query_start = Clock::now();
            const std::vector<const opx::SpatialNodeDescriptor*> hits =
                spatial_index->query_box(spatial_index->root_bbox_min,
                                         spatial_index->root_bbox_max);
            report.query_seconds =
                elapsed_seconds(query_start, Clock::now());
            report.queried_tile_count =
                static_cast<std::uint64_t>(hits.size());
        }

        const auto stream_start = Clock::now();
        const std::uint64_t available_tiles =
            spatial_index ? static_cast<std::uint64_t>(
                                spatial_index->nodes.size())
                          : static_cast<std::uint64_t>(tiles.size());
        const std::uint64_t limit =
            std::min<std::uint64_t>(stream_tiles, available_tiles);
        for (std::uint64_t i = 0; i < limit; ++i) {
            opx::PointTile tile;
            if (spatial_index) {
                const opx::SpatialNodeDescriptor& node =
                    spatial_index->nodes[static_cast<std::size_t>(i)];
                report.streamed_payload_bytes = checked_add(
                    report.streamed_payload_bytes,
                    node.point_tile_payload_size);
                tile = opx::read_point_tile_file(input_path,
                                                 node.point_tile_payload_offset,
                                                 node.point_tile_payload_size);
            } else {
                const opx::BlockDescriptor descriptor =
                    tiles[static_cast<std::size_t>(i)];
                report.streamed_payload_bytes = checked_add(
                    report.streamed_payload_bytes, descriptor.payload_size);
                tile = opx::read_point_tile_file(input_path, descriptor);
            }
            ++report.streamed_tile_count;
            report.streamed_point_count =
                checked_add(report.streamed_point_count, tile.point_count);
        }
        report.stream_seconds = elapsed_seconds(stream_start, Clock::now());
        if (report.stream_seconds > 0.0) {
            constexpr double kMib = 1024.0 * 1024.0;
            report.stream_payload_mib_per_second =
                (static_cast<double>(report.streamed_payload_bytes) / kMib) /
                report.stream_seconds;
            report.stream_points_per_second =
                static_cast<double>(report.streamed_point_count) /
                report.stream_seconds;
        }

        print_report(report);
        if (!json_path.empty()) {
            write_json(report, json_path);
            std::cout << "json: " << json_path.string() << '\n';
        }
    } catch (const std::exception& error) {
        std::cerr << "opx-benchmark: " << error.what() << '\n';
        return 1;
    }

    return 0;
}
