#pragma once

#include <opx/block_directory.hpp>
#include <opx/coordinate_model.hpp>
#include <opx/metadata.hpp>

#include <array>
#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <optional>
#include <string>
#include <vector>

namespace opx {

inline constexpr char kVectorLayerBlockMagic[4] = {'O', 'P', 'X', 'V'};
inline constexpr std::uint16_t kVectorLayerVersionMajor = 1;
inline constexpr std::uint16_t kVectorLayerVersionMinor = 0;
inline constexpr std::uint64_t kKnownVectorLayerFlags = 0;
inline constexpr std::uint64_t kVectorLayerHeaderSize = 32;
inline constexpr std::uint64_t kMaxVectorLayerStringBytes =
    16ULL * 1024ULL * 1024ULL;
inline constexpr std::uint64_t kMaxVectorFeatures = 1'000'000;
inline constexpr std::uint64_t kMaxVectorGeometryParts = 1'000'000;
inline constexpr std::uint64_t kMaxVectorPoints = 10'000'000;
inline constexpr std::uint64_t kMaxVectorFeatureAttributes = 1'000'000;
inline constexpr std::uint64_t kMaxVectorLinkedBlocks = 1'000'000;

enum class VectorGeometryType : std::uint32_t {
    LineString = 1,
    Polygon = 2,
    MultiLineString = 3,
    MultiPolygon = 4,
    TextLabel = 5
};

struct VectorPoint {
    std::int64_t x = 0;
    std::int64_t y = 0;
    std::int64_t z = 0;
};

struct VectorGeometryPart {
    std::vector<VectorPoint> points;
};

struct VectorFeature {
    std::uint64_t feature_id = 0;
    std::vector<VectorGeometryPart> parts;
    std::string text;
    std::vector<MetadataEntry> attributes;
    std::vector<std::array<std::uint8_t, 16>> linked_point_tile_uuids;
    std::vector<std::array<std::uint8_t, 16>> linked_image_uuids;
};

struct VectorLayerBlock {
    std::uint16_t version_major = kVectorLayerVersionMajor;
    std::uint16_t version_minor = kVectorLayerVersionMinor;
    std::uint64_t flags = 0;
    VectorGeometryType geometry_type = VectorGeometryType::LineString;
    std::string layer_name;
    std::optional<std::string> crs_override;
    MetadataBlock layer_metadata;
    std::vector<VectorFeature> features;
};

std::uint32_t vector_geometry_type_value(
    VectorGeometryType type) noexcept;
bool is_known_vector_geometry_type(std::uint32_t type) noexcept;
std::string vector_geometry_type_name(VectorGeometryType type);

std::uint64_t vector_layer_block_serialized_size(
    const VectorLayerBlock& layer) noexcept;

VectorLayerBlock read_vector_layer_block(std::istream& input,
                                         std::uint64_t payload_size = 0);
void write_vector_layer_block(std::ostream& output,
                              const VectorLayerBlock& layer);

VectorLayerBlock read_vector_layer_block_file(
    const std::filesystem::path& path,
    std::uint64_t payload_offset,
    std::uint64_t payload_size);
VectorLayerBlock read_vector_layer_block_file(
    const std::filesystem::path& path,
    const BlockDescriptor& descriptor);

} // namespace opx
