#include <opx/opx.hpp>

#include <algorithm>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

namespace {

constexpr std::uint64_t kLargeDatasetBytes = 4ULL * 1024ULL * 1024ULL * 1024ULL;
constexpr std::uint64_t kSpatialIndexNearFrontBytes = 16ULL * 1024ULL * 1024ULL;
constexpr std::uint64_t kViewerRecommendedMaxTilePayloadBytes =
    256ULL * 1024ULL * 1024ULL;
constexpr std::uint64_t kViewerRecommendedMaxStartupBlockBytes =
    64ULL * 1024ULL * 1024ULL;
constexpr std::uint64_t kViewerRecommendedMaxLodSummaryBytes =
    64ULL * 1024ULL * 1024ULL;
constexpr std::uint64_t kViewerDefaultPointBudget = 500000ULL;
constexpr std::uint64_t kViewerDefaultTileBudget = 64ULL;
constexpr std::uint64_t kViewerDefaultPayloadBudgetBytes =
    128ULL * 1024ULL * 1024ULL;

struct OverviewTile {
    std::uint64_t point_count = 0;
    std::uint64_t payload_bytes = 0;
};

struct ViewerProfileReport {
    std::uint64_t point_count = 0;
    std::uint64_t tile_count = 0;
    std::uint64_t largest_tile_payload_bytes = 0;
    std::uint64_t average_tile_payload_bytes = 0;
    std::uint64_t largest_startup_payload_bytes = 0;
    std::uint64_t lod_summary_payload_bytes = 0;
    std::uint64_t largest_lod_summary_payload_bytes = 0;
    std::string lod_summary_status = "none";
    std::uint64_t largest_tile_point_count = 0;
    std::uint64_t average_tile_point_count = 0;
    std::uint64_t overview_point_budget = kViewerDefaultPointBudget;
    std::uint64_t overview_tile_budget = kViewerDefaultTileBudget;
    std::uint64_t overview_payload_budget_bytes =
        kViewerDefaultPayloadBudgetBytes;
    std::uint64_t selected_overview_tiles = 0;
    std::uint64_t selected_overview_source_points = 0;
    std::uint64_t selected_overview_payload_bytes = 0;
    std::uint64_t overview_sample_stride = 1;
    std::uint64_t estimated_overview_points = 0;
    std::vector<std::string> messages;
    std::vector<std::string> advisories;
};

void print_usage() {
    std::cerr << "Usage: opx-check-layout [--profile cloud|viewer] <file.opx>\n";
}

bool contains_block(const opx::RootDirectory& directory, opx::BlockType type) {
    const std::uint32_t value = opx::block_type_value(type);
    for (const opx::BlockDescriptor& descriptor : directory.descriptors) {
        if (descriptor.block_type == value) {
            return true;
        }
    }
    return false;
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

std::uint64_t viewer_max_tile_payload_bytes() {
    if (const char* value = std::getenv("OPX_VIEWER_MAX_TILE_PAYLOAD_BYTES")) {
        try {
            const unsigned long long parsed = std::stoull(value);
            if (parsed != 0) {
                return static_cast<std::uint64_t>(parsed);
            }
        } catch (...) {
            return kViewerRecommendedMaxTilePayloadBytes;
        }
    }
    return kViewerRecommendedMaxTilePayloadBytes;
}

std::uint64_t viewer_max_startup_block_bytes() {
    if (const char* value = std::getenv("OPX_VIEWER_MAX_STARTUP_BLOCK_BYTES")) {
        try {
            const unsigned long long parsed = std::stoull(value);
            if (parsed != 0) {
                return static_cast<std::uint64_t>(parsed);
            }
        } catch (...) {
            return kViewerRecommendedMaxStartupBlockBytes;
        }
    }
    return kViewerRecommendedMaxStartupBlockBytes;
}

std::uint64_t viewer_point_budget() {
    if (const char* value = std::getenv("OPX_VIEWER_POINT_BUDGET")) {
        try {
            const unsigned long long parsed = std::stoull(value);
            if (parsed != 0) {
                return static_cast<std::uint64_t>(parsed);
            }
        } catch (...) {
            return kViewerDefaultPointBudget;
        }
    }
    return kViewerDefaultPointBudget;
}

std::uint64_t viewer_tile_budget() {
    if (const char* value = std::getenv("OPX_VIEWER_TILE_BUDGET")) {
        try {
            const unsigned long long parsed = std::stoull(value);
            if (parsed != 0) {
                return static_cast<std::uint64_t>(parsed);
            }
        } catch (...) {
            return kViewerDefaultTileBudget;
        }
    }
    return kViewerDefaultTileBudget;
}

bool is_viewer_startup_block(std::uint32_t block_type) {
    return block_type == opx::block_type_value(opx::BlockType::Crs) ||
           block_type == opx::block_type_value(opx::BlockType::Metadata) ||
           block_type == opx::block_type_value(opx::BlockType::SpatialIndex);
}

std::string lod_summary_status(std::uint64_t payload_bytes) {
    if (payload_bytes == 0) {
        return "none";
    }
    if (payload_bytes > kViewerRecommendedMaxLodSummaryBytes) {
        return "large";
    }
    return "compact";
}

std::uint64_t checked_add(std::uint64_t left, std::uint64_t right) {
    if (right > std::numeric_limits<std::uint64_t>::max() - left) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return left + right;
}

std::uint64_t ceil_div(std::uint64_t value, std::uint64_t divisor) {
    if (divisor == 0) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return value / divisor + ((value % divisor) != 0 ? 1U : 0U);
}

std::vector<OverviewTile> select_evenly_distributed_tiles(
    const std::vector<OverviewTile>& tiles,
    std::uint64_t limit) {
    if (limit == 0 || tiles.empty()) {
        return {};
    }
    if (limit >= tiles.size()) {
        return tiles;
    }
    std::vector<OverviewTile> selected;
    selected.reserve(static_cast<std::size_t>(limit));
    std::vector<bool> used(tiles.size(), false);
    for (std::uint64_t i = 0; i < limit; ++i) {
        std::size_t index = static_cast<std::size_t>(
            (i * static_cast<std::uint64_t>(tiles.size())) / limit);
        while (index + 1U < tiles.size() && used[index]) {
            ++index;
        }
        while (index > 0U && used[index]) {
            --index;
        }
        if (!used[index]) {
            used[index] = true;
            selected.push_back(tiles[index]);
        }
    }
    return selected;
}

std::vector<OverviewTile> select_overview_tiles(
    const std::vector<OverviewTile>& tiles,
    std::uint64_t tile_budget,
    std::uint64_t payload_budget_bytes) {
    if (tiles.empty() || tile_budget == 0) {
        return {};
    }
    std::uint64_t limit =
        std::max<std::uint64_t>(1U, std::min<std::uint64_t>(tile_budget,
                                                            tiles.size()));
    while (limit > 1U) {
        std::vector<OverviewTile> selected =
            select_evenly_distributed_tiles(tiles, limit);
        std::uint64_t payload_bytes = 0;
        for (const OverviewTile& tile : selected) {
            payload_bytes = checked_add(payload_bytes, tile.payload_bytes);
        }
        if (payload_bytes <= payload_budget_bytes) {
            return selected;
        }
        const long double proportional =
            static_cast<long double>(limit) *
            static_cast<long double>(payload_budget_bytes) /
            static_cast<long double>(std::max<std::uint64_t>(1U,
                                                              payload_bytes));
        const std::uint64_t next_limit =
            static_cast<std::uint64_t>(proportional);
        limit = std::max<std::uint64_t>(
            1U, std::min<std::uint64_t>(limit - 1U, next_limit));
    }
    return select_evenly_distributed_tiles(tiles, 1U);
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

void print_compact_block_order(const std::vector<std::string>& block_order) {
    std::cout << "block_order:";
    for (std::size_t i = 0; i < block_order.size();) {
        std::size_t count = 1;
        while (i + count < block_order.size() &&
               block_order[i + count] == block_order[i]) {
            ++count;
        }
        std::cout << ' ' << block_order[i];
        if (count > 1) {
            std::cout << 'x' << count;
        }
        i += count;
    }
    std::cout << '\n';
}

ViewerProfileReport viewer_profile_report(const opx::RootDirectory& directory,
                                           const std::filesystem::path& path,
                                           std::uint64_t file_size,
                                           bool cloud_ok) {
    ViewerProfileReport profile;
    const std::vector<opx::BlockDescriptor> tiles =
        point_tile_blocks(directory);
    const std::uint64_t max_tile_payload =
        viewer_max_tile_payload_bytes();
    const std::uint64_t max_startup_payload =
        viewer_max_startup_block_bytes();
    profile.overview_point_budget = viewer_point_budget();
    profile.overview_tile_budget = viewer_tile_budget();
    profile.tile_count = static_cast<std::uint64_t>(tiles.size());
    if (!cloud_ok) {
        profile.messages.push_back("Cloud/range layout recommendations are not fully satisfied.");
    }
    if (!contains_block(directory, opx::BlockType::SpatialIndex)) {
        profile.messages.push_back("Viewer profile requires a SpatialIndex block.");
    } else if (const opx::BlockDescriptor* spatial_index =
                   find_block(directory, opx::BlockType::SpatialIndex);
               spatial_index != nullptr &&
               spatial_index->payload_offset > kSpatialIndexNearFrontBytes) {
        profile.messages.push_back("SpatialIndex is not near the front of the file for range loading.");
    }
    if (tiles.empty()) {
        profile.messages.push_back("Viewer profile requires PointTile blocks.");
    }
    if (!contains_block(directory, opx::BlockType::LodSummary)) {
        profile.messages.push_back(file_size >= kLargeDatasetBytes
                                       ? "Large viewer files should include a LodSummary block."
                                       : "Viewer profile recommends a LodSummary block.");
    }
    bool saw_large_startup_block = false;
    for (const opx::BlockDescriptor& descriptor : directory.descriptors) {
        if (descriptor.block_type ==
            opx::block_type_value(opx::BlockType::LodSummary)) {
            profile.lod_summary_payload_bytes =
                checked_add(profile.lod_summary_payload_bytes,
                            descriptor.payload_size);
            profile.largest_lod_summary_payload_bytes =
                std::max(profile.largest_lod_summary_payload_bytes,
                         descriptor.payload_size);
        }
        if (!is_viewer_startup_block(descriptor.block_type)) {
            continue;
        }
        profile.largest_startup_payload_bytes =
            std::max(profile.largest_startup_payload_bytes,
                     descriptor.payload_size);
        if (!saw_large_startup_block &&
            descriptor.payload_size > max_startup_payload) {
            profile.messages.push_back(
                "Viewer startup block exceeds the recommended viewer startup size.");
            saw_large_startup_block = true;
        }
    }
    profile.lod_summary_status =
        lod_summary_status(profile.largest_lod_summary_payload_bytes);
    if (profile.lod_summary_status == "large") {
        profile.advisories.push_back(
            "LodSummary payload is large; the current Viewer skips it at first paint, but LOD-aware clients may benefit from regenerating with the current converter.");
    }
    bool saw_large_tile = false;
    bool saw_zstd = false;
    bool saw_unknown_or_unreadable_compression = false;
    std::uint64_t total_tile_payload_bytes = 0;
    std::vector<OverviewTile> overview_tiles;
    overview_tiles.reserve(tiles.size());
    for (const opx::BlockDescriptor& descriptor : tiles) {
        if ((descriptor.payload_offset % opx::kSuperblockAlignment) != 0) {
            profile.messages.push_back("PointTile payload is not 8-byte aligned.");
            break;
        }
        if (descriptor.payload_size == 0) {
            profile.messages.push_back("PointTile payload is empty.");
            break;
        }
        total_tile_payload_bytes =
            checked_add(total_tile_payload_bytes, descriptor.payload_size);
        profile.largest_tile_payload_bytes =
            std::max(profile.largest_tile_payload_bytes,
                     descriptor.payload_size);
        if (!saw_large_tile && descriptor.payload_size > max_tile_payload) {
            profile.messages.push_back("PointTile payload exceeds the recommended viewer tile size.");
            saw_large_tile = true;
        }
        try {
            const opx::PointTile tile =
                read_point_tile_metadata_from_file(path, descriptor);
            profile.point_count =
                checked_add(profile.point_count, tile.point_count);
            overview_tiles.push_back(
                OverviewTile{tile.point_count, descriptor.payload_size});
            profile.largest_tile_point_count =
                std::max(profile.largest_tile_point_count,
                         tile.point_count);
            if (!saw_zstd && !saw_unknown_or_unreadable_compression) {
                for (const opx::CompressionDescriptor& compression :
                     tile.stream_compression) {
                    if (compression.codec == opx::CompressionCodec::Zstd) {
                        saw_zstd = true;
                        profile.messages.push_back("Viewer profile does not currently support ZSTD-compressed PointTile streams.");
                        break;
                    }
                    if (compression.codec != opx::CompressionCodec::None &&
                        compression.codec != opx::CompressionCodec::RleUInt8) {
                        saw_unknown_or_unreadable_compression = true;
                        profile.messages.push_back("Viewer profile found unsupported PointTile compression.");
                        break;
                    }
                }
            }
        } catch (const std::exception& error) {
            saw_unknown_or_unreadable_compression = true;
            profile.messages.push_back(std::string("Could not inspect PointTile metadata: ") +
                                       error.what());
        }
    }
    if (profile.tile_count != 0) {
        profile.average_tile_payload_bytes =
            total_tile_payload_bytes / profile.tile_count;
        profile.average_tile_point_count =
            profile.point_count / profile.tile_count;
    }
    const std::vector<OverviewTile> selected_tiles = select_overview_tiles(
        overview_tiles, profile.overview_tile_budget,
        profile.overview_payload_budget_bytes);
    profile.selected_overview_tiles =
        static_cast<std::uint64_t>(selected_tiles.size());
    for (const OverviewTile& tile : selected_tiles) {
        profile.selected_overview_source_points =
            checked_add(profile.selected_overview_source_points,
                        tile.point_count);
        profile.selected_overview_payload_bytes =
            checked_add(profile.selected_overview_payload_bytes,
                        tile.payload_bytes);
    }
    const std::uint64_t overview_source_points =
        profile.selected_overview_source_points != 0
            ? profile.selected_overview_source_points
            : profile.point_count;
    if (overview_source_points > profile.overview_point_budget) {
        profile.overview_sample_stride =
            ceil_div(overview_source_points, profile.overview_point_budget);
    }
    if (overview_source_points != 0) {
        if (!selected_tiles.empty()) {
            for (const OverviewTile& tile : selected_tiles) {
                profile.estimated_overview_points = checked_add(
                    profile.estimated_overview_points,
                    ceil_div(tile.point_count,
                             profile.overview_sample_stride));
            }
        } else {
            profile.estimated_overview_points =
                ceil_div(overview_source_points,
                         profile.overview_sample_stride);
        }
    }
    if (profile.messages.empty()) {
        profile.messages.push_back("Viewer profile recommendations satisfied.");
    }
    return profile;
}

} // namespace

int main(int argc, char** argv) {
    if (argc == 2 &&
        (std::string(argv[1]) == "--help" || std::string(argv[1]) == "-h")) {
        print_usage();
        return 0;
    }

    std::string profile = "cloud";
    std::vector<std::string> positional;
    for (int i = 1; i < argc; ++i) {
        const std::string arg(argv[i]);
        if (arg == "--profile") {
            if (i + 1 >= argc) {
                print_usage();
                return 2;
            }
            profile = argv[++i];
        } else if (!arg.empty() && arg[0] == '-') {
            print_usage();
            return 2;
        } else {
            positional.push_back(arg);
        }
    }

    if (positional.size() != 1 ||
        (profile != "cloud" && profile != "viewer")) {
        print_usage();
        return 2;
    }

    try {
        const std::filesystem::path path(positional[0]);
        const opx::CloudLayoutReport report =
            opx::check_cloud_layout_file(path);

        std::cout << "file_size: " << report.file_size << '\n';
        std::cout << "root_directory_offset: "
                  << report.root_directory_offset << '\n';
        std::cout << "spatial_index_offset: "
                  << report.spatial_index_offset << '\n';
        std::cout << "block_count: " << report.block_order.size() << '\n';
        print_compact_block_order(report.block_order);
        std::cout << "cloud_optimized: "
                  << (report.satisfies_cloud_optimized ? "yes" : "no")
                  << '\n';
        for (std::size_t i = 0; i < report.messages.size(); ++i) {
            std::cout << "message[" << i << "]: "
                      << report.messages[i] << '\n';
        }
        if (profile == "viewer") {
            const opx::RootDirectory directory =
                opx::read_root_directory_file(path,
                                              report.root_directory_offset);
            const ViewerProfileReport viewer_report =
                viewer_profile_report(directory,
                                      path,
                                      report.file_size,
                                      report.satisfies_cloud_optimized);
            const bool viewer_ok =
                viewer_report.messages.size() == 1 &&
                viewer_report.messages.front() ==
                    "Viewer profile recommendations satisfied.";
            std::cout << "viewer_ready: " << (viewer_ok ? "yes" : "no")
                      << '\n';
            std::cout << "viewer_point_count: "
                      << viewer_report.point_count << '\n';
            std::cout << "viewer_tile_count: "
                      << viewer_report.tile_count << '\n';
            std::cout << "viewer_largest_tile_payload_bytes: "
                      << viewer_report.largest_tile_payload_bytes << '\n';
            std::cout << "viewer_average_tile_payload_bytes: "
                      << viewer_report.average_tile_payload_bytes << '\n';
            std::cout << "viewer_largest_startup_payload_bytes: "
                      << viewer_report.largest_startup_payload_bytes << '\n';
            std::cout << "viewer_lod_summary_payload_bytes: "
                      << viewer_report.lod_summary_payload_bytes << '\n';
            std::cout << "viewer_largest_lod_summary_payload_bytes: "
                      << viewer_report.largest_lod_summary_payload_bytes
                      << '\n';
            std::cout << "viewer_lod_summary_status: "
                      << viewer_report.lod_summary_status << '\n';
            std::cout << "viewer_largest_tile_point_count: "
                      << viewer_report.largest_tile_point_count << '\n';
            std::cout << "viewer_average_tile_point_count: "
                      << viewer_report.average_tile_point_count << '\n';
            std::cout << "viewer_overview_point_budget: "
                      << viewer_report.overview_point_budget << '\n';
            std::cout << "viewer_overview_tile_budget: "
                      << viewer_report.overview_tile_budget << '\n';
            std::cout << "viewer_overview_payload_budget_bytes: "
                      << viewer_report.overview_payload_budget_bytes << '\n';
            std::cout << "viewer_selected_overview_tiles: "
                      << viewer_report.selected_overview_tiles << '\n';
            std::cout << "viewer_selected_overview_source_points: "
                      << viewer_report.selected_overview_source_points << '\n';
            std::cout << "viewer_selected_overview_payload_bytes: "
                      << viewer_report.selected_overview_payload_bytes << '\n';
            std::cout << "viewer_overview_sample_stride: "
                      << viewer_report.overview_sample_stride << '\n';
            std::cout << "viewer_estimated_overview_points: "
                      << viewer_report.estimated_overview_points << '\n';
            for (std::size_t i = 0; i < viewer_report.messages.size(); ++i) {
                std::cout << "viewer_message[" << i << "]: "
                          << viewer_report.messages[i] << '\n';
            }
            for (std::size_t i = 0; i < viewer_report.advisories.size(); ++i) {
                std::cout << "viewer_advisory[" << i << "]: "
                          << viewer_report.advisories[i] << '\n';
            }
            return viewer_ok ? 0 : 1;
        }
    } catch (const std::exception& error) {
        std::cerr << "opx-check-layout: " << error.what() << '\n';
        return 1;
    }

    return 0;
}
