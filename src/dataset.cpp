#include <opx/dataset.hpp>

#include <opx/binary_io.hpp>
#include <opx/validation.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <fstream>
#include <ios>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <streambuf>
#include <string>
#include <utility>
#include <vector>

namespace opx {

namespace {

void throw_if_invalid(ValidationResult result) {
    if (!result.ok()) {
        throw OpxFormatError(std::move(result));
    }
}

std::array<std::uint8_t, 16> uuid_to_array(
    const std::uint8_t uuid[16]) noexcept {
    std::array<std::uint8_t, 16> result{};
    std::copy(uuid, uuid + result.size(), result.begin());
    return result;
}

bool uuid_is_zero(const std::array<std::uint8_t, 16>& uuid) noexcept {
    return std::all_of(uuid.begin(), uuid.end(), [](std::uint8_t value) {
        return value == 0;
    });
}

std::uint64_t align_up_to_8(std::uint64_t value) {
    if (value > std::numeric_limits<std::uint64_t>::max() - 7U) {
        throw std::overflow_error("OPX offset alignment overflows uint64.");
    }
    return ((value + 7U) / 8U) * static_cast<std::uint64_t>(8U);
}

void write_zero_padding_to(std::ostream& output,
                           std::uint64_t current_offset,
                           std::uint64_t target_offset) {
    if (target_offset < current_offset) {
        throw io::BinaryIoError("OPX rewrite block offsets are inconsistent.");
    }

    const std::array<char, 8> padding{};
    std::uint64_t remaining = target_offset - current_offset;
    while (remaining != 0) {
        const std::size_t chunk = static_cast<std::size_t>(
            std::min<std::uint64_t>(remaining, padding.size()));
        io::write_bytes(output, padding.data(), chunk);
        remaining -= chunk;
    }
}

std::vector<std::uint8_t> string_to_bytes(const std::string& bytes) {
    return std::vector<std::uint8_t>(bytes.begin(), bytes.end());
}

class MemoryInputBuffer final : public std::streambuf {
public:
    explicit MemoryInputBuffer(const std::vector<std::uint8_t>& bytes) {
        if (bytes.empty()) {
            setg(nullptr, nullptr, nullptr);
            return;
        }
        char* begin = const_cast<char*>(
            reinterpret_cast<const char*>(bytes.data()));
        setg(begin, begin, begin + bytes.size());
    }
};

class MemoryInputStream final : public std::istream {
public:
    explicit MemoryInputStream(const std::vector<std::uint8_t>& bytes)
        : std::istream(nullptr), buffer_(bytes) {
        rdbuf(&buffer_);
    }

private:
    MemoryInputBuffer buffer_;
};

std::uint32_t read_descriptor_count_from_header(
    const std::vector<std::uint8_t>& header_bytes) {
    MemoryInputStream input(header_bytes);
    std::array<char, 4> magic{};
    io::read_bytes(input, magic.data(), magic.size());
    (void)io::read_u16_le(input);
    (void)io::read_u16_le(input);
    return io::read_u32_le(input);
}

RootDirectory read_root_directory_from_reader(
    const std::shared_ptr<RangeReader>& reader,
    std::uint64_t directory_offset) {
    const std::vector<std::uint8_t> header =
        reader->read_range(directory_offset, kRootDirectoryHeaderSize);
    const std::uint32_t descriptor_count =
        read_descriptor_count_from_header(header);
    const std::uint64_t directory_size =
        root_directory_serialized_size(descriptor_count);
    const std::vector<std::uint8_t> bytes =
        reader->read_range(directory_offset, directory_size);
    MemoryInputStream input(bytes);
    return read_root_directory(input, reader->size(), directory_offset);
}

std::vector<std::uint8_t> read_range_payload(
    const std::shared_ptr<RangeReader>& reader,
    const BlockDescriptor& descriptor) {
    if (descriptor.payload_size == 0) {
        return {};
    }
    return reader->read_range(descriptor.payload_offset,
                              descriptor.payload_size);
}

CrsBlock read_crs_block_from_reader(
    const std::shared_ptr<RangeReader>& reader,
    const BlockDescriptor& descriptor) {
    const std::vector<std::uint8_t> bytes = read_range_payload(reader,
                                                               descriptor);
    MemoryInputStream input(bytes);
    return read_crs_block(input, descriptor.payload_size);
}

MetadataBlock read_metadata_block_from_reader(
    const std::shared_ptr<RangeReader>& reader,
    const BlockDescriptor& descriptor) {
    const std::vector<std::uint8_t> bytes = read_range_payload(reader,
                                                               descriptor);
    MemoryInputStream input(bytes);
    return read_metadata_block(input, descriptor.payload_size);
}

ImageBlock read_image_block_from_reader(
    const std::shared_ptr<RangeReader>& reader,
    const BlockDescriptor& descriptor) {
    const std::vector<std::uint8_t> bytes = read_range_payload(reader,
                                                               descriptor);
    MemoryInputStream input(bytes);
    return read_image_block(input, descriptor.payload_size);
}

VectorLayerBlock read_vector_layer_block_from_reader(
    const std::shared_ptr<RangeReader>& reader,
    const BlockDescriptor& descriptor) {
    const std::vector<std::uint8_t> bytes = read_range_payload(reader,
                                                               descriptor);
    MemoryInputStream input(bytes);
    return read_vector_layer_block(input, descriptor.payload_size);
}

SurveyBlock read_survey_block_from_reader(
    const std::shared_ptr<RangeReader>& reader,
    const BlockDescriptor& descriptor) {
    const std::vector<std::uint8_t> bytes = read_range_payload(reader,
                                                               descriptor);
    MemoryInputStream input(bytes);
    return read_survey_block(input, descriptor.payload_size);
}

GridBlock read_grid_block_from_reader(
    const std::shared_ptr<RangeReader>& reader,
    const BlockDescriptor& descriptor) {
    const std::vector<std::uint8_t> bytes = read_range_payload(reader,
                                                               descriptor);
    MemoryInputStream input(bytes);
    return read_grid_block(input, descriptor.payload_size);
}

LodSummaryBlock read_lod_summary_block_from_reader(
    const std::shared_ptr<RangeReader>& reader,
    const BlockDescriptor& descriptor) {
    const std::vector<std::uint8_t> bytes = read_range_payload(reader,
                                                               descriptor);
    MemoryInputStream input(bytes);
    return read_lod_summary_block(input, descriptor.payload_size);
}

TransformBlock read_transform_block_from_reader(
    const std::shared_ptr<RangeReader>& reader,
    const BlockDescriptor& descriptor) {
    const std::vector<std::uint8_t> bytes = read_range_payload(reader,
                                                               descriptor);
    MemoryInputStream input(bytes);
    return read_transform_block(input, descriptor.payload_size);
}

IntegrityBlock read_integrity_block_from_reader(
    const std::shared_ptr<RangeReader>& reader,
    const BlockDescriptor& descriptor) {
    const std::vector<std::uint8_t> bytes = read_range_payload(reader,
                                                               descriptor);
    MemoryInputStream input(bytes);
    return read_integrity_block(input, descriptor.payload_size);
}

GeodeticMetadataBlock read_geodetic_metadata_block_from_reader(
    const std::shared_ptr<RangeReader>& reader,
    const BlockDescriptor& descriptor) {
    const std::vector<std::uint8_t> bytes = read_range_payload(reader,
                                                               descriptor);
    MemoryInputStream input(bytes);
    return read_geodetic_metadata_block(input, descriptor.payload_size);
}

QualityBlock read_quality_block_from_reader(
    const std::shared_ptr<RangeReader>& reader,
    const BlockDescriptor& descriptor) {
    const std::vector<std::uint8_t> bytes = read_range_payload(reader,
                                                               descriptor);
    MemoryInputStream input(bytes);
    return read_quality_block(input, descriptor.payload_size);
}

SensorObservationBlock read_sensor_observation_block_from_reader(
    const std::shared_ptr<RangeReader>& reader,
    const BlockDescriptor& descriptor) {
    const std::vector<std::uint8_t> bytes = read_range_payload(reader,
                                                               descriptor);
    MemoryInputStream input(bytes);
    return read_sensor_observation_block(input, descriptor.payload_size);
}

SpatialIndex read_spatial_index_from_reader(
    const std::shared_ptr<RangeReader>& reader,
    const BlockDescriptor& descriptor) {
    const std::vector<std::uint8_t> bytes = read_range_payload(reader,
                                                               descriptor);
    MemoryInputStream input(bytes);
    return read_spatial_index(input, descriptor.payload_size);
}

PointTile read_point_tile_from_reader(
    const std::shared_ptr<RangeReader>& reader,
    const BlockDescriptor& descriptor) {
    const std::vector<std::uint8_t> bytes = read_range_payload(reader,
                                                               descriptor);
    MemoryInputStream input(bytes);
    return read_point_tile(input, descriptor.payload_size);
}

std::vector<std::uint8_t> serialize_crs_block_to_bytes(const CrsBlock& crs) {
    std::ostringstream output(std::ios::out | std::ios::binary);
    write_crs_block(output, crs);
    return string_to_bytes(output.str());
}

std::vector<std::uint8_t> serialize_metadata_block_to_bytes(
    const MetadataBlock& metadata) {
    std::ostringstream output(std::ios::out | std::ios::binary);
    write_metadata_block(output, metadata);
    return string_to_bytes(output.str());
}

std::vector<std::uint8_t> serialize_image_block_to_bytes(
    const ImageBlock& image) {
    std::ostringstream output(std::ios::out | std::ios::binary);
    write_image_block(output, image);
    return string_to_bytes(output.str());
}

std::vector<std::uint8_t> serialize_vector_layer_block_to_bytes(
    const VectorLayerBlock& layer) {
    std::ostringstream output(std::ios::out | std::ios::binary);
    write_vector_layer_block(output, layer);
    return string_to_bytes(output.str());
}

std::vector<std::uint8_t> serialize_survey_block_to_bytes(
    const SurveyBlock& survey) {
    std::ostringstream output(std::ios::out | std::ios::binary);
    write_survey_block(output, survey);
    return string_to_bytes(output.str());
}

std::vector<std::uint8_t> serialize_grid_block_to_bytes(
    const GridBlock& block) {
    std::ostringstream output(std::ios::out | std::ios::binary);
    write_grid_block(output, block);
    return string_to_bytes(output.str());
}

std::vector<std::uint8_t> serialize_lod_summary_block_to_bytes(
    const LodSummaryBlock& block) {
    std::ostringstream output(std::ios::out | std::ios::binary);
    write_lod_summary_block(output, block);
    return string_to_bytes(output.str());
}

std::vector<std::uint8_t> serialize_transform_block_to_bytes(
    const TransformBlock& block) {
    std::ostringstream output(std::ios::out | std::ios::binary);
    write_transform_block(output, block);
    return string_to_bytes(output.str());
}

std::vector<std::uint8_t> serialize_integrity_block_to_bytes(
    const IntegrityBlock& block) {
    std::ostringstream output(std::ios::out | std::ios::binary);
    write_integrity_block(output, block);
    return string_to_bytes(output.str());
}

std::vector<std::uint8_t> serialize_geodetic_metadata_block_to_bytes(
    const GeodeticMetadataBlock& block) {
    std::ostringstream output(std::ios::out | std::ios::binary);
    write_geodetic_metadata_block(output, block);
    return string_to_bytes(output.str());
}

std::vector<std::uint8_t> serialize_quality_block_to_bytes(
    const QualityBlock& block) {
    std::ostringstream output(std::ios::out | std::ios::binary);
    write_quality_block(output, block);
    return string_to_bytes(output.str());
}

std::vector<std::uint8_t> serialize_sensor_observation_block_to_bytes(
    const SensorObservationBlock& block) {
    std::ostringstream output(std::ios::out | std::ios::binary);
    write_sensor_observation_block(output, block);
    return string_to_bytes(output.str());
}

std::vector<std::uint8_t> serialize_spatial_index_to_bytes(
    const SpatialIndex& index) {
    std::ostringstream output(std::ios::out | std::ios::binary);
    write_spatial_index(output, index);
    return string_to_bytes(output.str());
}

std::vector<std::uint8_t> serialize_point_tile_to_bytes(
    const PointTile& tile) {
    std::ostringstream output(std::ios::out | std::ios::binary);
    write_point_tile(output, tile);
    return string_to_bytes(output.str());
}

std::vector<std::uint8_t> read_raw_payload(
    const std::filesystem::path& path,
    const BlockDescriptor& descriptor) {
    if (descriptor.payload_size == 0) {
        return {};
    }
    if (descriptor.payload_size >
        static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max())) {
        throw DatasetError("Raw block payload is too large for this platform.");
    }
    if (descriptor.payload_offset >
        static_cast<std::uint64_t>(std::numeric_limits<std::streamoff>::max())) {
        throw io::BinaryIoError("Raw block payload offset is too large to "
                                "seek.");
    }

    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw io::BinaryIoError("Failed to open OPX file for raw block read.");
    }

    input.seekg(static_cast<std::streamoff>(descriptor.payload_offset));
    if (!input) {
        throw io::BinaryIoError("Failed to seek to raw block payload.");
    }

    std::vector<std::uint8_t> payload(
        static_cast<std::size_t>(descriptor.payload_size));
    io::read_bytes(input, payload.data(), payload.size());
    return payload;
}

bool is_raw_passthrough_known_block(std::uint32_t block_type) noexcept {
    return block_type == block_type_value(BlockType::SceneGraph) ||
           block_type == block_type_value(BlockType::Extension) ||
           block_type == block_type_value(BlockType::Superblock);
}

enum class RewritePayloadKind {
    Raw,
    Crs,
    Metadata,
    Image,
    VectorLayer,
    Survey,
    Grid,
    LodSummary,
    Transform,
    Integrity,
    GeodeticMetadata,
    Quality,
    SensorObservation,
    SpatialIndex,
    PointTile
};

struct RewriteBlock {
    BlockDescriptor original_descriptor{};
    BlockDescriptor descriptor{};
    RewritePayloadKind kind = RewritePayloadKind::Raw;
    std::vector<std::uint8_t> raw_payload;
    std::optional<CrsBlock> crs;
    std::optional<MetadataBlock> metadata;
    std::optional<ImageBlock> image;
    std::optional<VectorLayerBlock> vector_layer;
    std::optional<SurveyBlock> survey;
    std::optional<GridBlock> grid;
    std::optional<LodSummaryBlock> lod_summary;
    std::optional<TransformBlock> transform;
    std::optional<IntegrityBlock> integrity;
    std::optional<GeodeticMetadataBlock> geodetic_metadata;
    std::optional<QualityBlock> quality;
    std::optional<SensorObservationBlock> sensor_observation;
    std::optional<SpatialIndex> spatial_index;
    std::optional<PointTile> point_tile;
};

std::uint64_t payload_size_for_rewrite_block(const RewriteBlock& block) {
    switch (block.kind) {
    case RewritePayloadKind::Raw:
        return static_cast<std::uint64_t>(block.raw_payload.size());
    case RewritePayloadKind::Crs:
        return crs_block_serialized_size(block.crs.value());
    case RewritePayloadKind::Metadata:
        return metadata_block_serialized_size(block.metadata.value());
    case RewritePayloadKind::Image:
        return image_block_serialized_size(block.image.value());
    case RewritePayloadKind::VectorLayer:
        return vector_layer_block_serialized_size(
            block.vector_layer.value());
    case RewritePayloadKind::Survey:
        return survey_block_serialized_size(block.survey.value());
    case RewritePayloadKind::Grid:
        return grid_block_serialized_size(block.grid.value());
    case RewritePayloadKind::LodSummary:
        return lod_summary_block_serialized_size(block.lod_summary.value());
    case RewritePayloadKind::Transform:
        return transform_block_serialized_size(block.transform.value());
    case RewritePayloadKind::Integrity:
        return integrity_block_serialized_size(block.integrity.value());
    case RewritePayloadKind::GeodeticMetadata:
        return geodetic_metadata_block_serialized_size(
            block.geodetic_metadata.value());
    case RewritePayloadKind::Quality:
        return quality_block_serialized_size(block.quality.value());
    case RewritePayloadKind::SensorObservation:
        return sensor_observation_block_serialized_size(
            block.sensor_observation.value());
    case RewritePayloadKind::SpatialIndex:
        return spatial_index_serialized_size(block.spatial_index.value());
    case RewritePayloadKind::PointTile:
        return point_tile_serialized_size(block.point_tile.value());
    }
    throw DatasetError("Unknown rewrite block kind.");
}

std::vector<std::uint8_t> serialize_rewrite_block_payload(
    const RewriteBlock& block) {
    switch (block.kind) {
    case RewritePayloadKind::Raw:
        return block.raw_payload;
    case RewritePayloadKind::Crs:
        return serialize_crs_block_to_bytes(block.crs.value());
    case RewritePayloadKind::Metadata:
        return serialize_metadata_block_to_bytes(block.metadata.value());
    case RewritePayloadKind::Image:
        return serialize_image_block_to_bytes(block.image.value());
    case RewritePayloadKind::VectorLayer:
        return serialize_vector_layer_block_to_bytes(
            block.vector_layer.value());
    case RewritePayloadKind::Survey:
        return serialize_survey_block_to_bytes(block.survey.value());
    case RewritePayloadKind::Grid:
        return serialize_grid_block_to_bytes(block.grid.value());
    case RewritePayloadKind::LodSummary:
        return serialize_lod_summary_block_to_bytes(
            block.lod_summary.value());
    case RewritePayloadKind::Transform:
        return serialize_transform_block_to_bytes(block.transform.value());
    case RewritePayloadKind::Integrity:
        return serialize_integrity_block_to_bytes(block.integrity.value());
    case RewritePayloadKind::GeodeticMetadata:
        return serialize_geodetic_metadata_block_to_bytes(
            block.geodetic_metadata.value());
    case RewritePayloadKind::Quality:
        return serialize_quality_block_to_bytes(block.quality.value());
    case RewritePayloadKind::SensorObservation:
        return serialize_sensor_observation_block_to_bytes(
            block.sensor_observation.value());
    case RewritePayloadKind::SpatialIndex:
        return serialize_spatial_index_to_bytes(block.spatial_index.value());
    case RewritePayloadKind::PointTile:
        return serialize_point_tile_to_bytes(block.point_tile.value());
    }
    throw DatasetError("Unknown rewrite block kind.");
}

void update_superblock_offsets_from_directory(OpxSuperblock& superblock,
                                              const RootDirectory& directory) {
    superblock.spatial_index_offset = 0;
    superblock.metadata_offset = 0;
    for (const BlockDescriptor& descriptor : directory.descriptors) {
        if (descriptor.block_type == block_type_value(BlockType::SpatialIndex) &&
            superblock.spatial_index_offset == 0) {
            superblock.spatial_index_offset = descriptor.payload_offset;
        }
        if (descriptor.block_type == block_type_value(BlockType::Metadata) &&
            superblock.metadata_offset == 0) {
            superblock.metadata_offset = descriptor.payload_offset;
        }
    }
}

void update_spatial_index_point_tile_references(
    SpatialIndex& index,
    const std::map<std::array<std::uint8_t, 16>, BlockDescriptor>&
        descriptors_by_uuid,
    const std::map<std::pair<std::uint64_t, std::uint64_t>, BlockDescriptor>&
        descriptors_by_old_payload) {
    for (SpatialNodeDescriptor& node : index.nodes) {
        const std::array<std::uint8_t, 16> uuid =
            uuid_to_array(node.point_tile_block_uuid);
        const BlockDescriptor* descriptor = nullptr;
        if (!uuid_is_zero(uuid)) {
            const auto found = descriptors_by_uuid.find(uuid);
            if (found != descriptors_by_uuid.end()) {
                descriptor = &found->second;
            }
        }
        if (descriptor == nullptr && node.point_tile_payload_size != 0) {
            const auto found = descriptors_by_old_payload.find(
                std::make_pair(node.point_tile_payload_offset,
                               node.point_tile_payload_size));
            if (found != descriptors_by_old_payload.end()) {
                descriptor = &found->second;
            }
        }

        if (descriptor != nullptr) {
            node.point_tile_payload_offset = descriptor->payload_offset;
            node.point_tile_payload_size = descriptor->payload_size;
        }
    }
}

void validate_rewritten_dataset(const std::filesystem::path& path) {
    const Dataset dataset = open_dataset(path);
    for (const BlockDescriptor& descriptor : dataset.point_tile_blocks()) {
        (void)dataset.read_point_tile_by_uuid(uuid_to_array(descriptor.uuid));
    }
}

} // namespace

DatasetError::DatasetError(const std::string& message)
    : std::runtime_error(message) {}

Dataset::Dataset(std::filesystem::path path) : path_(std::move(path)) {}

Dataset::Dataset(std::shared_ptr<RangeReader> reader)
    : reader_(std::move(reader)) {}

const OpxSuperblock& Dataset::superblock() const noexcept {
    return superblock_;
}

const RootDirectory& Dataset::root_directory() const noexcept {
    return root_directory_;
}

const std::optional<CrsBlock>& Dataset::crs() const noexcept {
    return crs_;
}

const std::optional<MetadataBlock>& Dataset::metadata() const noexcept {
    return metadata_;
}

const std::optional<SpatialIndex>& Dataset::spatial_index() const noexcept {
    return spatial_index_;
}

std::vector<ImageBlock> Dataset::images() const {
    return images_;
}

std::vector<VectorLayerBlock> Dataset::vector_layers() const {
    return vector_layers_;
}

std::vector<SurveyBlock> Dataset::survey_blocks() const {
    return survey_blocks_;
}

std::vector<GridBlock> Dataset::grid_blocks() const {
    return grid_blocks_;
}

std::vector<LodSummaryBlock> Dataset::lod_summary_blocks() const {
    ensure_lod_summary_blocks_loaded();
    return lod_summary_blocks_;
}

std::vector<TransformBlock> Dataset::transform_blocks() const {
    return transform_blocks_;
}

std::vector<IntegrityBlock> Dataset::integrity_blocks() const {
    return integrity_blocks_;
}

std::vector<GeodeticMetadataBlock> Dataset::geodetic_metadata_blocks() const {
    return geodetic_metadata_blocks_;
}

std::vector<QualityBlock> Dataset::quality_blocks() const {
    return quality_blocks_;
}

std::vector<SensorObservationBlock> Dataset::sensor_observation_blocks()
    const {
    return sensor_observation_blocks_;
}

std::vector<BlockDescriptor> Dataset::point_tile_blocks() const {
    return point_tile_blocks_;
}

std::vector<RawBlock> Dataset::unknown_optional_blocks() const {
    return unknown_optional_blocks_;
}

std::vector<SpatialNodeDescriptor> Dataset::query_tiles(Box3i bounds) const {
    if (!spatial_index_) {
        throw DatasetError("Dataset has no SpatialIndex block.");
    }
    if (!bbox_is_valid(bounds.min, bounds.max)) {
        throw std::invalid_argument(
            "Dataset query bounds must have min <= max on every axis.");
    }

    const std::vector<const SpatialNodeDescriptor*> hits =
        spatial_index_->query_box(bounds.min, bounds.max);
    std::vector<SpatialNodeDescriptor> nodes;
    nodes.reserve(hits.size());
    for (const SpatialNodeDescriptor* node : hits) {
        nodes.push_back(*node);
    }
    return nodes;
}

std::vector<PointBatch> Dataset::query_points(Box3i bounds) const {
    return query_points(bounds, QueryOptions{});
}

std::uint32_t Dataset::choose_lod_level(
    const std::vector<SpatialNodeDescriptor>& nodes,
    const QueryOptions& options) const {
    if (options.lod_mode == LodMode::FullResolution) {
        return 0;
    }
    if (options.lod_mode == LodMode::Coarse) {
        return options.requested_lod_level == 0
            ? 1U
            : options.requested_lod_level;
    }

    std::vector<std::uint32_t> levels;
    ensure_lod_summary_blocks_loaded();
    for (const SpatialNodeDescriptor& node : nodes) {
        const std::array<std::uint8_t, 16> uuid =
            uuid_to_array(node.point_tile_block_uuid);
        for (const LodSummaryBlock& block : lod_summary_blocks_) {
            for (const LodSummary& summary : block.summaries) {
                if (summary.point_tile_uuid == uuid &&
                    std::find(levels.begin(), levels.end(),
                              summary.lod_level) == levels.end()) {
                    levels.push_back(summary.lod_level);
                }
            }
        }
    }
    if (levels.empty()) {
        return 0;
    }
    std::sort(levels.begin(), levels.end(), std::greater<>());

    const std::uint64_t max_points = options.max_points;
    for (const std::uint32_t level : levels) {
        std::uint64_t total = 0;
        for (const SpatialNodeDescriptor& node : nodes) {
            const std::array<std::uint8_t, 16> uuid =
                uuid_to_array(node.point_tile_block_uuid);
            const LodSummary* summary = nullptr;
            for (const LodSummaryBlock& block : lod_summary_blocks_) {
                for (const LodSummary& candidate : block.summaries) {
                    if (candidate.point_tile_uuid == uuid &&
                        candidate.lod_level == level) {
                        summary = &candidate;
                        break;
                    }
                }
                if (summary != nullptr) {
                    break;
                }
            }
            const std::uint64_t count = summary == nullptr
                ? node.point_count
                : summary->sample_point_count;
            if (count > std::numeric_limits<std::uint64_t>::max() - total) {
                total = std::numeric_limits<std::uint64_t>::max();
                break;
            }
            total += count;
        }
        if (max_points == 0 || total <= max_points) {
            return level;
        }
    }
    return levels.front();
}

std::vector<PointBatch> Dataset::query_points(Box3i bounds,
                                              QueryOptions options) const {
    const std::vector<SpatialNodeDescriptor> nodes = query_tiles(bounds);
    std::vector<PointBatch> batches;
    batches.reserve(nodes.size());
    const std::uint32_t lod_level =
        choose_lod_level(nodes, options);

    for (const SpatialNodeDescriptor& node : nodes) {
        const PointTile tile = read_point_tile(node);
        const LodSummary* summary = lod_level == 0
            ? nullptr
            : find_lod_summary(uuid_to_array(node.point_tile_block_uuid),
                               lod_level);
        PointBatch batch = summary == nullptr
            ? (options.exact_filter ? make_point_batch(tile, bounds)
                                    : make_point_batch(tile))
            : make_point_batch(tile,
                               bounds,
                               summary->sample_indices,
                               options.exact_filter);
        if (!batch.empty()) {
            batches.push_back(std::move(batch));
        }
    }

    return batches;
}

std::uint64_t Dataset::count_points(Box3i bounds) const {
    return count_points(bounds, QueryOptions{});
}

std::uint64_t Dataset::count_points(Box3i bounds,
                                    QueryOptions options) const {
    const std::vector<PointBatch> batches = query_points(bounds, options);
    std::uint64_t total = 0;
    for (const PointBatch& batch : batches) {
        if (batch.size() >
            std::numeric_limits<std::uint64_t>::max() - total) {
            throw std::overflow_error("Dataset point count overflowed.");
        }
        total += static_cast<std::uint64_t>(batch.size());
    }
    return total;
}

PointTile Dataset::read_point_tile(
    const SpatialNodeDescriptor& node) const {
    const std::array<std::uint8_t, 16> uuid =
        uuid_to_array(node.point_tile_block_uuid);

    const BlockDescriptor* descriptor = nullptr;
    if (!uuid_is_zero(uuid)) {
        descriptor = find_point_tile_by_uuid(uuid);
    }
    if (descriptor == nullptr && node.point_tile_payload_size != 0) {
        descriptor = find_point_tile_by_payload(
            node.point_tile_payload_offset, node.point_tile_payload_size);
    }
    if (descriptor == nullptr) {
        throw DatasetError("SpatialNodeDescriptor does not reference a known "
                           "PointTile block.");
    }

    if (!reader_) {
        throw DatasetError("Dataset has no RangeReader.");
    }
    return read_point_tile_from_reader(reader_, *descriptor);
}

PointTile Dataset::read_point_tile_by_uuid(
    const std::array<std::uint8_t, 16>& uuid) const {
    const BlockDescriptor* descriptor = find_point_tile_by_uuid(uuid);
    if (descriptor == nullptr) {
        throw DatasetError("PointTile UUID was not found in the dataset.");
    }

    if (!reader_) {
        throw DatasetError("Dataset has no RangeReader.");
    }
    return read_point_tile_from_reader(reader_, *descriptor);
}

void Dataset::add_point_tile_descriptor(const BlockDescriptor& descriptor) {
    const std::size_t index = point_tile_blocks_.size();
    point_tile_blocks_.push_back(descriptor);

    point_tile_uuid_index_.emplace(uuid_to_array(descriptor.uuid), index);
    point_tile_payload_index_.emplace(
        std::make_pair(descriptor.payload_offset, descriptor.payload_size),
        index);
}

void Dataset::add_unknown_optional_block(RawBlock block) {
    unknown_optional_blocks_.push_back(std::move(block));
}

void Dataset::add_lod_summary_descriptor(const BlockDescriptor& descriptor) {
    lod_summary_descriptors_.push_back(descriptor);
    lod_summary_blocks_.clear();
    lod_summary_blocks_loaded_ = false;
}

const BlockDescriptor* Dataset::find_point_tile_by_uuid(
    const std::array<std::uint8_t, 16>& uuid) const noexcept {
    const auto found = point_tile_uuid_index_.find(uuid);
    if (found == point_tile_uuid_index_.end() ||
        found->second >= point_tile_blocks_.size()) {
        return nullptr;
    }
    return &point_tile_blocks_[found->second];
}

const BlockDescriptor* Dataset::find_point_tile_by_payload(
    std::uint64_t payload_offset,
    std::uint64_t payload_size) const noexcept {
    const auto found = point_tile_payload_index_.find(
        std::make_pair(payload_offset, payload_size));
    if (found == point_tile_payload_index_.end() ||
        found->second >= point_tile_blocks_.size()) {
        return nullptr;
    }
    return &point_tile_blocks_[found->second];
}

const LodSummary* Dataset::find_lod_summary(
    const std::array<std::uint8_t, 16>& uuid,
    std::uint32_t lod_level) const {
    ensure_lod_summary_blocks_loaded();
    const LodSummary* best = nullptr;
    for (const LodSummaryBlock& block : lod_summary_blocks_) {
        for (const LodSummary& summary : block.summaries) {
            if (summary.point_tile_uuid == uuid &&
                summary.lod_level <= lod_level &&
                (best == nullptr ||
                 summary.lod_level > best->lod_level)) {
                best = &summary;
            }
        }
    }
    return best;
}

void Dataset::ensure_lod_summary_blocks_loaded() const {
    if (lod_summary_blocks_loaded_) {
        return;
    }
    if (!reader_) {
        throw DatasetError("Dataset has no RangeReader.");
    }

    std::vector<LodSummaryBlock> loaded;
    loaded.reserve(lod_summary_descriptors_.size());
    ValidationResult result;
    for (const BlockDescriptor& descriptor : lod_summary_descriptors_) {
        LodSummaryBlock block =
            read_lod_summary_block_from_reader(reader_, descriptor);
        result.merge(validate_lod_summary_block(block, &root_directory_));
        loaded.push_back(std::move(block));
    }
    throw_if_invalid(std::move(result));

    lod_summary_blocks_ = std::move(loaded);
    lod_summary_blocks_loaded_ = true;
}

Dataset open_dataset(const std::filesystem::path& path) {
    auto reader = std::make_shared<FileRangeReader>(path);
    Dataset dataset = open_dataset(reader);
    dataset.path_ = path;
    return dataset;
}

Dataset open_dataset(std::shared_ptr<RangeReader> reader) {
    if (!reader) {
        throw std::invalid_argument("RangeReader must not be null.");
    }

    Dataset dataset(reader);
    const std::vector<std::uint8_t> superblock_bytes =
        reader->read_range(0, kSuperblockSerializedSize);
    MemoryInputStream superblock_input(superblock_bytes);
    dataset.superblock_ = read_superblock(superblock_input, reader->size());

    if (dataset.superblock_.root_directory_offset == 0) {
        throw DatasetError("Dataset has no RootDirectory block.");
    }

    dataset.root_directory_ = read_root_directory_from_reader(
        reader, dataset.superblock_.root_directory_offset);

    const std::uint64_t actual_file_size = reader->size();

    ValidationResult result;
    result.merge(validate_superblock(dataset.superblock_, actual_file_size));
    result.merge(validate_root_directory(
        dataset.root_directory_,
        dataset.superblock_,
        dataset.superblock_.root_directory_offset));
    throw_if_invalid(std::move(result));

    for (const BlockDescriptor& descriptor :
         dataset.root_directory_.descriptors) {
        if (descriptor.block_type == block_type_value(BlockType::Crs) &&
            !dataset.crs_) {
            dataset.crs_ = read_crs_block_from_reader(reader, descriptor);
        } else if (descriptor.block_type ==
                       block_type_value(BlockType::Metadata) &&
                   !dataset.metadata_) {
            dataset.metadata_ = read_metadata_block_from_reader(reader,
                                                                descriptor);
        } else if (descriptor.block_type ==
                   block_type_value(BlockType::Image)) {
            dataset.images_.push_back(read_image_block_from_reader(reader,
                                                                   descriptor));
        } else if (descriptor.block_type ==
                   block_type_value(BlockType::VectorLayer)) {
            dataset.vector_layers_.push_back(
                read_vector_layer_block_from_reader(reader, descriptor));
        } else if (descriptor.block_type ==
                   block_type_value(BlockType::ControlPoints)) {
            dataset.survey_blocks_.push_back(
                read_survey_block_from_reader(reader, descriptor));
        } else if (descriptor.block_type ==
                   block_type_value(BlockType::Grid)) {
            dataset.grid_blocks_.push_back(
                read_grid_block_from_reader(reader, descriptor));
        } else if (descriptor.block_type ==
                   block_type_value(BlockType::LodSummary)) {
            dataset.add_lod_summary_descriptor(descriptor);
        } else if (descriptor.block_type ==
                   block_type_value(BlockType::Transform)) {
            dataset.transform_blocks_.push_back(
                read_transform_block_from_reader(reader, descriptor));
        } else if (descriptor.block_type ==
                   block_type_value(BlockType::Integrity)) {
            dataset.integrity_blocks_.push_back(
                read_integrity_block_from_reader(reader, descriptor));
        } else if (descriptor.block_type ==
                   block_type_value(BlockType::GeodeticMetadata)) {
            dataset.geodetic_metadata_blocks_.push_back(
                read_geodetic_metadata_block_from_reader(reader,
                                                         descriptor));
        } else if (descriptor.block_type ==
                   block_type_value(BlockType::Quality)) {
            dataset.quality_blocks_.push_back(
                read_quality_block_from_reader(reader, descriptor));
        } else if (descriptor.block_type ==
                   block_type_value(BlockType::SensorObservation)) {
            dataset.sensor_observation_blocks_.push_back(
                read_sensor_observation_block_from_reader(reader,
                                                          descriptor));
        } else if (descriptor.block_type ==
                       block_type_value(BlockType::SpatialIndex) &&
                   !dataset.spatial_index_) {
            dataset.spatial_index_ =
                read_spatial_index_from_reader(reader, descriptor);
        } else if (descriptor.block_type ==
                   block_type_value(BlockType::PointTile)) {
            dataset.add_point_tile_descriptor(descriptor);
        } else if (!is_known_block_type(descriptor.block_type)) {
            RawBlock block;
            block.descriptor = descriptor;
            block.payload = read_range_payload(reader, descriptor);
            dataset.add_unknown_optional_block(std::move(block));
        }
    }

    result = ValidationResult{};
    if (dataset.crs_) {
        result.merge(validate_crs_block(*dataset.crs_));
    }
    if (dataset.metadata_) {
        result.merge(validate_metadata_block(*dataset.metadata_));
    }
    for (const ImageBlock& image : dataset.images_) {
        result.merge(validate_image_block(image, &dataset.root_directory_));
    }
    for (const VectorLayerBlock& layer : dataset.vector_layers_) {
        result.merge(
            validate_vector_layer_block(layer, &dataset.root_directory_));
    }
    for (const SurveyBlock& survey : dataset.survey_blocks_) {
        result.merge(validate_survey_block(survey));
    }
    for (const GridBlock& grid : dataset.grid_blocks_) {
        result.merge(validate_grid_block(grid));
    }
    for (const TransformBlock& transform : dataset.transform_blocks_) {
        result.merge(validate_transform_block(transform));
    }
    for (const GeodeticMetadataBlock& geodetic :
         dataset.geodetic_metadata_blocks_) {
        result.merge(validate_geodetic_metadata_block(geodetic));
    }
    for (const QualityBlock& quality : dataset.quality_blocks_) {
        result.merge(validate_quality_block(quality,
                                            &dataset.root_directory_));
    }
    for (const SensorObservationBlock& sensor :
         dataset.sensor_observation_blocks_) {
        result.merge(validate_sensor_observation_block(
            sensor, &dataset.root_directory_));
    }
    for (const IntegrityBlock& integrity : dataset.integrity_blocks_) {
        result.merge(validate_integrity_block(
            integrity, &dataset.root_directory_, nullptr));
    }
    if (dataset.spatial_index_) {
        result.merge(validate_spatial_index(
            *dataset.spatial_index_, &dataset.root_directory_,
            actual_file_size));
    }
    throw_if_invalid(std::move(result));

    return dataset;
}

void rewrite_dataset_preserving_unknown_blocks(
    const std::filesystem::path& input_path,
    const std::filesystem::path& output_path,
    const DatasetRewriteOptions& options) {
    const Dataset dataset = open_dataset(input_path);

    std::vector<RewriteBlock> blocks;
    blocks.reserve(dataset.root_directory().descriptors.size());

    for (const BlockDescriptor& descriptor :
         dataset.root_directory().descriptors) {
        RewriteBlock block;
        block.original_descriptor = descriptor;
        block.descriptor = descriptor;

        if (descriptor.block_type == block_type_value(BlockType::Crs)) {
            block.kind = RewritePayloadKind::Crs;
            block.crs = read_crs_block_file(input_path, descriptor);
        } else if (descriptor.block_type ==
                   block_type_value(BlockType::Metadata)) {
            block.kind = RewritePayloadKind::Metadata;
            block.metadata = read_metadata_block_file(input_path, descriptor);
        } else if (descriptor.block_type ==
                   block_type_value(BlockType::Image)) {
            block.kind = RewritePayloadKind::Image;
            block.image = read_image_block_file(input_path, descriptor);
        } else if (descriptor.block_type ==
                   block_type_value(BlockType::VectorLayer)) {
            block.kind = RewritePayloadKind::VectorLayer;
            block.vector_layer =
                read_vector_layer_block_file(input_path, descriptor);
        } else if (descriptor.block_type ==
                   block_type_value(BlockType::ControlPoints)) {
            block.kind = RewritePayloadKind::Survey;
            block.survey = read_survey_block_file(input_path, descriptor);
        } else if (descriptor.block_type ==
                   block_type_value(BlockType::Grid)) {
            block.kind = RewritePayloadKind::Grid;
            block.grid = read_grid_block_file(input_path, descriptor);
        } else if (descriptor.block_type ==
                   block_type_value(BlockType::LodSummary)) {
            block.kind = RewritePayloadKind::LodSummary;
            block.lod_summary =
                read_lod_summary_block_file(input_path, descriptor);
        } else if (descriptor.block_type ==
                   block_type_value(BlockType::Transform)) {
            block.kind = RewritePayloadKind::Transform;
            block.transform = read_transform_block_file(input_path,
                                                        descriptor);
        } else if (descriptor.block_type ==
                   block_type_value(BlockType::Integrity)) {
            block.kind = RewritePayloadKind::Integrity;
            block.integrity = read_integrity_block_file(input_path,
                                                        descriptor);
        } else if (descriptor.block_type ==
                   block_type_value(BlockType::GeodeticMetadata)) {
            block.kind = RewritePayloadKind::GeodeticMetadata;
            block.geodetic_metadata =
                read_geodetic_metadata_block_file(input_path, descriptor);
        } else if (descriptor.block_type ==
                   block_type_value(BlockType::Quality)) {
            block.kind = RewritePayloadKind::Quality;
            block.quality = read_quality_block_file(input_path, descriptor);
        } else if (descriptor.block_type ==
                   block_type_value(BlockType::SensorObservation)) {
            block.kind = RewritePayloadKind::SensorObservation;
            block.sensor_observation =
                read_sensor_observation_block_file(input_path, descriptor);
        } else if (descriptor.block_type ==
                   block_type_value(BlockType::SpatialIndex)) {
            block.kind = RewritePayloadKind::SpatialIndex;
            block.spatial_index =
                read_spatial_index_file(input_path, descriptor);
        } else if (descriptor.block_type ==
                   block_type_value(BlockType::PointTile)) {
            block.kind = RewritePayloadKind::PointTile;
            block.point_tile = read_point_tile_file(input_path, descriptor);
        } else if (!is_known_block_type(descriptor.block_type) ||
                   is_raw_passthrough_known_block(descriptor.block_type)) {
            block.kind = RewritePayloadKind::Raw;
            block.raw_payload = read_raw_payload(input_path, descriptor);
        } else {
            block.kind = RewritePayloadKind::Raw;
            block.raw_payload = read_raw_payload(input_path, descriptor);
        }

        block.descriptor.payload_size = payload_size_for_rewrite_block(block);
        blocks.push_back(std::move(block));
    }

    const std::uint64_t non_integrity_block_count =
        static_cast<std::uint64_t>(std::count_if(
            blocks.begin(), blocks.end(), [](const RewriteBlock& block) {
                return block.kind != RewritePayloadKind::Integrity;
            }));
    for (RewriteBlock& block : blocks) {
        if (block.kind == RewritePayloadKind::Integrity) {
            block.integrity = IntegrityBlock{};
            block.integrity->entries.resize(
                static_cast<std::size_t>(non_integrity_block_count));
            block.descriptor.payload_size =
                payload_size_for_rewrite_block(block);
        }
    }

    RootDirectory directory;
    directory.version_major = dataset.root_directory().version_major;
    directory.version_minor = dataset.root_directory().version_minor;

    std::uint64_t next_payload_offset = align_up_to_8(
        kSuperblockSerializedSize +
        root_directory_serialized_size(
            static_cast<std::uint32_t>(blocks.size())));

    for (RewriteBlock& block : blocks) {
        if (block.descriptor.payload_size == 0) {
            block.descriptor.payload_offset = next_payload_offset;
        } else {
            next_payload_offset = align_up_to_8(next_payload_offset);
            block.descriptor.payload_offset = next_payload_offset;
            next_payload_offset = align_up_to_8(
                next_payload_offset + block.descriptor.payload_size);
        }
        directory.descriptors.push_back(block.descriptor);
    }

    const std::uint64_t file_size = next_payload_offset;

    std::map<std::array<std::uint8_t, 16>, BlockDescriptor>
        point_tiles_by_uuid;
    std::map<std::pair<std::uint64_t, std::uint64_t>, BlockDescriptor>
        point_tiles_by_old_payload;
    for (const RewriteBlock& block : blocks) {
        if (block.descriptor.block_type == block_type_value(BlockType::PointTile)) {
            point_tiles_by_uuid.emplace(uuid_to_array(block.descriptor.uuid),
                                        block.descriptor);
            point_tiles_by_old_payload.emplace(
                std::make_pair(block.original_descriptor.payload_offset,
                               block.original_descriptor.payload_size),
                block.descriptor);
        }
    }

    for (RewriteBlock& block : blocks) {
        if (block.kind == RewritePayloadKind::SpatialIndex) {
            update_spatial_index_point_tile_references(
                block.spatial_index.value(), point_tiles_by_uuid,
                point_tiles_by_old_payload);
            block.descriptor.payload_size =
                spatial_index_serialized_size(block.spatial_index.value());
        }
    }

    std::map<std::array<std::uint8_t, 16>, std::vector<std::uint8_t>>
        payloads_by_uuid;
    for (const RewriteBlock& block : blocks) {
        if (block.kind == RewritePayloadKind::Integrity) {
            continue;
        }
        payloads_by_uuid.emplace(uuid_to_array(block.descriptor.uuid),
                                 serialize_rewrite_block_payload(block));
    }
    for (RewriteBlock& block : blocks) {
        if (block.kind == RewritePayloadKind::Integrity) {
            block.integrity =
                make_integrity_block(directory, payloads_by_uuid);
            block.descriptor.payload_size =
                integrity_block_serialized_size(block.integrity.value());
        }
    }

    directory.descriptors.clear();
    for (const RewriteBlock& block : blocks) {
        directory.descriptors.push_back(block.descriptor);
    }

    OpxSuperblock superblock = dataset.superblock();
    superblock.file_size = file_size;
    superblock.root_directory_offset = kSuperblockSerializedSize;
    update_superblock_offsets_from_directory(superblock, directory);

    throw_if_invalid(validate_superblock(superblock));
    throw_if_invalid(validate_root_directory(
        directory, superblock, superblock.root_directory_offset));
    for (const RewriteBlock& block : blocks) {
        if (block.kind == RewritePayloadKind::Metadata) {
            throw_if_invalid(validate_metadata_block(block.metadata.value()));
        }
        if (block.kind == RewritePayloadKind::Image) {
            throw_if_invalid(validate_image_block(block.image.value(),
                                                 &directory));
        }
        if (block.kind == RewritePayloadKind::VectorLayer) {
            throw_if_invalid(validate_vector_layer_block(
                block.vector_layer.value(), &directory));
        }
        if (block.kind == RewritePayloadKind::Survey) {
            throw_if_invalid(validate_survey_block(block.survey.value()));
        }
        if (block.kind == RewritePayloadKind::Grid) {
            throw_if_invalid(validate_grid_block(block.grid.value()));
        }
        if (block.kind == RewritePayloadKind::LodSummary) {
            throw_if_invalid(validate_lod_summary_block(
                block.lod_summary.value(), &directory));
        }
        if (block.kind == RewritePayloadKind::Transform) {
            throw_if_invalid(validate_transform_block(
                block.transform.value()));
        }
        if (block.kind == RewritePayloadKind::Integrity) {
            throw_if_invalid(validate_integrity_block(
                block.integrity.value(), &directory, &payloads_by_uuid));
        }
        if (block.kind == RewritePayloadKind::GeodeticMetadata) {
            throw_if_invalid(validate_geodetic_metadata_block(
                block.geodetic_metadata.value()));
        }
        if (block.kind == RewritePayloadKind::Quality) {
            throw_if_invalid(validate_quality_block(block.quality.value(),
                                                   &directory));
        }
        if (block.kind == RewritePayloadKind::SensorObservation) {
            throw_if_invalid(validate_sensor_observation_block(
                block.sensor_observation.value(), &directory));
        }
        if (block.kind == RewritePayloadKind::SpatialIndex) {
            throw_if_invalid(validate_spatial_index(
                block.spatial_index.value(), &directory, file_size));
        }
    }

    const std::filesystem::path parent = output_path.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent);
    }

    std::ofstream output(output_path, std::ios::binary | std::ios::trunc);
    if (!output) {
        throw io::BinaryIoError("Failed to open rewritten OPX file.");
    }

    write_superblock(output, superblock);
    write_root_directory(output, directory);

    std::uint64_t current_offset =
        kSuperblockSerializedSize + root_directory_serialized_size(directory);
    for (const RewriteBlock& block : blocks) {
        write_zero_padding_to(output, current_offset,
                              block.descriptor.payload_offset);
        const std::vector<std::uint8_t> payload =
            serialize_rewrite_block_payload(block);
        if (!payload.empty()) {
            io::write_bytes(output, payload.data(), payload.size());
        }
        current_offset =
            block.descriptor.payload_offset + block.descriptor.payload_size;
    }
    write_zero_padding_to(output, current_offset, file_size);
    output.close();
    if (!output) {
        throw io::BinaryIoError("Failed while writing rewritten OPX file.");
    }

    if (options.validate_output) {
        validate_rewritten_dataset(output_path);
    }
}

} // namespace opx
