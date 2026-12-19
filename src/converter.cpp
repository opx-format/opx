#include <opx/converter.hpp>

#include <opx/compression.hpp>
#include <opx/dataset.hpp>
#include <opx/e57.hpp>
#include <opx/las.hpp>
#include <opx/laz.hpp>

#include <algorithm>
#include <chrono>
#include <cctype>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <optional>
#include <sstream>
#include <system_error>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#elif defined(__APPLE__) || defined(__unix__)
#include <sys/resource.h>
#endif

namespace opx {
namespace {

constexpr std::uint64_t kFourGiB = 4ULL * 1024ULL * 1024ULL * 1024ULL;
constexpr std::uint64_t kDefaultViewerOverviewPointBudget = 500000ULL;
constexpr std::uint64_t kDefaultViewerOverviewTileBudget = 64ULL;
constexpr std::uint64_t kDefaultViewerOverviewPayloadBudgetBytes =
    128ULL * 1024ULL * 1024ULL;
constexpr std::uint64_t kViewerRecommendedMaxTilePayloadBytes =
    256ULL * 1024ULL * 1024ULL;
constexpr std::uint64_t kViewerRecommendedMaxStartupBlockBytes =
    64ULL * 1024ULL * 1024ULL;
constexpr std::uint64_t kViewerRecommendedMaxLodSummaryBytes =
    64ULL * 1024ULL * 1024ULL;
constexpr double kMebibyte = 1024.0 * 1024.0;
constexpr auto kIncrementalReportInterval = std::chrono::milliseconds(250);

struct ProcessMemorySample {
    std::uint64_t peak_resident_bytes = 0;
    std::string source = "unavailable";
};

class ScopedSeconds final {
public:
    explicit ScopedSeconds(double& accumulator) noexcept
        : accumulator_(accumulator), start_(std::chrono::steady_clock::now()) {}

    ~ScopedSeconds() noexcept {
        accumulator_ += std::chrono::duration<double>(
            std::chrono::steady_clock::now() - start_).count();
    }

    ScopedSeconds(const ScopedSeconds&) = delete;
    ScopedSeconds& operator=(const ScopedSeconds&) = delete;

private:
    double& accumulator_;
    std::chrono::steady_clock::time_point start_;
};

ProcessMemorySample sample_process_peak_resident_memory() noexcept {
#if defined(_WIN32)
    PROCESS_MEMORY_COUNTERS counters{};
    counters.cb = sizeof(counters);
    if (!GetProcessMemoryInfo(GetCurrentProcess(), &counters,
                              sizeof(counters))) {
        return {};
    }
    return ProcessMemorySample{
        static_cast<std::uint64_t>(counters.PeakWorkingSetSize),
        "windows_peak_working_set"};
#elif defined(__APPLE__)
    struct rusage usage {};
    if (getrusage(RUSAGE_SELF, &usage) != 0 || usage.ru_maxrss <= 0) {
        return {};
    }
    return ProcessMemorySample{static_cast<std::uint64_t>(usage.ru_maxrss),
                               "getrusage_ru_maxrss"};
#elif defined(__unix__)
    struct rusage usage {};
    if (getrusage(RUSAGE_SELF, &usage) != 0 || usage.ru_maxrss <= 0) {
        return {};
    }
    return ProcessMemorySample{
        static_cast<std::uint64_t>(usage.ru_maxrss) * 1024ULL,
        "getrusage_ru_maxrss"};
#else
    return {};
#endif
}

void update_process_memory_diagnostics(ConverterJobReport& report) {
    const ProcessMemorySample sample = sample_process_peak_resident_memory();
    if (sample.peak_resident_bytes == 0) {
        return;
    }
    report.process_peak_resident_memory_bytes =
        std::max(report.process_peak_resident_memory_bytes,
                 sample.peak_resident_bytes);
    report.process_peak_resident_memory_source = sample.source;
}

void update_process_memory_diagnostics(ConverterBatchReport& report) {
    const ProcessMemorySample sample = sample_process_peak_resident_memory();
    if (sample.peak_resident_bytes == 0) {
        return;
    }
    report.process_peak_resident_memory_bytes =
        std::max(report.process_peak_resident_memory_bytes,
                 sample.peak_resident_bytes);
    report.process_peak_resident_memory_source = sample.source;
}

void update_input_file_diagnostics(ConverterJobReport& report) noexcept {
    std::error_code error;
    const std::uintmax_t size =
        std::filesystem::file_size(report.input_file, error);
    if (!error &&
        size <= static_cast<std::uintmax_t>(
                    std::numeric_limits<std::uint64_t>::max())) {
        report.input_file_size = static_cast<std::uint64_t>(size);
    }
}

std::string lower_copy(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char ch) {
                       return static_cast<char>(std::tolower(ch));
                   });
    return value;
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

void write_string_array(std::ostream& out,
                        const std::vector<std::string>& values,
                        bool pretty,
                        const std::string& indent) {
    const std::string nl = pretty ? "\n" : "";
    const std::string child = pretty ? indent + "  " : "";
    out << "[";
    for (std::size_t i = 0; i < values.size(); ++i) {
        out << (i == 0 ? nl : "," + nl) << child << "\""
            << json_escape(values[i]) << "\"";
    }
    if (!values.empty()) {
        out << nl << indent;
    }
    out << "]";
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

std::string summarize_lod_summary_status(std::uint64_t block_count,
                                         std::uint64_t largest_payload_bytes) {
    if (block_count == 0) {
        return "none";
    }
    if (largest_payload_bytes > kViewerRecommendedMaxLodSummaryBytes) {
        return "large";
    }
    return "compact";
}

bool is_viewer_startup_block(std::uint32_t block_type) {
    return block_type == block_type_value(BlockType::Crs) ||
           block_type == block_type_value(BlockType::Metadata) ||
           block_type == block_type_value(BlockType::SpatialIndex);
}

void set_inspect_point_count(ConverterJobReport& report,
                             std::uint64_t point_count) {
    report.point_count = point_count;
    report.declared_point_count = point_count;
    report.point_count_status = point_count == 0 ? "unknown" : "declared_only";
    report.estimated_import_memory_bytes =
        estimate_pointcloud_import_memory_bytes(point_count);
}

void add_inspect_memory_limit_warning(ConverterJobReport& report,
                                      std::uint64_t max_memory_mb) {
    if (report.estimated_import_memory_bytes == 0) {
        return;
    }
    if (max_memory_mb != 0) {
        report.memory_guard_limit_bytes =
            pointcloud_explicit_memory_guard_bytes(max_memory_mb);
        report.memory_guard_source = "explicit";
    } else if (const std::optional<std::uint64_t> auto_limit =
                   pointcloud_auto_memory_guard_bytes()) {
        report.memory_guard_limit_bytes = *auto_limit;
        report.memory_guard_source = "automatic";
    }
    if (report.memory_guard_limit_bytes != 0 &&
        report.estimated_import_memory_bytes > report.memory_guard_limit_bytes) {
        report.warnings.push_back(
            max_memory_mb != 0
                ? "Estimated import memory exceeds --max-memory-mb; "
                  "conversion will fail early unless the limit is raised or "
                  "a streaming import path is available for this format."
                : "Estimated import memory exceeds the automatic "
                  "available-memory guard; conversion will fail early unless "
                  "an explicit higher --max-memory-mb is set, the input is "
                  "split, or a streaming import path is available for this "
                  "format.");
    }
}

void write_job_json(std::ostream& out,
                    const ConverterJobReport& report,
                    bool pretty,
                    const std::string& indent) {
    const std::string nl = pretty ? "\n" : "";
    const std::string i1 = pretty ? indent + "  " : "";
    out << "{" << nl;
    out << i1 << "\"conversion_seconds\":" << report.conversion_seconds
        << "," << nl;
    out << i1 << "\"import_seconds\":" << report.import_seconds << ","
        << nl;
    out << i1 << "\"output_analysis_seconds\":"
        << report.output_analysis_seconds << "," << nl;
    out << i1 << "\"validation_seconds\":"
        << report.validation_seconds << "," << nl;
    out << i1 << "\"output_commit_seconds\":"
        << report.output_commit_seconds << "," << nl;
    out << i1 << "\"points_per_second\":" << report.points_per_second
        << "," << nl;
    out << i1 << "\"input_mib_per_second\":"
        << report.input_mib_per_second << "," << nl;
    out << i1 << "\"output_mib_per_second\":"
        << report.output_mib_per_second << "," << nl;
    out << i1 << "\"point_tile_payload_mib_per_second\":"
        << report.point_tile_payload_mib_per_second << "," << nl;
    out << i1 << "\"average_tile_payload_bytes\":"
        << report.average_tile_payload_bytes << "," << nl;
    out << i1 << "\"largest_tile_payload_bytes\":"
        << report.largest_tile_payload_bytes << "," << nl;
    out << i1 << "\"largest_tile_point_count\":"
        << report.largest_tile_point_count << "," << nl;
    out << i1 << "\"average_tile_point_count\":"
        << report.average_tile_point_count << "," << nl;
    out << i1 << "\"viewer_overview_point_budget\":"
        << report.viewer_overview_point_budget << "," << nl;
    out << i1 << "\"viewer_overview_tile_budget\":"
        << report.viewer_overview_tile_budget << "," << nl;
    out << i1 << "\"viewer_overview_payload_budget_bytes\":"
        << report.viewer_overview_payload_budget_bytes << "," << nl;
    out << i1 << "\"viewer_selected_overview_tiles\":"
        << report.viewer_selected_overview_tiles << "," << nl;
    out << i1 << "\"viewer_selected_overview_source_points\":"
        << report.viewer_selected_overview_source_points << "," << nl;
    out << i1 << "\"viewer_selected_overview_payload_bytes\":"
        << report.viewer_selected_overview_payload_bytes << "," << nl;
    out << i1 << "\"viewer_overview_sample_stride\":"
        << report.viewer_overview_sample_stride << "," << nl;
    out << i1 << "\"viewer_estimated_overview_points\":"
        << report.viewer_estimated_overview_points << "," << nl;
    out << i1 << "\"viewer_largest_startup_payload_bytes\":"
        << report.viewer_largest_startup_payload_bytes << "," << nl;
    out << i1 << "\"lod_summary_block_count\":"
        << report.lod_summary_block_count << "," << nl;
    out << i1 << "\"lod_summary_payload_bytes\":"
        << report.lod_summary_payload_bytes << "," << nl;
    out << i1 << "\"largest_lod_summary_payload_bytes\":"
        << report.largest_lod_summary_payload_bytes << "," << nl;
    out << i1 << "\"lod_summary_status\":\""
        << json_escape(report.lod_summary_status) << "\"," << nl;
    out << i1 << "\"viewer_ready\":"
        << (report.viewer_ready ? "true" : "false") << "," << nl;
    out << i1 << "\"compression_status\":\""
        << json_escape(report.compression_status) << "\"," << nl;
    out << i1 << "\"crs_status\":\"" << json_escape(report.crs_status)
        << "\"," << nl;
    out << i1 << "\"chunk_size\":" << report.chunk_size << "," << nl;
    out << i1 << "\"detected_format\":\""
        << json_escape(pointcloud_format_name(report.detected_format))
        << "\"," << nl;
    out << i1 << "\"external_dependency_status\":\""
        << json_escape(report.external_dependency_status) << "\"," << nl;
    out << i1 << "\"point_count_status\":\""
        << json_escape(report.point_count_status) << "\"," << nl;
    out << i1 << "\"declared_point_count\":"
        << report.declared_point_count << "," << nl;
    out << i1 << "\"error\":\"" << json_escape(report.error) << "\","
        << nl;
    out << i1 << "\"estimated_chunk_memory_bytes\":"
        << report.estimated_chunk_memory_bytes << "," << nl;
    out << i1 << "\"estimated_import_memory_bytes\":"
        << report.estimated_import_memory_bytes << "," << nl;
    out << i1 << "\"estimated_temp_storage_bytes\":"
        << report.estimated_temp_storage_bytes << "," << nl;
    out << i1 << "\"available_temp_storage_bytes\":"
        << report.available_temp_storage_bytes << "," << nl;
    out << i1 << "\"memory_guard_limit_bytes\":"
        << report.memory_guard_limit_bytes << "," << nl;
    out << i1 << "\"memory_guard_source\":\""
        << json_escape(report.memory_guard_source) << "\"," << nl;
    out << i1 << "\"process_peak_resident_memory_bytes\":"
        << report.process_peak_resident_memory_bytes << "," << nl;
    out << i1 << "\"process_peak_resident_memory_source\":\""
        << json_escape(report.process_peak_resident_memory_source) << "\","
        << nl;
    out << i1 << "\"max_memory_mb\":" << report.max_memory_mb << ","
        << nl;
    out << i1 << "\"temp_dir\":\"" << json_escape(report.temp_dir.string())
        << "\"," << nl;
    out << i1 << "\"tile_strategy\":\""
        << json_escape(report.tile_strategy) << "\"," << nl;
    out << i1 << "\"streaming_status\":\""
        << json_escape(report.streaming_status) << "\"," << nl;
    out << i1 << "\"max_points_per_tile\":"
        << report.max_points_per_tile << "," << nl;
    out << i1 << "\"spatial_grid_cells_per_axis\":"
        << report.spatial_grid_cells_per_axis << "," << nl;
    out << i1 << "\"spatial_grid_nominal_cell_count\":"
        << report.spatial_grid_nominal_cell_count << "," << nl;
    out << i1 << "\"spatial_grid_non_empty_cells\":"
        << report.spatial_grid_non_empty_cells << "," << nl;
    out << i1 << "\"point_tile_chunk_count\":"
        << report.point_tile_chunk_count << "," << nl;
    out << i1 << "\"progress_update_count\":"
        << report.progress_update_count << "," << nl;
    out << i1 << "\"incremental_report_write_count\":"
        << report.incremental_report_write_count << "," << nl;
    out << i1 << "\"progress_phase\":\""
        << json_escape(report.progress_phase) << "\"," << nl;
    out << i1 << "\"progress_percent\":" << report.progress_percent
        << "," << nl;
    out << i1 << "\"image_count\":" << report.image_count << "," << nl;
    out << i1 << "\"imported_attributes\":";
    write_string_array(out, report.imported_attributes, pretty, i1);
    out << "," << nl;
    out << i1 << "\"skipped_attributes\":";
    write_string_array(out, report.skipped_attributes, pretty, i1);
    out << "," << nl;
    out << i1 << "\"input_file\":\""
        << json_escape(report.input_file.string()) << "\"," << nl;
    out << i1 << "\"input_file_size\":" << report.input_file_size
        << "," << nl;
    out << i1 << "\"output_file\":\""
        << json_escape(report.output_file.string()) << "\"," << nl;
    out << i1 << "\"output_commit_status\":\""
        << json_escape(report.output_commit_status) << "\"," << nl;
    out << i1 << "\"cancelled\":"
        << (report.cancelled ? "true" : "false") << "," << nl;
    out << i1 << "\"output_file_size\":" << report.output_file_size
        << "," << nl;
    out << i1 << "\"point_count\":" << report.point_count << "," << nl;
    out << i1 << "\"scan_count\":" << report.scan_count << "," << nl;
    out << i1 << "\"success\":" << (report.success ? "true" : "false")
        << "," << nl;
    out << i1 << "\"tile_count\":" << report.tile_count << "," << nl;
    out << i1 << "\"total_point_tile_payload_bytes\":"
        << report.total_point_tile_payload_bytes << "," << nl;
    out << i1 << "\"validation_ok\":"
        << (report.validation_ok ? "true" : "false") << "," << nl;
    out << i1 << "\"validation_result\":\""
        << json_escape(report.validation_result) << "\"," << nl;
    out << i1 << "\"warnings\":";
    write_string_array(out, report.warnings, pretty, i1);
    out << nl << indent << "}";
}

bool has_supported_extension(const std::filesystem::path& path) {
    return detect_pointcloud_format(path) != DetectedPointCloudFormat::Unknown;
}

void create_parent_directories(const std::filesystem::path& path) {
    const std::filesystem::path parent = path.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent);
    }
}

std::filesystem::path partial_output_path(
    const std::filesystem::path& output_path) {
    std::filesystem::path partial = output_path;
    partial += ".partial";
    return partial;
}

bool paths_refer_to_same_location(const std::filesystem::path& left,
                                  const std::filesystem::path& right) {
    std::error_code error;
    if (std::filesystem::equivalent(left, right, error)) {
        return true;
    }

    error.clear();
    const std::filesystem::path absolute_left =
        std::filesystem::absolute(left, error);
    if (error) {
        return false;
    }
    error.clear();
    const std::filesystem::path absolute_right =
        std::filesystem::absolute(right, error);
    return !error && absolute_left.lexically_normal() ==
                         absolute_right.lexically_normal();
}

void validate_converter_paths(const std::filesystem::path& input_path,
                              const std::filesystem::path& output_path) {
    if (paths_refer_to_same_location(input_path, output_path)) {
        throw ConverterError(
            "Converter input and output must be different files.");
    }
    if (paths_refer_to_same_location(input_path,
                                     partial_output_path(output_path))) {
        throw ConverterError(
            "Converter input conflicts with the staged output path: " +
            partial_output_path(output_path).string() + ".");
    }
}

void replace_output_file(const std::filesystem::path& staged_path,
                         const std::filesystem::path& output_path) {
#if defined(_WIN32)
    if (!MoveFileExW(staged_path.c_str(),
                     output_path.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        const std::error_code error(static_cast<int>(GetLastError()),
                                    std::system_category());
        throw ConverterError("Failed to commit staged OPX output: " +
                             error.message());
    }
#else
    std::error_code error;
    std::filesystem::rename(staged_path, output_path, error);
    if (error) {
        throw ConverterError("Failed to commit staged OPX output: " +
                             error.message());
    }
#endif
}

class ScopedConverterOutput {
public:
    explicit ScopedConverterOutput(const std::filesystem::path& output_path)
        : output_path_(output_path),
          staged_path_(partial_output_path(output_path)) {
        std::error_code error;
        std::filesystem::remove(staged_path_, error);
        if (error) {
            throw ConverterError("Failed to remove stale staged OPX output: " +
                                 error.message());
        }
    }

    ~ScopedConverterOutput() {
        if (!committed_) {
            std::error_code ignored;
            std::filesystem::remove(staged_path_, ignored);
        }
    }

    ScopedConverterOutput(const ScopedConverterOutput&) = delete;
    ScopedConverterOutput& operator=(const ScopedConverterOutput&) = delete;

    [[nodiscard]] const std::filesystem::path& staged_path() const noexcept {
        return staged_path_;
    }

    void commit() {
        if (!std::filesystem::is_regular_file(staged_path_)) {
            throw ConverterError("Converter did not produce a staged OPX output.");
        }
        replace_output_file(staged_path_, output_path_);
        committed_ = true;
    }

private:
    std::filesystem::path output_path_;
    std::filesystem::path staged_path_;
    bool committed_ = false;
};

std::vector<std::string> las_standard_attributes(LasPointFormat format) {
    std::vector<std::string> attributes = {
        "intensity",
        "return_number",
        "number_of_returns",
        "classification",
        "scan_angle_rank",
        "user_data",
        "point_source_id"};
    if (format == LasPointFormat::Format1 ||
        format == LasPointFormat::Format3) {
        attributes.push_back("gps_time");
    }
    if (format == LasPointFormat::Format2 ||
        format == LasPointFormat::Format3) {
        attributes.push_back("red");
        attributes.push_back("green");
        attributes.push_back("blue");
    }
    return attributes;
}

std::string las_crs_status(const LasCrsMetadata& metadata) {
    if (metadata.wkt_metadata.valid) {
        return metadata.wkt_metadata.epsg_code
            ? "WKT EPSG:" + std::to_string(*metadata.wkt_metadata.epsg_code)
            : "WKT CRS metadata";
    }
    if (metadata.epsg_code) {
        return "EPSG:" + std::to_string(*metadata.epsg_code);
    }
    if (metadata.has_geotiff) {
        return "GeoTIFF CRS metadata";
    }
    if (metadata.has_wkt) {
        return "WKT CRS metadata present but not parsed";
    }
    return "not present";
}

std::uint64_t count_text_points(const std::filesystem::path& path,
                                bool has_header) {
    std::ifstream input(path);
    if (!input) {
        throw ConverterError("Failed to open point cloud file: " +
                             path.string());
    }
    std::uint64_t count = 0;
    std::string line;
    bool first = true;
    while (std::getline(input, line)) {
        if (line.empty()) {
            continue;
        }
        if (first && has_header) {
            first = false;
            continue;
        }
        first = false;
        ++count;
    }
    return count;
}

std::uint64_t inspect_ply_vertex_count(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw ConverterError("Failed to open PLY file: " + path.string());
    }
    std::string line;
    std::uint64_t vertex_count = 0;
    while (std::getline(input, line)) {
        if (line.rfind("element vertex ", 0) == 0) {
            vertex_count =
                static_cast<std::uint64_t>(std::stoull(line.substr(15)));
        }
        if (line == "end_header" || line == "end_header\r") {
            break;
        }
    }
    return vertex_count;
}

std::string validate_output_path(const std::filesystem::path& path) {
    (void)open_dataset(path);
    return "valid";
}

std::vector<BlockDescriptor> point_tile_blocks(
    const RootDirectory& directory) {
    std::vector<BlockDescriptor> blocks;
    const std::uint32_t value = block_type_value(BlockType::PointTile);
    for (const BlockDescriptor& descriptor : directory.descriptors) {
        if (descriptor.block_type == value) {
            blocks.push_back(descriptor);
        }
    }
    return blocks;
}

bool contains_block(const RootDirectory& directory, BlockType type) {
    const std::uint32_t value = block_type_value(type);
    return std::any_of(directory.descriptors.begin(),
                       directory.descriptors.end(),
                       [value](const BlockDescriptor& descriptor) {
                           return descriptor.block_type == value;
                       });
}

opx::PointTile read_point_tile_metadata_from_file(
    const std::filesystem::path& path,
    const BlockDescriptor& descriptor) {
    if (descriptor.payload_offset > static_cast<std::uint64_t>(
                                        std::numeric_limits<std::streamoff>::max())) {
        throw ConverterError("PointTile offset is too large to seek.");
    }
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw ConverterError("Failed to open OPX output for PointTile metadata.");
    }
    input.seekg(static_cast<std::streamoff>(descriptor.payload_offset));
    if (!input) {
        throw ConverterError("Failed to seek to PointTile metadata.");
    }
    return read_point_tile_metadata(input, descriptor.payload_size);
}

void append_unique_warning(ConverterJobReport& job, std::string warning) {
    if (std::find(job.warnings.begin(), job.warnings.end(), warning) ==
        job.warnings.end()) {
        job.warnings.push_back(std::move(warning));
    }
}

std::string summarize_compression_status(bool saw_rle,
                                         bool saw_zstd,
                                         bool saw_other) {
    if (saw_other) {
        return "mixed/unsupported";
    }
    if (saw_rle && saw_zstd) {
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

struct OverviewTile {
    std::uint64_t point_count = 0;
    std::uint64_t payload_bytes = 0;
};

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

void fill_large_container_diagnostics(
    ConverterJobReport& job,
    const std::filesystem::path& physical_output_path = {}) {
    const std::filesystem::path& path = physical_output_path.empty()
        ? job.output_file
        : physical_output_path;
    if (path.empty() || !std::filesystem::exists(path)) {
        return;
    }
    job.output_file_size =
        static_cast<std::uint64_t>(std::filesystem::file_size(path));
    if (job.output_file_size > kFourGiB) {
        append_unique_warning(
            job,
            "Output OPX exceeds 4 GiB; use 64-bit tooling and range-readable workflows.");
    }

    const OpxSuperblock superblock = read_superblock_file(path);
    const RootDirectory directory =
        read_root_directory_file(path,
                                 superblock.root_directory_offset);
    const std::vector<BlockDescriptor> tiles = point_tile_blocks(directory);
    const bool has_lod_summary =
        contains_block(directory, BlockType::LodSummary);
    job.tile_count = static_cast<std::uint64_t>(tiles.size());
    job.total_point_tile_payload_bytes = 0;
    job.largest_tile_payload_bytes = 0;
    job.largest_tile_point_count = 0;
    job.average_tile_point_count = 0;
    job.viewer_overview_point_budget = kDefaultViewerOverviewPointBudget;
    job.viewer_overview_tile_budget = kDefaultViewerOverviewTileBudget;
    job.viewer_overview_payload_budget_bytes =
        kDefaultViewerOverviewPayloadBudgetBytes;
    job.viewer_selected_overview_tiles = 0;
    job.viewer_selected_overview_source_points = 0;
    job.viewer_selected_overview_payload_bytes = 0;
    job.viewer_overview_sample_stride = 1;
    job.viewer_estimated_overview_points = 0;
    job.viewer_largest_startup_payload_bytes = 0;
    job.lod_summary_block_count = 0;
    job.lod_summary_payload_bytes = 0;
    job.largest_lod_summary_payload_bytes = 0;
    job.lod_summary_status = "none";
    job.viewer_ready = true;
    bool saw_rle = false;
    bool saw_zstd = false;
    bool saw_other = false;
    bool saw_viewer_blocking_issue = false;
    std::uint64_t point_count_from_tiles = 0;
    std::vector<OverviewTile> overview_tiles;
    overview_tiles.reserve(tiles.size());
    for (const BlockDescriptor& descriptor : directory.descriptors) {
        if (descriptor.block_type ==
            block_type_value(BlockType::LodSummary)) {
            job.lod_summary_block_count =
                checked_add(job.lod_summary_block_count, 1);
            job.lod_summary_payload_bytes =
                checked_add(job.lod_summary_payload_bytes,
                            descriptor.payload_size);
            job.largest_lod_summary_payload_bytes =
                std::max(job.largest_lod_summary_payload_bytes,
                         descriptor.payload_size);
        }
        if (!is_viewer_startup_block(descriptor.block_type)) {
            continue;
        }
        job.viewer_largest_startup_payload_bytes =
            std::max(job.viewer_largest_startup_payload_bytes,
                     descriptor.payload_size);
    }
    if (job.viewer_largest_startup_payload_bytes >
        kViewerRecommendedMaxStartupBlockBytes) {
        saw_viewer_blocking_issue = true;
        append_unique_warning(
            job,
            "Viewer startup block exceeds the recommended viewer startup size.");
    }
    job.lod_summary_status =
        summarize_lod_summary_status(job.lod_summary_block_count,
                                     job.largest_lod_summary_payload_bytes);
    if (job.lod_summary_status == "large") {
        append_unique_warning(
            job,
            "LodSummary payload is large; the current Viewer skips it at first paint, but LOD-aware clients may benefit from regenerating with the current converter.");
    }
    for (const BlockDescriptor& descriptor : tiles) {
        job.total_point_tile_payload_bytes =
            checked_add(job.total_point_tile_payload_bytes,
                        descriptor.payload_size);
        job.largest_tile_payload_bytes =
            std::max(job.largest_tile_payload_bytes, descriptor.payload_size);
        try {
            const PointTile tile =
                read_point_tile_metadata_from_file(path, descriptor);
            point_count_from_tiles =
                checked_add(point_count_from_tiles, tile.point_count);
            overview_tiles.push_back(
                OverviewTile{tile.point_count, descriptor.payload_size});
            job.largest_tile_point_count =
                std::max(job.largest_tile_point_count, tile.point_count);
            for (const CompressionDescriptor& compression :
                 tile.stream_compression) {
                if (compression.codec == CompressionCodec::RleUInt8) {
                    saw_rle = true;
                } else if (compression.codec == CompressionCodec::Zstd) {
                    saw_zstd = true;
                } else if (compression.codec != CompressionCodec::None) {
                    saw_other = true;
                }
            }
        } catch (const std::exception& error) {
            saw_other = true;
            append_unique_warning(
                job,
                std::string("Could not inspect PointTile compression metadata: ") +
                    error.what());
        }
    }
    if (job.tile_count != 0) {
        job.average_tile_payload_bytes =
            job.total_point_tile_payload_bytes / job.tile_count;
        job.average_tile_point_count = point_count_from_tiles / job.tile_count;
    }
    if (job.largest_tile_payload_bytes >
        kViewerRecommendedMaxTilePayloadBytes) {
        saw_viewer_blocking_issue = true;
        append_unique_warning(
            job,
            "PointTile payload exceeds the recommended viewer tile size.");
    }
    if (!has_lod_summary) {
        saw_viewer_blocking_issue = true;
        append_unique_warning(
            job,
            job.output_file_size >= kFourGiB
                ? "Large viewer files should include a LodSummary block; use --preset viewer or --with-lod for viewer-ready large datasets."
                : "Viewer profile recommends a LodSummary block; use --preset viewer or --with-lod for viewer-ready datasets.");
    }
    if (point_count_from_tiles != 0 && job.point_count == 0) {
        job.point_count = point_count_from_tiles;
    }
    const std::vector<OverviewTile> selected_tiles = select_overview_tiles(
        overview_tiles, job.viewer_overview_tile_budget,
        job.viewer_overview_payload_budget_bytes);
    job.viewer_selected_overview_tiles =
        static_cast<std::uint64_t>(selected_tiles.size());
    for (const OverviewTile& tile : selected_tiles) {
        job.viewer_selected_overview_source_points = checked_add(
            job.viewer_selected_overview_source_points, tile.point_count);
        job.viewer_selected_overview_payload_bytes = checked_add(
            job.viewer_selected_overview_payload_bytes, tile.payload_bytes);
    }
    const std::uint64_t overview_source_points =
        job.viewer_selected_overview_source_points != 0
            ? job.viewer_selected_overview_source_points
            : (point_count_from_tiles != 0 ? point_count_from_tiles
                                           : job.point_count);
    if (overview_source_points > job.viewer_overview_point_budget) {
        job.viewer_overview_sample_stride =
            ceil_div(overview_source_points, job.viewer_overview_point_budget);
    }
    if (overview_source_points != 0) {
        if (!selected_tiles.empty()) {
            for (const OverviewTile& tile : selected_tiles) {
                job.viewer_estimated_overview_points = checked_add(
                    job.viewer_estimated_overview_points,
                    ceil_div(tile.point_count,
                             job.viewer_overview_sample_stride));
            }
        } else {
            job.viewer_estimated_overview_points =
                ceil_div(overview_source_points,
                         job.viewer_overview_sample_stride);
        }
    }
    if (point_count_from_tiles > job.viewer_overview_point_budget ||
        job.viewer_selected_overview_tiles < job.tile_count) {
        std::ostringstream warning;
        warning << "Viewer initial overview is budgeted: estimated "
                << job.viewer_estimated_overview_points << " rendered point(s)"
                << " from " << job.viewer_selected_overview_source_points
                << " selected / " << point_count_from_tiles
                << " source point(s) across "
                << job.viewer_selected_overview_tiles << " of "
                << job.tile_count
                << " tile(s). This does not mean conversion skipped points; "
                   "increase viewer budgets or switch LOD mode to Full for "
                   "detail inspection.";
        append_unique_warning(job, warning.str());
    }
    job.compression_status =
        summarize_compression_status(saw_rle, saw_zstd, saw_other);
    if (saw_zstd || saw_other) {
        saw_viewer_blocking_issue = true;
        append_unique_warning(
            job,
            "Viewer cannot decode every PointTile compression mode in this output.");
    }
    job.viewer_ready = !saw_viewer_blocking_issue;
}

void fill_from_import_report(ConverterJobReport& job,
                             const PointCloudImportReport& import_report) {
    job.detected_format = import_report.detected_format;
    job.point_count = import_report.point_count;
    job.declared_point_count = import_report.declared_point_count;
    job.scan_count = import_report.scan_count;
    job.image_count = import_report.image_count;
    job.imported_attributes = import_report.imported_attributes;
    job.skipped_attributes = import_report.skipped_attributes;
    job.warnings = import_report.warnings;
    job.crs_status = import_report.crs_status;
    job.external_dependency_status = import_report.external_dependency_status;
    job.streaming_status = import_report.streaming_status;
    job.point_count_status = import_report.point_count_status;
    job.chunk_size = import_report.chunk_size;
    job.max_memory_mb = import_report.max_memory_mb;
    job.temp_dir = import_report.temp_dir;
    if (import_report.estimated_chunk_memory_bytes != 0) {
        job.estimated_chunk_memory_bytes =
            import_report.estimated_chunk_memory_bytes;
    }
    job.estimated_import_memory_bytes =
        import_report.estimated_import_memory_bytes;
    job.estimated_temp_storage_bytes =
        import_report.estimated_temp_storage_bytes;
    job.available_temp_storage_bytes =
        import_report.available_temp_storage_bytes;
    job.memory_guard_limit_bytes = import_report.memory_guard_limit_bytes;
    job.memory_guard_source = import_report.memory_guard_source;
    job.tile_strategy = import_report.tile_strategy;
    job.max_points_per_tile = import_report.max_points_per_tile;
    job.spatial_grid_cells_per_axis =
        import_report.spatial_grid_cells_per_axis;
    job.spatial_grid_nominal_cell_count =
        import_report.spatial_grid_nominal_cell_count;
    job.spatial_grid_non_empty_cells =
        import_report.spatial_grid_non_empty_cells;
    job.point_tile_chunk_count = import_report.point_tile_chunk_count;
}

void fill_conversion_rate_diagnostics(ConverterJobReport& job) {
    if (job.import_seconds > 0.0 && job.input_file_size != 0) {
        job.input_mib_per_second =
            (static_cast<double>(job.input_file_size) / kMebibyte) /
            job.import_seconds;
    }
    if (job.conversion_seconds <= 0.0) {
        return;
    }
    if (job.point_count != 0) {
        job.points_per_second =
            static_cast<double>(job.point_count) / job.conversion_seconds;
    }
    if (job.output_file_size != 0) {
        job.output_mib_per_second =
            (static_cast<double>(job.output_file_size) / kMebibyte) /
            job.conversion_seconds;
    }
    if (job.total_point_tile_payload_bytes != 0) {
        job.point_tile_payload_mib_per_second =
            (static_cast<double>(job.total_point_tile_payload_bytes) /
             kMebibyte) /
            job.conversion_seconds;
    }
}

} // namespace

ConverterError::ConverterError(const std::string& message)
    : std::runtime_error(message) {}

std::string converter_preset_name(ConverterPreset preset) {
    switch (preset) {
    case ConverterPreset::Custom:
        return "custom";
    case ConverterPreset::Archive:
        return "archive";
    case ConverterPreset::Viewer:
        return "viewer";
    case ConverterPreset::Exchange:
        return "exchange";
    }
    return "custom";
}

ConverterPreset converter_preset_from_name(const std::string& name) {
    const std::string value = lower_copy(name);
    if (value == "custom") {
        return ConverterPreset::Custom;
    }
    if (value == "archive") {
        return ConverterPreset::Archive;
    }
    if (value == "viewer") {
        return ConverterPreset::Viewer;
    }
    if (value == "exchange") {
        return ConverterPreset::Exchange;
    }
    throw ConverterError("Unknown converter preset: " + name + ".");
}

void apply_converter_preset(ConverterOptions& options,
                            ConverterPreset preset) {
    options.preset = preset;
    switch (preset) {
    case ConverterPreset::Custom:
        break;
    case ConverterPreset::Archive:
        options.import_options.layout_profile = LayoutProfile::LocalOptimized;
        options.import_options.tiling_mode = TilingMode::FixedGrid;
        options.import_options.with_integrity = true;
        options.import_options.with_lod = false;
        options.import_options.point_tile_attribute_compression =
            CompressionCodec::None;
        break;
    case ConverterPreset::Viewer:
        options.import_options.layout_profile = LayoutProfile::CloudOptimized;
        options.import_options.tiling_mode = TilingMode::AdaptiveOctree;
        options.import_options.with_lod = true;
        options.import_options.point_tile_attribute_compression =
            CompressionCodec::None;
        break;
    case ConverterPreset::Exchange:
        options.import_options.layout_profile = LayoutProfile::LocalOptimized;
        options.import_options.tiling_mode = TilingMode::FixedGrid;
        options.import_options.with_lod = true;
        options.import_options.point_tile_attribute_compression =
            CompressionCodec::RleUInt8;
        break;
    }
}

ConverterJobReport inspect_pointcloud_file(
    const std::filesystem::path& input_path,
    const ConverterOptions& options) {
    ConverterJobReport report;
    report.input_file = input_path;
    update_input_file_diagnostics(report);
    report.detected_format = options.import_options.format ==
            DetectedPointCloudFormat::Unknown
        ? detect_pointcloud_format(input_path)
        : options.import_options.format;
    report.success = report.detected_format != DetectedPointCloudFormat::Unknown;
    report.validation_result = "inspect only";
    report.max_memory_mb = options.import_options.max_memory_mb;
    report.temp_dir = options.import_options.temp_dir;
    report.chunk_size = options.import_options.e57_chunk_size;
    report.max_points_per_tile = options.import_options.max_points_per_tile;
    if (report.max_memory_mb != 0) {
        report.memory_guard_limit_bytes =
            pointcloud_explicit_memory_guard_bytes(report.max_memory_mb);
        report.memory_guard_source = "explicit";
    }

    try {
        switch (report.detected_format) {
        case DetectedPointCloudFormat::LAS: {
            const LasFile las = read_las_metadata_file(input_path);
            report.external_dependency_status = "none";
            report.streaming_status = "LAS chunked staged PointTiles";
            report.tile_strategy = "sequential_chunks";
            set_inspect_point_count(
                report,
                las.header.extended_number_of_point_records != 0
                    ? las.header.extended_number_of_point_records
                    : las.header.point_count);
            report.estimated_import_memory_bytes =
                estimate_pointcloud_import_memory_bytes(
                    std::min(report.point_count,
                             std::min(
                                 options.import_options.e57_chunk_size,
                                 std::max<std::uint64_t>(
                                     1U,
                                     options.import_options.max_points_per_tile))));
            report.imported_attributes =
                las_standard_attributes(las.header.point_data_format);
            report.crs_status = las_crs_status(extract_las_crs_metadata(las));
            break;
        }
        case DetectedPointCloudFormat::LAZ:
            report.external_dependency_status = laz_support_built()
                ? "LAZ backend: LASzip"
                : "LAZ support is not built";
            report.streaming_status = laz_support_built()
                ? "LAZ chunked staged PointTiles"
                : "unsupported";
            report.tile_strategy = laz_support_built()
                ? "sequential_chunks"
                : "unsupported";
            set_inspect_point_count(
                report,
                preflight_pointcloud_declared_point_count(input_path,
                                                         options.import_options,
                                                         report.detected_format));
            report.warnings.push_back(laz_support_built()
                                          ? "LAZ inspection read the public "
                                            "LAS-compatible header only."
                                          : "LAZ support is not built.");
            break;
        case DetectedPointCloudFormat::E57: {
            if (!e57_support_built()) {
                report.external_dependency_status = "E57 support is not built";
                report.streaming_status = "unsupported";
                report.warnings.push_back("E57 support is not built.");
                break;
            }
            E57ImportOptions e57_options;
            e57_options.epsg_code = options.import_options.epsg_code;
            e57_options.coordinate_scale =
                options.import_options.coordinate_scale;
            e57_options.tiles_per_axis = options.import_options.tiles_per_axis;
            e57_options.tiling_mode = options.import_options.tiling_mode;
            e57_options.max_points_per_tile =
                options.import_options.max_points_per_tile;
            e57_options.max_octree_depth =
                options.import_options.max_octree_depth;
            e57_options.layout_profile =
                options.import_options.layout_profile;
            e57_options.with_lod = options.import_options.with_lod;
            e57_options.with_integrity =
                options.import_options.with_integrity;
            e57_options.point_tile_attribute_compression =
                options.import_options.point_tile_attribute_compression;
            e57_options.apply_scan_pose = true;
            e57_options.chunk_size = options.import_options.e57_chunk_size;
            e57_options.max_memory_mb = options.import_options.max_memory_mb;
            e57_options.temp_dir = options.import_options.temp_dir;

            const E57ImportReport e57_report =
                preflight_e57_file(input_path, e57_options);
            report.external_dependency_status =
                "E57 backend: " + e57_report.backend_name;
            if (!e57_report.backend_version.empty()) {
                report.external_dependency_status +=
                    " " + e57_report.backend_version;
            }
            report.streaming_status = "E57 chunked reader";
            report.scan_count = e57_report.scan_count;
            report.image_count = e57_report.image_count;
            report.point_count = e57_report.declared_point_count;
            report.declared_point_count = e57_report.declared_point_count;
            report.point_count_status =
                report.declared_point_count == 0 ? "unknown" : "declared_only";
            report.imported_attributes = e57_report.imported_attributes;
            report.warnings = e57_report.warnings;
            report.crs_status = e57_report.crs_status;
            report.chunk_size = e57_report.chunk_size;
            report.estimated_chunk_memory_bytes =
                e57_report.estimated_chunk_memory_bytes;
            report.estimated_temp_storage_bytes =
                e57_report.estimated_temp_storage_bytes;
            report.available_temp_storage_bytes =
                e57_report.available_temp_storage_bytes;
            report.tile_strategy = e57_report.tile_strategy;
            report.max_points_per_tile = e57_report.max_points_per_tile;
            report.spatial_grid_cells_per_axis =
                e57_report.spatial_grid_cells_per_axis;
            report.spatial_grid_nominal_cell_count =
                e57_report.spatial_grid_nominal_cell_count;
            report.spatial_grid_non_empty_cells =
                e57_report.spatial_grid_non_empty_cells;
            report.point_tile_chunk_count =
                e57_report.point_tile_chunk_count;
            report.estimated_import_memory_bytes = 0;
            break;
        }
        case DetectedPointCloudFormat::PLY:
            report.external_dependency_status = "none";
            report.streaming_status = "in-memory tile build";
            report.tile_strategy = "dataset_builder";
            set_inspect_point_count(report,
                                    inspect_ply_vertex_count(input_path));
            break;
        case DetectedPointCloudFormat::PTS:
        case DetectedPointCloudFormat::PTX:
        case DetectedPointCloudFormat::XYZ:
            report.external_dependency_status = "none";
            report.streaming_status = "in-memory tile build";
            report.tile_strategy = "dataset_builder";
            set_inspect_point_count(
                report,
                count_text_points(input_path,
                                  options.import_options.has_header));
            break;
        case DetectedPointCloudFormat::Unknown:
            report.success = false;
            report.error = "unknown point cloud format";
            break;
        }
        add_inspect_memory_limit_warning(report,
                                         options.import_options.max_memory_mb);
        update_process_memory_diagnostics(report);
    } catch (const std::exception& error) {
        report.success = false;
        report.error = error.what();
        update_process_memory_diagnostics(report);
    }
    return report;
}

ConverterJobReport convert_pointcloud_file(
    const std::filesystem::path& input_path,
    const std::filesystem::path& output_path,
    const ConverterOptions& options) {
    ConverterJobReport job;
    job.input_file = input_path;
    job.output_file = output_path;
    update_input_file_diagnostics(job);
    job.max_memory_mb = options.import_options.max_memory_mb;
    job.temp_dir = options.import_options.temp_dir;
    job.chunk_size = options.import_options.e57_chunk_size;
    job.max_points_per_tile = options.import_options.max_points_per_tile;
    if (job.max_memory_mb != 0) {
        job.memory_guard_limit_bytes =
            pointcloud_explicit_memory_guard_bytes(job.max_memory_mb);
        job.memory_guard_source = "explicit";
    }
    job.estimated_chunk_memory_bytes =
        estimate_pointcloud_import_memory_bytes(
            options.import_options.e57_chunk_size);
    const auto start = std::chrono::steady_clock::now();

    PointCloudImportReport import_report;
    PointCloudImportOptions import_options = options.import_options;
    const PointCloudImportProgressCallback user_progress =
        import_options.progress_callback;
    std::chrono::steady_clock::time_point last_incremental_report_write;
    auto write_incremental_report = [&](bool force = false) {
        const auto now = std::chrono::steady_clock::now();
        if (!force &&
            last_incremental_report_write.time_since_epoch().count() != 0 &&
            now - last_incremental_report_write <
                kIncrementalReportInterval) {
            return;
        }
        update_process_memory_diagnostics(job);
        if (!options.incremental_report_path.empty()) {
            const std::uint64_t previous_write_count =
                job.incremental_report_write_count;
            ++job.incremental_report_write_count;
            try {
                write_converter_report_json(job,
                                            options.incremental_report_path);
            } catch (const std::exception& error) {
                job.incremental_report_write_count = previous_write_count;
                if (std::find(job.warnings.begin(),
                              job.warnings.end(),
                              error.what()) == job.warnings.end()) {
                    job.warnings.push_back(
                        std::string("Failed to write incremental report: ") +
                        error.what());
                }
            }
        }
        last_incremental_report_write = now;
    };
    import_options.progress_callback =
        [&](const PointCloudImportProgress& progress) {
            const std::string next_phase =
                pointcloud_import_progress_phase_name(progress.phase);
            const bool phase_changed = next_phase != job.progress_phase;
            const bool force_major_phase =
                phase_changed &&
                progress.phase != PointCloudImportProgressPhase::ChunkImport &&
                progress.phase != PointCloudImportProgressPhase::TileWrite;
            job.progress_phase = next_phase;
            job.progress_percent = progress.percent;
            ++job.progress_update_count;
            if (progress.imported_points != 0) {
                job.point_count = progress.imported_points;
            }
            write_incremental_report(force_major_phase);
            if (user_progress) {
                user_progress(progress);
            }
        };
    try {
        job.detected_format = import_options.format ==
                DetectedPointCloudFormat::Unknown
            ? detect_pointcloud_format(input_path)
            : import_options.format;
        import_report.source_path = input_path;
        import_report.detected_format = job.detected_format;
        write_incremental_report(true);
        if (import_options.point_tile_attribute_compression ==
                CompressionCodec::Zstd &&
            !zstd_support_built()) {
            throw ConverterError(
                "ZSTD compression requested but OPX was built without "
                "OPX_ENABLE_ZSTD=ON.");
        }
        validate_converter_paths(input_path, output_path);
        create_parent_directories(output_path);
        ScopedConverterOutput staged_output(output_path);
        job.output_commit_status = "writing staged output";
        write_incremental_report(true);
        {
            ScopedSeconds timer(job.import_seconds);
            (void)import_pointcloud_to_opx(input_path,
                                           staged_output.staged_path(),
                                           import_options,
                                           &import_report);
        }
        throw_if_import_cancelled(import_options.cancellation_requested);
        fill_from_import_report(job, import_report);
        job.output_commit_status = "staged";
        {
            ScopedSeconds timer(job.output_analysis_seconds);
            fill_large_container_diagnostics(job,
                                             staged_output.staged_path());
        }
        if (options.validate_output) {
            throw_if_import_cancelled(import_options.cancellation_requested);
            if (import_options.progress_callback) {
                import_options.progress_callback(
                    PointCloudImportProgress{PointCloudImportProgressPhase::Validation,
                                             "Validating OPX output.",
                                             1,
                                             1,
                                             0,
                                             0,
                                             job.point_count,
                                             100.0});
            }
            {
                ScopedSeconds timer(job.validation_seconds);
                job.validation_result =
                    validate_output_path(staged_output.staged_path());
            }
            job.validation_ok = job.validation_result == "valid";
            if (!job.validation_ok) {
                throw ConverterError("Validation failed: " +
                                     job.validation_result);
            }
        }
        throw_if_import_cancelled(import_options.cancellation_requested);
        {
            ScopedSeconds timer(job.output_commit_seconds);
            staged_output.commit();
        }
        job.output_commit_status = "committed";
        job.success = true;
        job.progress_phase = "complete";
        job.progress_percent = 100.0;
        {
            ScopedSeconds timer(job.output_analysis_seconds);
            fill_large_container_diagnostics(job);
        }
    } catch (const ImportCancelledError&) {
        fill_from_import_report(job, import_report);
        job.cancelled = true;
        job.success = false;
        job.progress_phase = "cancelled";
        if (job.output_commit_status != "not started") {
            job.output_commit_status = "discarded after cancellation";
        }
        job.error = "Conversion cancelled by user.";
    } catch (const std::bad_alloc&) {
        fill_from_import_report(job, import_report);
        job.success = false;
        if (job.output_commit_status != "not started") {
            job.output_commit_status = "discarded after failure";
        }
        job.error =
            "Out of memory while importing point cloud; for E57 try a smaller "
            "--chunk-size, and for LAS/LAZ/text/PLY use --max-memory-mb to "
            "fail early or split the input until the streaming builder path "
            "is enabled.";
    } catch (const std::exception& error) {
        fill_from_import_report(job, import_report);
        job.success = false;
        if (job.output_commit_status != "not started") {
            job.output_commit_status = "discarded after failure";
        }
        job.error = error.what();
    }

    const auto end = std::chrono::steady_clock::now();
    update_process_memory_diagnostics(job);
    job.conversion_seconds =
        std::chrono::duration<double>(end - start).count();
    fill_conversion_rate_diagnostics(job);
    write_incremental_report(true);
    return job;
}

ConverterBatchReport convert_pointcloud_directory(
    const std::filesystem::path& input_directory,
    const std::filesystem::path& output_directory,
    const ConverterOptions& options) {
    if (!std::filesystem::is_directory(input_directory)) {
        throw ConverterError("Input path is not a directory: " +
                             input_directory.string());
    }

    ConverterBatchReport batch;
    batch.input_directory = input_directory;
    batch.output_directory = output_directory;
    const auto start = std::chrono::steady_clock::now();

    auto convert_entry = [&](const std::filesystem::directory_entry& entry) {
        if (!entry.is_regular_file() || !has_supported_extension(entry.path())) {
            return;
        }
        const std::filesystem::path relative =
            std::filesystem::relative(entry.path(), input_directory);
        std::filesystem::path output = output_directory / relative;
        output.replace_extension(".opx");
        ConverterJobReport job =
            convert_pointcloud_file(entry.path(), output, options);
        if (job.success) {
            ++batch.converted_jobs;
            batch.total_point_count =
                checked_add(batch.total_point_count, job.point_count);
        } else {
            ++batch.failed_jobs;
        }
        if (job.process_peak_resident_memory_bytes != 0) {
            batch.process_peak_resident_memory_bytes =
                std::max(batch.process_peak_resident_memory_bytes,
                         job.process_peak_resident_memory_bytes);
            batch.process_peak_resident_memory_source =
                job.process_peak_resident_memory_source;
        }
        batch.jobs.push_back(std::move(job));
    };

    if (options.recursive) {
        for (const auto& entry :
             std::filesystem::recursive_directory_iterator(input_directory)) {
            convert_entry(entry);
        }
    } else {
        for (const auto& entry :
             std::filesystem::directory_iterator(input_directory)) {
            convert_entry(entry);
        }
    }

    const auto end = std::chrono::steady_clock::now();
    batch.conversion_seconds =
        std::chrono::duration<double>(end - start).count();
    if (batch.conversion_seconds > 0.0 && batch.total_point_count != 0) {
        batch.points_per_second =
            static_cast<double>(batch.total_point_count) /
            batch.conversion_seconds;
    }
    update_process_memory_diagnostics(batch);
    return batch;
}

std::string converter_job_report_to_json(const ConverterJobReport& report,
                                         bool pretty) {
    std::ostringstream out;
    write_job_json(out, report, pretty, "");
    out << (pretty ? "\n" : "");
    return out.str();
}

std::string converter_batch_report_to_json(
    const ConverterBatchReport& report,
    bool pretty) {
    const std::string nl = pretty ? "\n" : "";
    const std::string i1 = pretty ? "  " : "";
    const std::string i2 = pretty ? "    " : "";
    std::ostringstream out;
    out << "{" << nl;
    out << i1 << "\"conversion_seconds\":" << report.conversion_seconds
        << "," << nl;
    out << i1 << "\"points_per_second\":" << report.points_per_second
        << "," << nl;
    out << i1 << "\"converted_jobs\":" << report.converted_jobs << ","
        << nl;
    out << i1 << "\"failed_jobs\":" << report.failed_jobs << "," << nl;
    out << i1 << "\"input_directory\":\""
        << json_escape(report.input_directory.string()) << "\"," << nl;
    out << i1 << "\"process_peak_resident_memory_bytes\":"
        << report.process_peak_resident_memory_bytes << "," << nl;
    out << i1 << "\"process_peak_resident_memory_source\":\""
        << json_escape(report.process_peak_resident_memory_source) << "\","
        << nl;
    out << i1 << "\"jobs\":[";
    for (std::size_t i = 0; i < report.jobs.size(); ++i) {
        out << (i == 0 ? nl : "," + nl) << i2;
        write_job_json(out, report.jobs[i], pretty, i2);
    }
    if (!report.jobs.empty()) {
        out << nl << i1;
    }
    out << "]," << nl;
    out << i1 << "\"output_directory\":\""
        << json_escape(report.output_directory.string()) << "\"," << nl;
    out << i1 << "\"total_point_count\":" << report.total_point_count
        << nl;
    out << "}" << nl;
    return out.str();
}

void write_converter_report_json(const ConverterJobReport& report,
                                 const std::filesystem::path& path) {
    create_parent_directories(path);
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        throw ConverterError("Failed to write converter report: " +
                             path.string());
    }
    output << converter_job_report_to_json(report, true);
}

void write_converter_report_json(const ConverterBatchReport& report,
                                 const std::filesystem::path& path) {
    create_parent_directories(path);
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        throw ConverterError("Failed to write converter summary report: " +
                             path.string());
    }
    output << converter_batch_report_to_json(report, true);
}

} // namespace opx
