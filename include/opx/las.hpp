#pragma once

#include <opx/builder.hpp>
#include <opx/import_control.hpp>

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <iosfwd>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace opx {

inline constexpr char kLasFileSignature[4] = {'L', 'A', 'S', 'F'};
inline constexpr std::uint8_t kSupportedLasVersionMajor = 1;
inline constexpr std::uint8_t kSupportedLasVersionMinor = 2;
inline constexpr std::uint8_t kSupportedLas14VersionMinor = 4;
inline constexpr std::uint16_t kLas12HeaderSize = 227;
inline constexpr std::uint16_t kLas14HeaderSize = 375;

class LasError final : public std::runtime_error {
public:
    explicit LasError(const std::string& message);
};

enum class LasPointFormat : std::uint8_t {
    Format0 = 0,
    Format1 = 1,
    Format2 = 2,
    Format3 = 3,
    Format6 = 6,
    Format7 = 7,
    Format8 = 8,
    Format9 = 9,
    Format10 = 10
};

enum class LasExtraBytesType : std::uint8_t {
    Unknown = 0,
    UInt8 = 1,
    Int8 = 2,
    UInt16 = 3,
    Int16 = 4,
    UInt32 = 5,
    Int32 = 6,
    Float32 = 7,
    Float64 = 8
};

struct LasPublicHeader {
    std::uint16_t file_source_id = 0;
    std::uint16_t global_encoding = 0;
    std::array<std::uint8_t, 16> project_id{};
    std::uint8_t version_major = kSupportedLasVersionMajor;
    std::uint8_t version_minor = kSupportedLasVersionMinor;
    std::string system_identifier = "OPX";
    std::string generating_software = "OPX";
    std::uint16_t file_creation_day_of_year = 0;
    std::uint16_t file_creation_year = 0;
    std::uint16_t header_size = kLas12HeaderSize;
    std::uint32_t point_data_offset = kLas12HeaderSize;
    std::uint32_t variable_length_record_count = 0;
    LasPointFormat point_data_format = LasPointFormat::Format0;
    std::uint16_t point_data_record_length = 20;
    std::uint32_t point_count = 0;
    std::array<std::uint32_t, 5> points_by_return{};
    double scale_x = 1.0;
    double scale_y = 1.0;
    double scale_z = 1.0;
    double offset_x = 0.0;
    double offset_y = 0.0;
    double offset_z = 0.0;
    double max_x = 0.0;
    double min_x = 0.0;
    double max_y = 0.0;
    double min_y = 0.0;
    double max_z = 0.0;
    double min_z = 0.0;
    std::uint64_t start_of_waveform_data_packet_record = 0;
    std::uint64_t start_of_first_extended_variable_length_record = 0;
    std::uint32_t number_of_extended_variable_length_records = 0;
    std::uint64_t extended_number_of_point_records = 0;
    std::array<std::uint64_t, 15> extended_number_of_points_by_return{};
};

struct LasPoint {
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::int32_t z = 0;
    std::uint16_t intensity = 0;
    std::uint8_t return_number = 0;
    std::uint8_t number_of_returns = 0;
    std::uint8_t classification = 0;
    std::int8_t scan_angle_rank = 0;
    std::uint8_t user_data = 0;
    std::uint16_t point_source_id = 0;
    std::optional<double> gps_time;
    std::optional<std::array<std::uint16_t, 3>> rgb;
    std::vector<std::uint8_t> extra_bytes;
};

struct LasVlr {
    std::uint16_t reserved = 0;
    std::string user_id;
    std::uint16_t record_id = 0;
    std::string description;
    std::vector<std::uint8_t> payload;
};

struct LasEvlr {
    std::uint16_t reserved = 0;
    std::string user_id;
    std::uint16_t record_id = 0;
    std::string description;
    std::vector<std::uint8_t> payload;
};

struct LasEvlrHeaderSummary {
    std::string user_id;
    std::uint16_t record_id = 0;
    std::uint64_t payload_size = 0;
    std::string description;
};

struct LasGeoTiffKeyEntry {
    std::uint16_t key_id = 0;
    std::uint16_t tiff_tag_location = 0;
    std::uint16_t count = 0;
    std::uint16_t value_offset = 0;
};

struct LasGeoTiffKeys {
    bool present = false;
    bool valid = false;
    std::string warning;
    std::uint16_t key_directory_version = 0;
    std::uint16_t key_revision = 0;
    std::uint16_t minor_revision = 0;
    std::vector<LasGeoTiffKeyEntry> entries;
    std::vector<double> double_params;
    std::string ascii_params;
    std::optional<std::uint16_t> projected_cs_epsg;
    std::optional<std::uint16_t> geographic_type_epsg;
    std::optional<std::uint16_t> vertical_cs_epsg;
    std::optional<std::string> citation;
    std::optional<std::string> geographic_citation;
    std::optional<std::string> projected_citation;
    std::optional<std::string> vertical_citation;
};

struct LasWktMetadata {
    bool present = false;
    bool valid = false;
    std::string warning;
    std::string wkt;
    std::vector<std::uint32_t> authority_epsg_codes;
    std::optional<std::uint32_t> epsg_code;
};

struct LasExtraBytesDescriptor {
    std::uint8_t data_type_code = 0;
    LasExtraBytesType type = LasExtraBytesType::Unknown;
    std::uint16_t component_count = 0;
    std::uint16_t byte_size = 0;
    std::string name;
    std::string description;
    bool supported = false;
    bool no_data_present = false;
    std::array<double, 3> scale{};
    std::array<double, 3> offset{};
    std::array<double, 3> no_data{};
};

struct LasExtraBytesMetadata {
    bool present = false;
    bool valid = false;
    std::string warning;
    std::vector<LasExtraBytesDescriptor> descriptors;
    std::uint16_t total_extra_bytes = 0;
    std::uint16_t supported_extra_bytes = 0;
};

struct LasCrsMetadata {
    bool has_geotiff = false;
    bool has_wkt = false;
    std::string warning;
    std::optional<std::uint32_t> epsg_code;
    std::optional<std::uint32_t> projected_epsg_code;
    std::optional<std::uint32_t> geographic_epsg_code;
    std::optional<std::uint32_t> vertical_epsg_code;
    std::string citation;
    LasWktMetadata wkt_metadata;
    LasGeoTiffKeys geotiff_keys;
};

struct LasHeaderMetadata {
    std::uint16_t file_source_id = 0;
    std::uint16_t global_encoding = 0;
    std::string system_identifier;
    std::string generating_software;
    std::uint16_t creation_day_of_year = 0;
    std::uint16_t creation_year = 0;
    std::uint16_t header_size = kLas12HeaderSize;
    std::uint32_t point_data_offset = kLas12HeaderSize;
    std::uint32_t variable_length_record_count = 0;
    LasPointFormat point_data_format = LasPointFormat::Format0;
    std::uint16_t point_data_record_length = 20;
    std::uint32_t point_count = 0;
    std::uint64_t start_of_waveform_data_packet_record = 0;
    std::uint64_t start_of_first_extended_variable_length_record = 0;
    std::uint32_t number_of_extended_variable_length_records = 0;
    std::uint64_t extended_number_of_point_records = 0;
    std::array<std::uint64_t, 15> extended_number_of_points_by_return{};
    double scale_x = 1.0;
    double scale_y = 1.0;
    double scale_z = 1.0;
    double offset_x = 0.0;
    double offset_y = 0.0;
    double offset_z = 0.0;
    double min_x = 0.0;
    double min_y = 0.0;
    double min_z = 0.0;
    double max_x = 0.0;
    double max_y = 0.0;
    double max_z = 0.0;
};

struct LasFile {
    LasPublicHeader header;
    std::vector<LasVlr> vlrs;
    std::vector<LasEvlr> evlrs;
    std::vector<LasPoint> points;
};

using LasImportProgressCallback =
    std::function<void(std::uint64_t current, std::uint64_t total)>;

struct LasImportOptions {
    bool prefer_wkt_crs = true;
    bool include_extra_bytes = true;
    TilingMode tiling_mode = TilingMode::FixedGrid;
    LayoutProfile layout_profile = LayoutProfile::LocalOptimized;
    std::uint32_t tiles_per_axis = 1;
    std::uint64_t max_points_per_tile = 100'000;
    std::uint32_t max_octree_depth = 8;
    bool with_lod = false;
    bool with_integrity = false;
    CompressionCodec point_tile_attribute_compression =
        CompressionCodec::None;
    std::uint64_t chunk_size = 250'000;
    std::uint64_t max_memory_mb = 0;
    std::filesystem::path temp_dir;
    LasImportProgressCallback progress_callback;
    ImportCancellationCallback cancellation_requested;
};

struct LasExportOptions {
    bool write_wkt_vlr = true;
    bool write_extra_bytes = false;
    std::uint8_t version_minor = kSupportedLasVersionMinor;
};

struct LasImportReport {
    std::uint64_t input_point_count = 0;
    std::uint64_t output_point_count = 0;
    std::uint64_t estimated_import_memory_bytes = 0;
    std::uint64_t estimated_temp_storage_bytes = 0;
    std::uint64_t available_temp_storage_bytes = 0;
    std::uint64_t memory_guard_limit_bytes = 0;
    std::string memory_guard_source = "none";
    std::string streaming_status = "LAS chunked staged PointTiles";
    std::string tile_strategy = "sequential_chunks";
    std::uint64_t chunk_size = 0;
    std::uint64_t point_tile_chunk_count = 0;
    std::uint32_t spatial_grid_cells_per_axis = 0;
    std::uint64_t spatial_grid_nominal_cell_count = 0;
    std::uint64_t spatial_grid_non_empty_cells = 0;
    LasPointFormat point_format = LasPointFormat::Format0;
    std::string crs_source = "none";
    std::vector<std::string> imported_standard_attributes;
    std::vector<std::string> imported_extra_attributes;
    std::vector<std::string> skipped_attributes;
    std::vector<std::string> warnings;
};

struct LasExportReport {
    std::uint64_t input_point_count = 0;
    std::uint64_t output_point_count = 0;
    LasPointFormat point_format = LasPointFormat::Format0;
    std::string crs_source = "none";
    std::vector<std::string> exported_standard_attributes;
    std::vector<std::string> exported_extra_attributes;
    std::vector<std::string> skipped_attributes;
    std::vector<std::string> warnings;
};

std::uint8_t las_point_format_value(LasPointFormat format) noexcept;
bool las_point_format_is_supported(std::uint8_t format) noexcept;
std::uint16_t las_point_record_length(LasPointFormat format) noexcept;
std::string las_point_format_name(LasPointFormat format);
bool las_vlrs_contain_copc(const std::vector<LasVlr>& vlrs) noexcept;

LasGeoTiffKeys parse_las_geotiff_keys(const std::vector<LasVlr>& vlrs);
LasWktMetadata parse_las_wkt_metadata(const std::vector<LasVlr>& vlrs);
LasWktMetadata parse_las_wkt_metadata(const std::vector<LasVlr>& vlrs,
                                      const std::vector<LasEvlr>& evlrs);
LasExtraBytesMetadata parse_las_extra_bytes_metadata(
    const std::vector<LasVlr>& vlrs);
LasCrsMetadata extract_las_crs_metadata(const LasFile& las);
LasHeaderMetadata extract_las_header_metadata(const LasPublicHeader& header);
std::uint64_t estimate_las_import_memory_bytes(
    std::uint64_t point_count) noexcept;
std::uint64_t las_import_memory_limit_bytes(
    std::uint64_t max_memory_mb) noexcept;
std::string las_import_memory_guard_message(std::uint64_t estimate,
                                            std::uint64_t limit);

void validate_las_header(const LasPublicHeader& header,
                         std::uint64_t file_size = 0);
void validate_las_file(const LasFile& las);

LasPublicHeader read_las_header(std::istream& input,
                                std::uint64_t file_size = 0);
LasFile read_las_metadata(std::istream& input, std::uint64_t file_size = 0);
LasFile read_las_metadata_file(const std::filesystem::path& path);
std::vector<LasEvlrHeaderSummary> read_las_evlr_header_summaries_file(
    const std::filesystem::path& path,
    const LasPublicHeader& header);
LasFile read_las(std::istream& input, std::uint64_t file_size = 0);
LasFile read_las_file(const std::filesystem::path& path);

void write_las(std::ostream& output, const LasFile& las);
void write_las_file(const std::filesystem::path& path, const LasFile& las);
BuildPoint build_point_from_las_point(const LasPoint& las_point,
                                      const LasExtraBytesMetadata& extra_metadata,
                                      bool include_extra_bytes);

DatasetBuildResult import_las_file_to_opx(
    const std::filesystem::path& las_path,
    const std::filesystem::path& opx_path);
DatasetBuildResult import_las_file_to_opx(
    const std::filesystem::path& las_path,
    const std::filesystem::path& opx_path,
    const LasImportOptions& options);
DatasetBuildResult import_las_file_to_opx(
    const std::filesystem::path& las_path,
    const std::filesystem::path& opx_path,
    const LasImportOptions& options,
    LasImportReport* report);
DatasetBuildResult import_las_points_to_opx(
    const std::filesystem::path& source_path,
    const std::filesystem::path& opx_path,
    const LasFile& las_metadata,
    std::vector<BuildPoint>&& points,
    const LasImportOptions& options,
    LasImportReport* report = nullptr,
    const std::vector<LasEvlrHeaderSummary>& evlr_summaries = {});
void export_opx_file_to_las(const std::filesystem::path& opx_path,
                            const std::filesystem::path& las_path);
void export_opx_file_to_las(const std::filesystem::path& opx_path,
                            const std::filesystem::path& las_path,
                            const LasExportOptions& options);
void export_opx_file_to_las(const std::filesystem::path& opx_path,
                            const std::filesystem::path& las_path,
                            const LasExportOptions& options,
                            LasExportReport* report);

std::string las_import_report_to_json(const LasImportReport& report,
                                      bool pretty = true);
std::string las_export_report_to_json(const LasExportReport& report,
                                      bool pretty = true);
void write_las_import_report_file(const std::filesystem::path& path,
                                  const LasImportReport& report);
void write_las_export_report_file(const std::filesystem::path& path,
                                  const LasExportReport& report);

} // namespace opx
