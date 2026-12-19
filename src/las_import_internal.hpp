#pragma once

#include <opx/attribute_schema.hpp>
#include <opx/builder.hpp>
#include <opx/las.hpp>

#include <filesystem>
#include <memory>
#include <optional>
#include <vector>

namespace opx::detail {

struct LasSpatialStagingResult {
    std::vector<StagedPointTilePayload> staged_tiles;
    std::uint64_t point_count = 0;
    std::uint32_t cells_per_axis = 0;
    std::uint64_t nominal_cell_count = 0;
    std::uint64_t non_empty_cell_count = 0;
};

class LasSpatialTileStager {
public:
    LasSpatialTileStager(const std::filesystem::path& staging_directory,
                         const LasPublicHeader& header,
                         const LasExtraBytesMetadata& extra_metadata,
                         const LasImportOptions& options,
                         const AttributeSchema& schema);
    ~LasSpatialTileStager();

    LasSpatialTileStager(const LasSpatialTileStager&) = delete;
    LasSpatialTileStager& operator=(const LasSpatialTileStager&) = delete;

    void push(LasPoint point);
    void push_raw_record(const std::vector<std::uint8_t>& record);
    LasSpatialStagingResult finish();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

bool las_import_uses_spatial_staging(
    const LasImportOptions& options) noexcept;
void poll_las_import_cancellation(const LasImportOptions& options,
                                  std::uint64_t current = 0,
                                  bool force = false);
void notify_las_import_progress(const LasImportOptions& options,
                                std::uint64_t current,
                                std::uint64_t total);

AttributeSchema make_las_staging_attribute_schema(
    const LasPublicHeader& header,
    const LasExtraBytesMetadata& extra_metadata,
    bool include_extra_bytes);

StagedPointTilePayload write_las_staged_point_tile(
    const std::filesystem::path& path,
    const std::vector<BuildPoint>& points,
    const AttributeSchema& schema,
    CompressionCodec compression);

std::uint64_t estimate_las_staging_storage_bytes(
    const LasPublicHeader& header,
    std::uint64_t point_count) noexcept;

DatasetBuildResult import_las_staged_point_tiles_to_opx(
    const std::filesystem::path& source_path,
    const std::filesystem::path& opx_path,
    const LasFile& las_metadata,
    std::vector<StagedPointTilePayload>&& staged_tiles,
    const LasImportOptions& options,
    LasImportReport* report = nullptr,
    const std::vector<LasEvlrHeaderSummary>& evlr_summaries = {},
    const LasSpatialStagingResult& spatial_staging = {});

std::optional<std::string> las_temp_storage_guard_error(
    const std::filesystem::path& staging_directory,
    std::uint64_t required_bytes,
    std::uint64_t& available_bytes);

} // namespace opx::detail
