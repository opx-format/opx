#pragma once

#include <opx/pointcloud_import.hpp>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace opx {

enum class ConverterPreset {
    Custom,
    Archive,
    Viewer,
    Exchange
};

struct ConverterOptions {
    PointCloudImportOptions import_options;
    ConverterPreset preset = ConverterPreset::Custom;
    bool validate_output = false;
    bool recursive = false;
    bool summary = false;
    std::filesystem::path incremental_report_path;
    std::filesystem::path resume_report_path;
};

struct ConverterJobReport {
    std::filesystem::path input_file;
    std::filesystem::path output_file;
    DetectedPointCloudFormat detected_format =
        DetectedPointCloudFormat::Unknown;
    std::uint64_t point_count = 0;
    std::uint64_t declared_point_count = 0;
    std::uint64_t scan_count = 0;
    std::uint64_t image_count = 0;
    std::vector<std::string> imported_attributes;
    std::vector<std::string> skipped_attributes;
    std::vector<std::string> warnings;
    std::string crs_status = "not present";
    std::string external_dependency_status = "none";
    std::string streaming_status = "unknown";
    std::string point_count_status = "unknown";
    std::string validation_result = "not run";
    std::string output_commit_status = "not started";
    bool validation_ok = false;
    bool cancelled = false;
    bool success = false;
    double conversion_seconds = 0.0;
    double import_seconds = 0.0;
    double output_analysis_seconds = 0.0;
    double validation_seconds = 0.0;
    double output_commit_seconds = 0.0;
    double points_per_second = 0.0;
    double input_mib_per_second = 0.0;
    double output_mib_per_second = 0.0;
    double point_tile_payload_mib_per_second = 0.0;
    std::uint64_t input_file_size = 0;
    std::uint64_t output_file_size = 0;
    std::uint64_t tile_count = 0;
    std::uint64_t total_point_tile_payload_bytes = 0;
    std::uint64_t average_tile_payload_bytes = 0;
    std::uint64_t largest_tile_payload_bytes = 0;
    std::uint64_t largest_tile_point_count = 0;
    std::uint64_t average_tile_point_count = 0;
    std::uint64_t viewer_overview_point_budget = 500000;
    std::uint64_t viewer_overview_tile_budget = 64;
    std::uint64_t viewer_overview_payload_budget_bytes =
        128ULL * 1024ULL * 1024ULL;
    std::uint64_t viewer_selected_overview_tiles = 0;
    std::uint64_t viewer_selected_overview_source_points = 0;
    std::uint64_t viewer_selected_overview_payload_bytes = 0;
    std::uint64_t viewer_overview_sample_stride = 1;
    std::uint64_t viewer_estimated_overview_points = 0;
    std::uint64_t viewer_largest_startup_payload_bytes = 0;
    std::uint64_t lod_summary_block_count = 0;
    std::uint64_t lod_summary_payload_bytes = 0;
    std::uint64_t largest_lod_summary_payload_bytes = 0;
    std::string lod_summary_status = "none";
    bool viewer_ready = false;
    std::string compression_status = "none";
    std::uint64_t chunk_size = 0;
    std::uint64_t max_memory_mb = 0;
    std::filesystem::path temp_dir;
    std::uint64_t estimated_chunk_memory_bytes = 0;
    std::uint64_t estimated_import_memory_bytes = 0;
    std::uint64_t estimated_temp_storage_bytes = 0;
    std::uint64_t available_temp_storage_bytes = 0;
    std::uint64_t memory_guard_limit_bytes = 0;
    std::string memory_guard_source = "none";
    std::uint64_t process_peak_resident_memory_bytes = 0;
    std::string process_peak_resident_memory_source = "unavailable";
    std::string tile_strategy = "unknown";
    std::uint64_t max_points_per_tile = 0;
    std::uint64_t spatial_grid_cells_per_axis = 0;
    std::uint64_t spatial_grid_nominal_cell_count = 0;
    std::uint64_t spatial_grid_non_empty_cells = 0;
    std::uint64_t point_tile_chunk_count = 0;
    std::uint64_t progress_update_count = 0;
    std::uint64_t incremental_report_write_count = 0;
    std::string progress_phase = "not started";
    double progress_percent = 0.0;
    std::string error;
};

struct ConverterBatchReport {
    std::filesystem::path input_directory;
    std::filesystem::path output_directory;
    std::vector<ConverterJobReport> jobs;
    std::uint64_t converted_jobs = 0;
    std::uint64_t failed_jobs = 0;
    std::uint64_t total_point_count = 0;
    std::uint64_t process_peak_resident_memory_bytes = 0;
    std::string process_peak_resident_memory_source = "unavailable";
    double conversion_seconds = 0.0;
    double points_per_second = 0.0;
};

class ConverterError final : public std::runtime_error {
public:
    explicit ConverterError(const std::string& message);
};

std::string converter_preset_name(ConverterPreset preset);
ConverterPreset converter_preset_from_name(const std::string& name);
void apply_converter_preset(ConverterOptions& options,
                            ConverterPreset preset);

ConverterJobReport inspect_pointcloud_file(
    const std::filesystem::path& input_path,
    const ConverterOptions& options = {});

ConverterJobReport convert_pointcloud_file(
    const std::filesystem::path& input_path,
    const std::filesystem::path& output_path,
    const ConverterOptions& options = {});

ConverterBatchReport convert_pointcloud_directory(
    const std::filesystem::path& input_directory,
    const std::filesystem::path& output_directory,
    const ConverterOptions& options = {});

std::string converter_job_report_to_json(const ConverterJobReport& report,
                                         bool pretty = true);
std::string converter_batch_report_to_json(
    const ConverterBatchReport& report,
    bool pretty = true);
void write_converter_report_json(const ConverterJobReport& report,
                                 const std::filesystem::path& path);
void write_converter_report_json(const ConverterBatchReport& report,
                                 const std::filesystem::path& path);

} // namespace opx
