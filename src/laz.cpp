#include <opx/laz.hpp>

#include "las_import_internal.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#if OPX_ENABLE_LAZ && OPX_HAS_LASZIP
#if __has_include(<laszip/laszip_api.h>)
#include <laszip/laszip_api.h>
#elif __has_include(<laszip_api.h>)
#include <laszip_api.h>
#else
#error "OPX was configured with LASzip support, but laszip_api.h is missing"
#endif
#endif

namespace opx {

namespace {

#if OPX_ENABLE_LAZ && OPX_HAS_LASZIP

class LaszipHandle {
public:
    LaszipHandle() {
        if (laszip_create(&handle_) != 0 || handle_ == nullptr) {
            throw LasError("LASzip failed to create a reader handle.");
        }
    }

    ~LaszipHandle() {
        if (handle_ != nullptr) {
            (void)laszip_destroy(handle_);
        }
    }

    LaszipHandle(const LaszipHandle&) = delete;
    LaszipHandle& operator=(const LaszipHandle&) = delete;

    laszip_POINTER get() const noexcept {
        return handle_;
    }

    std::string error_message(const std::string& fallback) const {
        laszip_CHAR* message = nullptr;
        if (laszip_get_error(handle_, &message) == 0 && message != nullptr &&
            message[0] != '\0') {
            return std::string(message);
        }
        return fallback;
    }

private:
    laszip_POINTER handle_ = nullptr;
};

std::string fixed_string_from_laszip(const laszip_CHAR* bytes,
                                     std::size_t byte_count) {
    std::string value(bytes, bytes + byte_count);
    const std::size_t terminator = value.find('\0');
    if (terminator != std::string::npos) {
        value.resize(terminator);
    }
    while (!value.empty() && value.back() == ' ') {
        value.pop_back();
    }
    return value;
}

std::array<std::uint8_t, 16> project_id_from_header(
    const laszip_header_struct& header) {
    std::array<std::uint8_t, 16> id{};
    id[0] = static_cast<std::uint8_t>(header.project_ID_GUID_data_1 & 0xFFU);
    id[1] =
        static_cast<std::uint8_t>((header.project_ID_GUID_data_1 >> 8U) &
                                  0xFFU);
    id[2] =
        static_cast<std::uint8_t>((header.project_ID_GUID_data_1 >> 16U) &
                                  0xFFU);
    id[3] =
        static_cast<std::uint8_t>((header.project_ID_GUID_data_1 >> 24U) &
                                  0xFFU);
    id[4] = static_cast<std::uint8_t>(header.project_ID_GUID_data_2 & 0xFFU);
    id[5] =
        static_cast<std::uint8_t>((header.project_ID_GUID_data_2 >> 8U) &
                                  0xFFU);
    id[6] = static_cast<std::uint8_t>(header.project_ID_GUID_data_3 & 0xFFU);
    id[7] =
        static_cast<std::uint8_t>((header.project_ID_GUID_data_3 >> 8U) &
                                  0xFFU);
    for (std::size_t i = 0; i < 8; ++i) {
        id[8 + i] =
            static_cast<std::uint8_t>(header.project_ID_GUID_data_4[i]);
    }
    return id;
}

LasPointFormat point_format_from_laszip(std::uint8_t point_format) {
    const std::uint8_t format = static_cast<std::uint8_t>(point_format & 0x3FU);
    switch (format) {
    case 0:
        return LasPointFormat::Format0;
    case 1:
        return LasPointFormat::Format1;
    case 2:
        return LasPointFormat::Format2;
    case 3:
        return LasPointFormat::Format3;
    case 6:
        return LasPointFormat::Format6;
    case 7:
        return LasPointFormat::Format7;
    case 8:
        return LasPointFormat::Format8;
    case 9:
        return LasPointFormat::Format9;
    case 10:
        return LasPointFormat::Format10;
    default:
        throw LasError("Unsupported LAZ point data format: " +
                       std::to_string(format) + ".");
    }
}

LasPublicHeader header_from_laszip(const laszip_header_struct& header) {
    LasPublicHeader result;
    result.file_source_id = header.file_source_ID;
    result.global_encoding = header.global_encoding;
    result.project_id = project_id_from_header(header);
    result.version_major = header.version_major;
    result.version_minor = header.version_minor;
    result.system_identifier =
        fixed_string_from_laszip(header.system_identifier, 32);
    result.generating_software =
        fixed_string_from_laszip(header.generating_software, 32);
    result.file_creation_day_of_year = header.file_creation_day;
    result.file_creation_year = header.file_creation_year;
    result.header_size = header.header_size;
    result.point_data_offset = header.offset_to_point_data;
    result.variable_length_record_count =
        header.number_of_variable_length_records;
    result.point_data_format = point_format_from_laszip(header.point_data_format);
    result.point_data_record_length = header.point_data_record_length;
    result.point_count = header.number_of_point_records;
    for (std::size_t i = 0; i < result.points_by_return.size(); ++i) {
        result.points_by_return[i] = header.number_of_points_by_return[i];
    }
    result.scale_x = header.x_scale_factor;
    result.scale_y = header.y_scale_factor;
    result.scale_z = header.z_scale_factor;
    result.offset_x = header.x_offset;
    result.offset_y = header.y_offset;
    result.offset_z = header.z_offset;
    result.max_x = header.max_x;
    result.min_x = header.min_x;
    result.max_y = header.max_y;
    result.min_y = header.min_y;
    result.max_z = header.max_z;
    result.min_z = header.min_z;
    result.start_of_waveform_data_packet_record =
        header.start_of_waveform_data_packet_record;
    result.start_of_first_extended_variable_length_record =
        header.start_of_first_extended_variable_length_record;
    result.number_of_extended_variable_length_records =
        header.number_of_extended_variable_length_records;
    result.extended_number_of_point_records =
        header.extended_number_of_point_records;
    for (std::size_t i = 0;
         i < result.extended_number_of_points_by_return.size();
         ++i) {
        result.extended_number_of_points_by_return[i] =
            header.extended_number_of_points_by_return[i];
    }
    return result;
}

std::vector<LasVlr> vlrs_from_laszip(const laszip_header_struct& header) {
    std::vector<LasVlr> vlrs;
    if (header.vlrs == nullptr ||
        header.number_of_variable_length_records == 0) {
        return vlrs;
    }
    vlrs.reserve(header.number_of_variable_length_records);
    for (std::uint32_t i = 0; i < header.number_of_variable_length_records;
         ++i) {
        const laszip_vlr_struct& source = header.vlrs[i];
        LasVlr vlr;
        vlr.reserved = source.reserved;
        vlr.user_id = fixed_string_from_laszip(source.user_id, 16);
        vlr.record_id = source.record_id;
        vlr.description = fixed_string_from_laszip(source.description, 32);
        if (source.record_length_after_header > 0) {
            if (source.data == nullptr) {
                throw LasError("LASzip exposed a VLR with missing payload.");
            }
            vlr.payload.assign(source.data,
                               source.data +
                                   source.record_length_after_header);
        }
        vlrs.push_back(std::move(vlr));
    }
    return vlrs;
}

std::uint64_t point_count_from_header(const laszip_header_struct& header) {
    if (header.extended_number_of_point_records != 0) {
        return header.extended_number_of_point_records;
    }
    return header.number_of_point_records;
}

bool point_format_has_gps_time(LasPointFormat format) noexcept {
    return format == LasPointFormat::Format1 ||
           format == LasPointFormat::Format3;
}

bool point_format_has_rgb(LasPointFormat format) noexcept {
    return format == LasPointFormat::Format2 ||
           format == LasPointFormat::Format3;
}

LasPoint point_from_laszip(const laszip_point_struct& source,
                           LasPointFormat format) {
    LasPoint point;
    point.x = source.X;
    point.y = source.Y;
    point.z = source.Z;
    point.intensity = source.intensity;
    point.return_number = source.return_number;
    point.number_of_returns = source.number_of_returns;
    point.classification = source.classification;
    point.scan_angle_rank = source.scan_angle_rank;
    point.user_data = source.user_data;
    point.point_source_id = source.point_source_ID;
    if (point_format_has_gps_time(format)) {
        point.gps_time = source.gps_time;
    }
    if (point_format_has_rgb(format)) {
        point.rgb = std::array<std::uint16_t, 3>{
            source.rgb[0],
            source.rgb[1],
            source.rgb[2]};
    }
    if (source.num_extra_bytes > 0) {
        if (source.extra_bytes == nullptr) {
            throw LasError(
                "LASzip exposed extra point bytes with missing payload.");
        }
        point.extra_bytes.assign(
            source.extra_bytes,
            source.extra_bytes + static_cast<std::size_t>(
                                     source.num_extra_bytes));
    }
    return point;
}

std::string laszip_version_string() {
    laszip_U8 major = 0;
    laszip_U8 minor = 0;
    laszip_U16 revision = 0;
    laszip_U32 build = 0;
    if (laszip_get_version(&major, &minor, &revision, &build) != 0) {
        return {};
    }
    return std::to_string(major) + "." + std::to_string(minor) + "." +
           std::to_string(revision) + " build " + std::to_string(build);
}

class ScopedLazTileDirectory {
public:
    ScopedLazTileDirectory(const std::filesystem::path& output_path,
                           const std::filesystem::path& requested_temp_dir) {
        std::filesystem::path base = requested_temp_dir;
        if (base.empty()) {
            base = output_path.parent_path();
        }
        if (base.empty()) {
            base = std::filesystem::temp_directory_path();
        }
        std::filesystem::create_directories(base);
        const auto stamp =
            std::chrono::steady_clock::now().time_since_epoch().count();
        for (std::uint32_t attempt = 0; attempt < 1'000U; ++attempt) {
            const std::filesystem::path candidate =
                base / ("opx-laz-tiles-" + std::to_string(stamp) + "-" +
                        std::to_string(attempt));
            if (std::filesystem::create_directory(candidate)) {
                path_ = candidate;
                break;
            }
        }
        if (path_.empty()) {
            throw LasError("Failed to create a unique LAZ staging directory.");
        }
    }

    ~ScopedLazTileDirectory() {
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }

    ScopedLazTileDirectory(const ScopedLazTileDirectory&) = delete;
    ScopedLazTileDirectory& operator=(const ScopedLazTileDirectory&) = delete;

    [[nodiscard]] const std::filesystem::path& path() const noexcept {
        return path_;
    }

private:
    std::filesystem::path path_;
};

struct LazDecodedStagedTiles {
    LasFile las;
    std::vector<StagedPointTilePayload> staged_tiles;
    detail::LasSpatialStagingResult spatial_staging;
    std::uint64_t point_count = 0;
};

void apply_laz_memory_guard(std::uint64_t point_count,
                            const LasImportOptions& options,
                            LasImportReport& report) {
    if (options.chunk_size == 0) {
        throw LasError("LAZ import chunk size must be greater than zero.");
    }
    if (options.max_points_per_tile == 0) {
        throw LasError(
            "LAZ import max_points_per_tile must be greater than zero.");
    }
    report.input_point_count = point_count;
    report.chunk_size = options.chunk_size;
    const std::uint64_t working_point_count =
        std::min(point_count,
                 std::min(options.chunk_size, options.max_points_per_tile));
    report.estimated_import_memory_bytes =
        estimate_las_import_memory_bytes(working_point_count);
    if (options.max_memory_mb == 0) {
        return;
    }

    report.memory_guard_limit_bytes =
        las_import_memory_limit_bytes(options.max_memory_mb);
    report.memory_guard_source = "explicit";
    if (report.estimated_import_memory_bytes >
        report.memory_guard_limit_bytes) {
        throw LasError(las_import_memory_guard_message(
            report.estimated_import_memory_bytes,
            report.memory_guard_limit_bytes));
    }
}

LazDecodedStagedTiles read_laz_with_laszip_to_staged_tiles(
    const std::filesystem::path& laz_path,
    const std::filesystem::path& staging_directory,
    const LazImportOptions& options,
    LazImportReport& report) {
    LaszipHandle reader;
    bool reader_open = false;
    laszip_BOOL is_compressed = 0;
    const std::string path_string = laz_path.string();
    try {
        if (laszip_open_reader(reader.get(), path_string.c_str(),
                               &is_compressed) != 0) {
            throw LasError(
                reader.error_message("LASzip failed to open LAZ file."));
        }
        reader_open = true;
        if (is_compressed == 0) {
            report.warnings.push_back(
                "LASzip opened the input as uncompressed LAS; continuing "
                "through the LASzip adapter.");
        }

        laszip_header_struct* raw_header = nullptr;
        if (laszip_get_header_pointer(reader.get(), &raw_header) != 0 ||
            raw_header == nullptr) {
            throw LasError(reader.error_message(
                "LASzip failed to expose the LAZ header."));
        }

        LasPublicHeader header = header_from_laszip(*raw_header);
        std::vector<LasVlr> vlrs = vlrs_from_laszip(*raw_header);
        const std::uint8_t point_format =
            static_cast<std::uint8_t>(header.point_data_format);
        if (!las_point_format_is_supported(point_format) &&
            point_format >= 6U && point_format <= 10U &&
            las_vlrs_contain_copc(vlrs)) {
            throw LasError(
                "COPC LAZ is recognized, but COPC/LAS 1.4 point formats "
                "6-10 are not yet supported.");
        }
        validate_las_header(header);
        LazDecodedStagedTiles decoded;
        decoded.las.header = header;
        decoded.las.vlrs = std::move(vlrs);
        if (raw_header->number_of_extended_variable_length_records > 0) {
            report.warnings.push_back(
                "LASzip C API metadata does not expose EVLR payloads through "
                "this adapter; EVLR summaries are retained only where "
                "available in the header.");
        }

        laszip_point_struct* raw_point = nullptr;
        if (laszip_get_point_pointer(reader.get(), &raw_point) != 0 ||
            raw_point == nullptr) {
            throw LasError(reader.error_message(
                "LASzip failed to expose the point buffer."));
        }

        laszip_I64 api_point_count = 0;
        const std::uint64_t count =
            laszip_get_point_count(reader.get(), &api_point_count) == 0 &&
                    api_point_count > 0
                ? static_cast<std::uint64_t>(api_point_count)
                : point_count_from_header(*raw_header);
        decoded.point_count = count;
        report.point_count = count;
        report.las_report.point_format = decoded.las.header.point_data_format;
        report.las_report.streaming_status = "LAZ chunked staged PointTiles";
        apply_laz_memory_guard(count, options.las_options, report.las_report);
        if (count == 0) {
            throw LasError("Cannot import a LAZ file with zero points.");
        }
        const LasExtraBytesMetadata extra_metadata =
            parse_las_extra_bytes_metadata(decoded.las.vlrs);
        const AttributeSchema schema = detail::make_las_staging_attribute_schema(
            header,
            extra_metadata,
            options.las_options.include_extra_bytes);
        const std::uint64_t batch_limit_u64 =
            std::min(options.las_options.chunk_size,
                     options.las_options.max_points_per_tile);
        if (batch_limit_u64 > static_cast<std::uint64_t>(
                                  std::numeric_limits<std::size_t>::max())) {
            throw LasError("LAZ import chunk size is too large on this platform.");
        }
        const std::size_t batch_limit =
            static_cast<std::size_t>(batch_limit_u64);
        const bool spatially_stage =
            detail::las_import_uses_spatial_staging(options.las_options);
        report.las_report.tile_strategy = spatially_stage
            ? "external_spatial_grid"
            : "sequential_chunks";
        if (!spatially_stage) {
            const std::uint64_t expected_tiles =
                count / batch_limit_u64 +
                (count % batch_limit_u64 == 0 ? 0U : 1U);
            if (expected_tiles <= static_cast<std::uint64_t>(
                                      std::numeric_limits<std::size_t>::max())) {
                decoded.staged_tiles.reserve(
                    static_cast<std::size_t>(expected_tiles));
            }
        }
        report.las_report.estimated_temp_storage_bytes =
            detail::estimate_las_staging_storage_bytes(header, count);
        if (const std::optional<std::string> storage_error =
                detail::las_temp_storage_guard_error(
                    staging_directory,
                    report.las_report.estimated_temp_storage_bytes,
                    report.las_report.available_temp_storage_bytes)) {
            throw LasError(*storage_error);
        }
        std::vector<BuildPoint> batch;
        std::unique_ptr<detail::LasSpatialTileStager> spatial_stager;
        if (spatially_stage) {
            spatial_stager = std::make_unique<detail::LasSpatialTileStager>(
                staging_directory,
                header,
                extra_metadata,
                options.las_options,
                schema);
        } else {
            batch.reserve(batch_limit);
        }

        for (std::uint64_t i = 0; i < count; ++i) {
            detail::poll_las_import_cancellation(options.las_options, i);
            if (laszip_read_point(reader.get()) != 0) {
                throw LasError(reader.error_message(
                    "LASzip failed while decompressing point " +
                    std::to_string(i) + "."));
            }
            LasPoint point =
                point_from_laszip(*raw_point, header.point_data_format);
            if (spatially_stage) {
                spatial_stager->push(std::move(point));
            } else {
                batch.push_back(build_point_from_las_point(
                    point,
                    extra_metadata,
                    options.las_options.include_extra_bytes));
            }
            if (!spatially_stage && batch.size() == batch_limit) {
                const std::uint64_t tile_index =
                    decoded.staged_tiles.size() + 1U;
                decoded.staged_tiles.push_back(
                    detail::write_las_staged_point_tile(
                        staging_directory /
                            ("laz-point-tile-" +
                             std::to_string(tile_index) + ".opxtile"),
                        batch,
                        schema,
                        options.las_options.point_tile_attribute_compression));
                report.las_report.point_tile_chunk_count =
                    decoded.staged_tiles.size();
                batch.clear();
                detail::notify_las_import_progress(options.las_options,
                                                   i + 1U,
                                                   count);
            }
        }
        if (spatially_stage) {
            decoded.spatial_staging = spatial_stager->finish();
            decoded.staged_tiles =
                std::move(decoded.spatial_staging.staged_tiles);
            report.las_report.spatial_grid_cells_per_axis =
                decoded.spatial_staging.cells_per_axis;
            report.las_report.spatial_grid_nominal_cell_count =
                decoded.spatial_staging.nominal_cell_count;
            report.las_report.spatial_grid_non_empty_cells =
                decoded.spatial_staging.non_empty_cell_count;
            report.las_report.point_tile_chunk_count =
                decoded.staged_tiles.size();
        } else if (!batch.empty()) {
            const std::uint64_t tile_index =
                decoded.staged_tiles.size() + 1U;
            decoded.staged_tiles.push_back(
                detail::write_las_staged_point_tile(
                    staging_directory /
                        ("laz-point-tile-" + std::to_string(tile_index) +
                         ".opxtile"),
                    batch,
                    schema,
                    options.las_options.point_tile_attribute_compression));
            report.las_report.point_tile_chunk_count =
                decoded.staged_tiles.size();
            detail::notify_las_import_progress(options.las_options,
                                               count,
                                               count);
        }

        if (laszip_close_reader(reader.get()) != 0) {
            reader_open = false;
            throw LasError(reader.error_message(
                "LASzip failed to close the LAZ reader."));
        }
        reader_open = false;
        return decoded;
    } catch (...) {
        if (reader_open) {
            (void)laszip_close_reader(reader.get());
        }
        throw;
    }
}

#endif

} // namespace

bool laz_support_built() noexcept {
#if OPX_ENABLE_LAZ && OPX_HAS_LASZIP
    return true;
#else
    return false;
#endif
}

LazBackend laz_backend() noexcept {
#if OPX_ENABLE_LAZ && OPX_HAS_LASZIP
    return LazBackend::LASzip;
#else
    return LazBackend::None;
#endif
}

std::string laz_backend_name() {
#if OPX_ENABLE_LAZ && OPX_HAS_LASZIP
    return "LASzip";
#else
    return "none";
#endif
}

DatasetBuildResult import_laz_file_to_opx(
    const std::filesystem::path& laz_path,
    const std::filesystem::path& opx_path,
    const LazImportOptions& options,
    LazImportReport* report) {
    LazImportReport local_report;
    local_report.backend_name = laz_backend_name();
    detail::poll_las_import_cancellation(options.las_options, 0, true);

#if OPX_ENABLE_LAZ && OPX_HAS_LASZIP
    local_report.backend_version = laszip_version_string();
    try {
        ScopedLazTileDirectory staged_directory(
            opx_path, options.las_options.temp_dir);
        LazDecodedStagedTiles decoded =
            read_laz_with_laszip_to_staged_tiles(laz_path,
                                                 staged_directory.path(),
                                                 options,
                                                 local_report);
        local_report.point_count = decoded.point_count;
        const std::uint64_t available_temp_storage_bytes =
            local_report.las_report.available_temp_storage_bytes;
        DatasetBuildResult result =
            detail::import_las_staged_point_tiles_to_opx(
                laz_path,
                opx_path,
                decoded.las,
                std::move(decoded.staged_tiles),
                options.las_options,
                &local_report.las_report,
                {},
                decoded.spatial_staging);
        local_report.las_report.available_temp_storage_bytes =
            available_temp_storage_bytes;
        if (report != nullptr) {
            *report = std::move(local_report);
        }
        return result;
    } catch (...) {
        if (report != nullptr) {
            *report = local_report;
        }
        throw;
    }
#else
    (void)laz_path;
    (void)opx_path;
    (void)options;
    if (report != nullptr) {
        *report = local_report;
    }
    throw LasError("LAZ support is not built.");
#endif
}

} // namespace opx
