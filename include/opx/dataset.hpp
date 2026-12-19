#pragma once

#include <opx/block_directory.hpp>
#include <opx/coordinate_model.hpp>
#include <opx/crs.hpp>
#include <opx/geodetic_metadata.hpp>
#include <opx/grid.hpp>
#include <opx/image.hpp>
#include <opx/integrity.hpp>
#include <opx/lod.hpp>
#include <opx/metadata.hpp>
#include <opx/point_batch.hpp>
#include <opx/point_tile.hpp>
#include <opx/sensor_observation.hpp>
#include <opx/spatial_index.hpp>
#include <opx/streaming.hpp>
#include <opx/superblock.hpp>
#include <opx/survey.hpp>
#include <opx/transform.hpp>
#include <opx/uncertainty.hpp>
#include <opx/vector_layer.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace opx {

using Superblock = OpxSuperblock;

class DatasetError final : public std::runtime_error {
public:
    explicit DatasetError(const std::string& message);
};

struct RawBlock {
    BlockDescriptor descriptor{};
    std::vector<std::uint8_t> payload;
};

struct DatasetRewriteOptions {
    bool validate_output = true;
};

class Dataset {
public:
    [[nodiscard]] const OpxSuperblock& superblock() const noexcept;
    [[nodiscard]] const RootDirectory& root_directory() const noexcept;
    [[nodiscard]] const std::optional<CrsBlock>& crs() const noexcept;
    [[nodiscard]] const std::optional<MetadataBlock>& metadata()
        const noexcept;
    [[nodiscard]] const std::optional<SpatialIndex>& spatial_index()
        const noexcept;

    [[nodiscard]] std::vector<ImageBlock> images() const;
    [[nodiscard]] std::vector<VectorLayerBlock> vector_layers() const;
    [[nodiscard]] std::vector<SurveyBlock> survey_blocks() const;
    [[nodiscard]] std::vector<GridBlock> grid_blocks() const;
    [[nodiscard]] std::vector<LodSummaryBlock> lod_summary_blocks() const;
    [[nodiscard]] std::vector<TransformBlock> transform_blocks() const;
    [[nodiscard]] std::vector<IntegrityBlock> integrity_blocks() const;
    [[nodiscard]] std::vector<GeodeticMetadataBlock>
    geodetic_metadata_blocks() const;
    [[nodiscard]] std::vector<QualityBlock> quality_blocks() const;
    [[nodiscard]] std::vector<SensorObservationBlock>
    sensor_observation_blocks() const;
    [[nodiscard]] std::vector<BlockDescriptor> point_tile_blocks() const;
    [[nodiscard]] std::vector<RawBlock> unknown_optional_blocks() const;
    [[nodiscard]] std::vector<SpatialNodeDescriptor> query_tiles(
        Box3i bounds) const;
    [[nodiscard]] std::vector<PointBatch> query_points(Box3i bounds) const;
    [[nodiscard]] std::vector<PointBatch> query_points(
        Box3i bounds,
        QueryOptions options) const;
    [[nodiscard]] std::uint64_t count_points(Box3i bounds) const;
    [[nodiscard]] std::uint64_t count_points(Box3i bounds,
                                             QueryOptions options) const;

    [[nodiscard]] PointTile read_point_tile(
        const SpatialNodeDescriptor& node) const;
    [[nodiscard]] PointTile read_point_tile_by_uuid(
        const std::array<std::uint8_t, 16>& uuid) const;

private:
    friend Dataset open_dataset(const std::filesystem::path& path);
    friend Dataset open_dataset(std::shared_ptr<RangeReader> reader);

    explicit Dataset(std::filesystem::path path);
    explicit Dataset(std::shared_ptr<RangeReader> reader);

    void add_point_tile_descriptor(const BlockDescriptor& descriptor);
    void add_unknown_optional_block(RawBlock block);
    [[nodiscard]] const BlockDescriptor* find_point_tile_by_uuid(
        const std::array<std::uint8_t, 16>& uuid) const noexcept;
    [[nodiscard]] const BlockDescriptor* find_point_tile_by_payload(
        std::uint64_t payload_offset,
        std::uint64_t payload_size) const noexcept;
    [[nodiscard]] const LodSummary* find_lod_summary(
        const std::array<std::uint8_t, 16>& uuid,
        std::uint32_t lod_level) const;
    [[nodiscard]] std::uint32_t choose_lod_level(
        const std::vector<SpatialNodeDescriptor>& nodes,
        const QueryOptions& options) const;
    void add_lod_summary_descriptor(const BlockDescriptor& descriptor);
    void ensure_lod_summary_blocks_loaded() const;

    std::filesystem::path path_;
    std::shared_ptr<RangeReader> reader_;
    OpxSuperblock superblock_{};
    RootDirectory root_directory_;
    std::optional<CrsBlock> crs_;
    std::optional<MetadataBlock> metadata_;
    std::optional<SpatialIndex> spatial_index_;
    std::vector<ImageBlock> images_;
    std::vector<VectorLayerBlock> vector_layers_;
    std::vector<SurveyBlock> survey_blocks_;
    std::vector<GridBlock> grid_blocks_;
    std::vector<BlockDescriptor> lod_summary_descriptors_;
    mutable std::vector<LodSummaryBlock> lod_summary_blocks_;
    mutable bool lod_summary_blocks_loaded_ = false;
    std::vector<TransformBlock> transform_blocks_;
    std::vector<IntegrityBlock> integrity_blocks_;
    std::vector<GeodeticMetadataBlock> geodetic_metadata_blocks_;
    std::vector<QualityBlock> quality_blocks_;
    std::vector<SensorObservationBlock> sensor_observation_blocks_;
    std::vector<BlockDescriptor> point_tile_blocks_;
    std::vector<RawBlock> unknown_optional_blocks_;
    std::map<std::array<std::uint8_t, 16>, std::size_t>
        point_tile_uuid_index_;
    std::map<std::pair<std::uint64_t, std::uint64_t>, std::size_t>
        point_tile_payload_index_;
};

[[nodiscard]] Dataset open_dataset(const std::filesystem::path& path);
[[nodiscard]] Dataset open_dataset(std::shared_ptr<RangeReader> reader);

void rewrite_dataset_preserving_unknown_blocks(
    const std::filesystem::path& input_path,
    const std::filesystem::path& output_path,
    const DatasetRewriteOptions& options = DatasetRewriteOptions{});

} // namespace opx
