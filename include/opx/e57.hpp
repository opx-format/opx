#pragma once

#include <opx/builder.hpp>
#include <opx/pointcloud_import.hpp>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace opx {

class E57Error final : public std::runtime_error {
public:
    explicit E57Error(const std::string& message);
};

struct E57ImportOptions {
    std::optional<std::uint32_t> epsg_code;
    double coordinate_scale = 0.001;
    std::uint32_t tiles_per_axis = 1;
    TilingMode tiling_mode = TilingMode::FixedGrid;
    std::uint64_t max_points_per_tile = 100'000;
    std::uint32_t max_octree_depth = 8;
    LayoutProfile layout_profile = LayoutProfile::LocalOptimized;
    bool with_lod = false;
    bool with_integrity = false;
    CompressionCodec point_tile_attribute_compression =
        CompressionCodec::None;
    bool apply_scan_pose = true;
    std::uint64_t chunk_size = 250'000;
    std::uint64_t max_memory_mb = 0;
    std::filesystem::path temp_dir;
    PointCloudImportProgressCallback progress_callback;
    ImportCancellationCallback cancellation_requested;
};

struct E57ImportReport {
    std::string backend_name = "none";
    std::string backend_version;
    std::uint64_t scan_count = 0;
    std::uint64_t image_count = 0;
    std::uint64_t point_count = 0;
    std::uint64_t imported_scan_count = 0;
    std::uint64_t pose_count = 0;
    std::vector<std::uint64_t> scan_point_counts;
    std::vector<std::string> imported_attributes;
    std::vector<std::string> skipped_fields;
    std::vector<std::string> warnings;
    std::string crs_status = "not present";
    std::string pose_status = "not present";
    std::string coordinate_source = "none";
    std::uint64_t declared_point_count = 0;
    std::uint64_t chunk_size = 0;
    std::uint64_t estimated_chunk_memory_bytes = 0;
    std::uint64_t estimated_temp_storage_bytes = 0;
    std::uint64_t available_temp_storage_bytes = 0;
    std::string tile_strategy = "unknown";
    std::uint64_t max_points_per_tile = 0;
    std::uint64_t spatial_grid_cells_per_axis = 0;
    std::uint64_t spatial_grid_nominal_cell_count = 0;
    std::uint64_t spatial_grid_non_empty_cells = 0;
    std::uint64_t point_tile_chunk_count = 0;
    bool preflight_complete = false;
};

[[nodiscard]] bool e57_support_built() noexcept;
[[nodiscard]] std::string e57_backend_name();

E57ImportReport preflight_e57_file(
    const std::filesystem::path& e57_path,
    const E57ImportOptions& options = {});

DatasetBuildResult import_e57_file_to_opx(
    const std::filesystem::path& e57_path,
    const std::filesystem::path& opx_path,
    const E57ImportOptions& options = {},
    E57ImportReport* report = nullptr);

} // namespace opx
