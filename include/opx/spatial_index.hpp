#pragma once

#include <opx/block_directory.hpp>
#include <opx/coordinate_model.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <type_traits>
#include <vector>

namespace opx {

inline constexpr char kSpatialIndexMagic[4] = {'O', 'P', 'X', 'I'};
inline constexpr std::uint16_t kSpatialIndexVersionMajor = 1;
inline constexpr std::uint16_t kSpatialIndexVersionMinor = 0;
inline constexpr std::uint32_t kSpatialIndexHeaderSize = 72;
inline constexpr std::uint32_t kSpatialNodeDescriptorSerializedSize = 120;
inline constexpr std::uint64_t kKnownSpatialIndexFlags = 0;
inline constexpr std::uint64_t kKnownSpatialNodeFlags = 0;
inline constexpr std::uint64_t kMaxSpatialIndexNodes = 10'000'000;

// The node descriptor is a public value type, but it is never serialized with
// raw memory IO. The fixed shape documents the draft ABI and keeps each node
// naturally 8-byte aligned for future memory mapping experiments.
struct alignas(8) SpatialNodeDescriptor {
    std::uint64_t node_id = 0;
    std::uint64_t parent_node_id = 0;
    std::uint32_t lod_level = 0;
    std::uint32_t child_mask = 0;
    IntVector3 bbox_min;
    IntVector3 bbox_max;
    std::uint64_t point_count = 0;
    std::uint8_t point_tile_block_uuid[16]{};
    std::uint64_t point_tile_payload_offset = 0;
    std::uint64_t point_tile_payload_size = 0;
    std::uint64_t flags = 0;
};

struct SpatialIndex {
    std::uint16_t version_major = kSpatialIndexVersionMajor;
    std::uint16_t version_minor = kSpatialIndexVersionMinor;
    std::uint64_t flags = 0;
    IntVector3 root_bbox_min;
    IntVector3 root_bbox_max;
    std::vector<SpatialNodeDescriptor> nodes;

    [[nodiscard]] std::vector<const SpatialNodeDescriptor*> query_box(
        const IntVector3& bbox_min,
        const IntVector3& bbox_max) const;
};

static_assert(sizeof(SpatialNodeDescriptor) ==
                  kSpatialNodeDescriptorSerializedSize,
              "SpatialNodeDescriptor public shape must match the draft layout.");
static_assert(alignof(SpatialNodeDescriptor) == 8,
              "SpatialNodeDescriptor must keep 8-byte alignment.");
static_assert(std::is_standard_layout_v<SpatialNodeDescriptor>,
              "SpatialNodeDescriptor must remain a standard-layout type.");
static_assert(offsetof(SpatialNodeDescriptor, bbox_min) == 24,
              "bbox_min offset must match the draft layout.");
static_assert(offsetof(SpatialNodeDescriptor, point_tile_block_uuid) == 80,
              "point_tile_block_uuid offset must match the draft layout.");

bool bbox_is_valid(const IntVector3& bbox_min,
                   const IntVector3& bbox_max) noexcept;
bool bbox_intersects(const IntVector3& left_min,
                     const IntVector3& left_max,
                     const IntVector3& right_min,
                     const IntVector3& right_max) noexcept;

std::uint64_t spatial_index_serialized_size(
    std::uint64_t node_count) noexcept;
std::uint64_t spatial_index_serialized_size(
    const SpatialIndex& index) noexcept;

SpatialIndex read_spatial_index(std::istream& input,
                                std::uint64_t payload_size = 0);
void write_spatial_index(std::ostream& output, const SpatialIndex& index);

SpatialIndex read_spatial_index_file(const std::filesystem::path& path,
                                     std::uint64_t payload_offset,
                                     std::uint64_t payload_size);
SpatialIndex read_spatial_index_file(const std::filesystem::path& path,
                                     const BlockDescriptor& descriptor);

} // namespace opx
