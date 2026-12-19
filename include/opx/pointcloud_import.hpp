#pragma once

#include <opx/builder.hpp>
#include <opx/import_control.hpp>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace opx {

enum class DetectedPointCloudFormat {
    LAS,
    LAZ,
    E57,
    XYZ,
    PTS,
    PTX,
    PLY,
    Unknown
};

enum class PointCloudTextDelimiter {
    Auto,
    Space,
    Comma,
    Semicolon,
    Tab
};

enum class PointCloudImportProgressPhase {
    Preflight,
    ScanDiscovery,
    ChunkImport,
    TileWrite,
    SpatialIndexBuild,
    IntegrityGeneration,
    Validation,
    Complete
};

struct PointCloudImportProgress {
    PointCloudImportProgressPhase phase = PointCloudImportProgressPhase::Preflight;
    std::string message;
    std::uint64_t current = 0;
    std::uint64_t total = 0;
    std::uint64_t scan_index = 0;
    std::uint64_t chunk_index = 0;
    std::uint64_t imported_points = 0;
    double percent = 0.0;
};

using PointCloudImportProgressCallback =
    std::function<void(const PointCloudImportProgress&)>;

struct PointCloudImportOptions {
    DetectedPointCloudFormat format = DetectedPointCloudFormat::Unknown;
    PointCloudTextDelimiter delimiter = PointCloudTextDelimiter::Auto;
    bool has_header = false;
    bool fail_on_malformed_rows = false;
    std::vector<std::string> columns;
    std::optional<std::uint32_t> epsg_code;
    double coordinate_scale = 0.001;
    std::uint32_t tiles_per_axis = 1;
    TilingMode tiling_mode = TilingMode::FixedGrid;
    std::uint64_t max_points_per_tile = 100'000;
    std::uint64_t e57_chunk_size = 250'000;
    std::uint64_t max_memory_mb = 0;
    std::filesystem::path temp_dir;
    std::uint32_t max_octree_depth = 8;
    LayoutProfile layout_profile = LayoutProfile::LocalOptimized;
    bool with_lod = false;
    bool with_integrity = false;
    CompressionCodec point_tile_attribute_compression =
        CompressionCodec::None;
    PointCloudImportProgressCallback progress_callback;
    ImportCancellationCallback cancellation_requested;
};

struct PointCloudImportReport {
    std::filesystem::path source_path;
    DetectedPointCloudFormat detected_format =
        DetectedPointCloudFormat::Unknown;
    std::uint64_t point_count = 0;
    std::uint64_t scan_count = 0;
    std::uint64_t image_count = 0;
    std::uint64_t imported_scan_count = 0;
    std::uint64_t pose_count = 0;
    std::vector<std::uint64_t> scan_point_counts;
    std::vector<std::string> imported_attributes;
    std::vector<std::string> skipped_attributes;
    std::vector<std::string> warnings;
    std::string crs_status = "not present";
    std::string color_status = "not present";
    std::string intensity_status = "not present";
    std::string scanner_setup_status = "not present";
    std::string coordinate_status = "not present";
    std::string external_dependency_status = "none";
    std::string streaming_status = "streaming";
    std::string point_count_status = "unknown";
    std::uint64_t declared_point_count = 0;
    std::uint64_t chunk_size = 0;
    std::uint64_t max_memory_mb = 0;
    std::filesystem::path temp_dir;
    std::uint64_t estimated_chunk_memory_bytes = 0;
    std::uint64_t estimated_import_memory_bytes = 0;
    std::uint64_t estimated_temp_storage_bytes = 0;
    std::uint64_t available_temp_storage_bytes = 0;
    std::uint64_t memory_guard_limit_bytes = 0;
    std::string memory_guard_source = "none";
    std::string tile_strategy = "unknown";
    std::uint64_t max_points_per_tile = 0;
    std::uint64_t spatial_grid_cells_per_axis = 0;
    std::uint64_t spatial_grid_nominal_cell_count = 0;
    std::uint64_t spatial_grid_non_empty_cells = 0;
    std::uint64_t point_tile_chunk_count = 0;
};

std::string pointcloud_import_progress_phase_name(
    PointCloudImportProgressPhase phase);

class PointCloudImportError final : public std::runtime_error {
public:
    explicit PointCloudImportError(const std::string& message);
};

std::string pointcloud_format_name(DetectedPointCloudFormat format);
DetectedPointCloudFormat pointcloud_format_from_name(
    const std::string& name);
PointCloudTextDelimiter pointcloud_delimiter_from_name(
    const std::string& name);
DetectedPointCloudFormat detect_pointcloud_format(
    const std::filesystem::path& path);
bool laz_support_built() noexcept;
std::uint64_t estimate_pointcloud_import_memory_bytes(
    std::uint64_t point_count) noexcept;
std::uint64_t pointcloud_explicit_memory_guard_bytes(
    std::uint64_t max_memory_mb) noexcept;
std::optional<std::uint64_t> pointcloud_auto_memory_guard_bytes() noexcept;
std::uint64_t preflight_pointcloud_declared_point_count(
    const std::filesystem::path& input_path,
    const PointCloudImportOptions& options = {},
    DetectedPointCloudFormat format = DetectedPointCloudFormat::Unknown);

DatasetBuildResult import_pointcloud_to_opx(
    const std::filesystem::path& input_path,
    const std::filesystem::path& output_path,
    const PointCloudImportOptions& options = {},
    PointCloudImportReport* report = nullptr);

std::string pointcloud_import_report_to_json(
    const PointCloudImportReport& report,
    bool pretty = true);
void write_import_report_json(const PointCloudImportReport& report,
                              const std::filesystem::path& path);

} // namespace opx
