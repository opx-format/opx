#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <string>
#include <type_traits>
#include <vector>

namespace opx {

inline constexpr char kRootDirectoryMagic[4] = {'O', 'P', 'X', 'D'};
inline constexpr std::uint16_t kRootDirectoryVersionMajor = 1;
inline constexpr std::uint16_t kRootDirectoryVersionMinor = 0;
inline constexpr std::uint32_t kRootDirectoryHeaderSize = 16;
inline constexpr std::uint32_t kBlockDescriptorSerializedSize = 48;
inline constexpr std::uint32_t kMaxRootDirectoryDescriptors = 1'000'000;

enum class BlockType : std::uint32_t {
    Superblock = 0x0001,
    Crs = 0x0002,
    SceneGraph = 0x0003,
    SpatialIndex = 0x0004,
    PointTile = 0x0005,
    Image = 0x0006,
    VectorLayer = 0x0007,
    ControlPoints = 0x0008,
    Grid = 0x0009,
    Metadata = 0x000A,
    LodSummary = 0x000B,
    Transform = 0x000C,
    Integrity = 0x000D,
    GeodeticMetadata = 0x000E,
    Quality = 0x000F,
    SensorObservation = 0x0010,
    Extension = 0x00FF
};

inline constexpr std::uint64_t kBlockFlagRequired = 1ULL << 0U;
inline constexpr std::uint64_t kBlockFlagCompressed = 1ULL << 1U;
inline constexpr std::uint64_t kBlockFlagEncryptedReserved = 1ULL << 2U;
inline constexpr std::uint64_t kBlockFlagExternalReference = 1ULL << 3U;
inline constexpr std::uint64_t kKnownBlockDescriptorFlags =
    kBlockFlagRequired | kBlockFlagCompressed |
    kBlockFlagEncryptedReserved | kBlockFlagExternalReference;

// BlockDescriptor intentionally stores block_type as a raw integer so readers
// can preserve unknown optional block types. Writers must still serialize every
// field explicitly; the struct layout is checked only to protect the public ABI.
struct alignas(8) BlockDescriptor {
    std::uint32_t block_type;
    std::uint16_t version_major;
    std::uint16_t version_minor;
    std::uint64_t payload_offset;
    std::uint64_t payload_size;
    std::uint64_t flags;
    std::uint8_t uuid[16];
};

struct RootDirectory {
    std::uint16_t version_major = kRootDirectoryVersionMajor;
    std::uint16_t version_minor = kRootDirectoryVersionMinor;
    std::vector<BlockDescriptor> descriptors;
};

static_assert(sizeof(BlockDescriptor) == kBlockDescriptorSerializedSize,
              "BlockDescriptor public shape must match the draft layout.");
static_assert(alignof(BlockDescriptor) == 8,
              "BlockDescriptor must keep 8-byte alignment.");
static_assert(std::is_standard_layout_v<BlockDescriptor>,
              "BlockDescriptor must remain a standard-layout type.");
static_assert(offsetof(BlockDescriptor, payload_offset) == 8,
              "payload_offset must remain 8-byte aligned.");
static_assert(offsetof(BlockDescriptor, uuid) == 32,
              "uuid offset must match the draft BlockDescriptor layout.");

std::uint32_t block_type_value(BlockType type) noexcept;
bool is_known_block_type(std::uint32_t block_type) noexcept;
std::string block_type_name(std::uint32_t block_type);

bool block_descriptor_has_flag(const BlockDescriptor& descriptor,
                               std::uint64_t flag) noexcept;

BlockDescriptor make_block_descriptor(
    BlockType block_type,
    std::uint64_t payload_offset,
    std::uint64_t payload_size,
    std::uint64_t flags = 0) noexcept;

std::uint64_t root_directory_serialized_size(
    std::uint32_t descriptor_count) noexcept;
std::uint64_t root_directory_serialized_size(
    const RootDirectory& directory) noexcept;

BlockDescriptor read_block_descriptor(std::istream& input);
void write_block_descriptor(std::ostream& output,
                            const BlockDescriptor& descriptor);

RootDirectory read_root_directory(std::istream& input,
                                  std::uint64_t actual_file_size = 0,
                                  std::uint64_t directory_offset = 0);
void write_root_directory(std::ostream& output,
                          const RootDirectory& directory);

RootDirectory read_root_directory_file(const std::filesystem::path& path,
                                       std::uint64_t directory_offset);
void write_root_directory_file(const std::filesystem::path& path,
                               std::uint64_t directory_offset,
                               const RootDirectory& directory);

} // namespace opx
