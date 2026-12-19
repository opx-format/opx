#pragma once

#include <opx/attribute_schema.hpp>
#include <opx/block_directory.hpp>
#include <opx/coordinate_model.hpp>
#include <opx/crs.hpp>
#include <opx/integrity.hpp>
#include <opx/import_control.hpp>
#include <opx/lod.hpp>
#include <opx/metadata.hpp>
#include <opx/point_tile.hpp>
#include <opx/spatial_index.hpp>
#include <opx/streaming.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace opx {

enum class TilingMode {
    FixedGrid,
    AdaptiveOctree
};

struct BuildPoint {
    std::int64_t x = 0;
    std::int64_t y = 0;
    std::int64_t z = 0;
    std::optional<std::uint8_t> classification;
    std::optional<std::uint16_t> intensity;
    std::optional<std::uint8_t> return_number;
    std::optional<std::uint8_t> number_of_returns;
    std::optional<std::int8_t> scan_angle_rank;
    std::optional<std::uint8_t> user_data;
    std::optional<std::uint16_t> point_source_id;
    std::optional<double> gps_time;
    std::optional<std::uint16_t> red;
    std::optional<std::uint16_t> green;
    std::optional<std::uint16_t> blue;
    std::vector<AttributeValueStream> custom_attributes;
};

struct BuildWorldPoint {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    std::optional<std::uint8_t> classification;
    std::optional<std::uint16_t> intensity;
    std::optional<std::uint8_t> return_number;
    std::optional<std::uint8_t> number_of_returns;
    std::optional<std::int8_t> scan_angle_rank;
    std::optional<std::uint8_t> user_data;
    std::optional<std::uint16_t> point_source_id;
    std::optional<double> gps_time;
    std::optional<std::uint16_t> red;
    std::optional<std::uint16_t> green;
    std::optional<std::uint16_t> blue;
    std::vector<AttributeValueStream> custom_attributes;
};

struct DatasetBuilderOptions {
    std::filesystem::path output_path;
    TilingMode tiling_mode = TilingMode::FixedGrid;
    LayoutProfile layout_profile = LayoutProfile::LocalOptimized;
    std::uint32_t tiles_per_axis = 1;
    std::uint64_t max_points_per_tile = 100'000;
    std::uint32_t max_octree_depth = 8;
    CrsBlock crs;
    MetadataBlock metadata;
    std::string metadata_json = "{ \"generator\": \"opx-dataset-builder\" }\n";
    bool with_lod = false;
    bool with_integrity = false;
    std::uint32_t max_lod_level = 2;
    CompressionCodec point_tile_attribute_compression =
        CompressionCodec::None;
    bool stage_point_tile_payloads = false;
    std::filesystem::path temp_dir;
    ImportCancellationCallback cancellation_requested;
};

struct DatasetBuildResult {
    std::uint64_t file_size = 0;
    std::uint64_t point_count = 0;
    RootDirectory root_directory;
    SpatialIndex spatial_index;
    LodSummaryBlock lod_summary;
    IntegrityBlock integrity;
    std::vector<BlockDescriptor> point_tile_descriptors;
};

// Describes a complete serialized PointTile payload staged by an out-of-core
// importer. DatasetBuilder consumes the payload file during write(), avoiding
// retention of the source BuildPoint records in memory. The payload is removed
// after it has been copied into the OPX container.
struct StagedPointTilePayload {
    std::filesystem::path path;
    std::uint64_t point_count = 0;
    IntVector3 bbox_min;
    IntVector3 bbox_max;
    std::uint32_t lod_level = 0;
};

class DatasetBuilder {
public:
    explicit DatasetBuilder(DatasetBuilderOptions options);

    void set_attribute_schema(AttributeSchema schema);
    void add_point(BuildPoint point);
    void add_points(const std::vector<BuildPoint>& points);
    void add_points(std::vector<BuildPoint>&& points);
    void add_world_point(const BuildWorldPoint& point);
    void add_world_points(const std::vector<BuildWorldPoint>& points);
    void add_staged_point_tile(StagedPointTilePayload payload);

    [[nodiscard]] const std::vector<BuildPoint>& points() const noexcept;
    [[nodiscard]] const DatasetBuilderOptions& options() const noexcept;

    DatasetBuildResult write() const;

private:
    DatasetBuilderOptions options_;
    std::optional<AttributeSchema> schema_;
    std::vector<BuildPoint> points_;
    std::vector<StagedPointTilePayload> staged_point_tiles_;
};

AttributeSchema make_attribute_schema_for_points(
    const std::vector<BuildPoint>& points,
    const std::optional<AttributeSchema>& requested_schema = std::nullopt);

PointTile make_point_tile_for_points(
    const std::vector<BuildPoint>& points,
    const AttributeSchema& schema,
    CompressionCodec attribute_compression = CompressionCodec::None);

} // namespace opx
