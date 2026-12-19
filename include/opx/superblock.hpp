#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <type_traits>

namespace opx {

inline constexpr char kOpxMagic[4] = {'O', 'P', 'X', '\0'};
inline constexpr std::uint16_t kSupportedMajorVersion = 1;
inline constexpr std::uint16_t kSupportedMinorVersion = 0;
inline constexpr std::uint32_t kSuperblockAlignment = 8;
inline constexpr std::uint32_t kSuperblockSerializedSize = 136;
inline constexpr std::uint64_t kFeatureRequiresMetadataBlock = 1ULL << 0U;
inline constexpr std::uint64_t kFeatureRequiresCrsBlock = 1ULL << 1U;
inline constexpr std::uint64_t kFeatureRequiresSpatialIndexBlock = 1ULL << 2U;
inline constexpr std::uint64_t kKnownFeatureFlags =
    kFeatureRequiresMetadataBlock | kFeatureRequiresCrsBlock |
    kFeatureRequiresSpatialIndexBlock;

// The public struct mirrors the draft fixed header fields, but OPX never
// serializes it with raw memory writes. Field-by-field IO keeps the binary ABI
// stable across compilers, platforms, padding rules, and host endianness.
struct alignas(8) OpxSuperblock {
    char magic[4];
    std::uint16_t major_version;
    std::uint16_t minor_version;
    std::uint32_t header_size;
    std::uint64_t file_size;
    std::uint64_t root_directory_offset;
    std::uint64_t spatial_index_offset;
    std::uint64_t metadata_offset;
    std::uint64_t feature_flags;
    std::uint8_t uuid[16];
    std::uint8_t reserved[64];
};

static_assert(kSuperblockSerializedSize % kSuperblockAlignment == 0,
              "OPX fixed binary structures must remain 8-byte aligned.");
static_assert(alignof(OpxSuperblock) == kSuperblockAlignment,
              "OpxSuperblock must keep 8-byte alignment.");
static_assert(sizeof(OpxSuperblock) == kSuperblockSerializedSize,
              "The public Superblock shape must match the draft layout.");
static_assert(std::is_standard_layout_v<OpxSuperblock>,
              "OpxSuperblock must remain a standard-layout type.");
static_assert(offsetof(OpxSuperblock, file_size) == 16,
              "file_size must remain 8-byte aligned in the public shape.");
static_assert(offsetof(OpxSuperblock, uuid) == 56,
              "uuid offset must match the draft Superblock layout.");
static_assert(offsetof(OpxSuperblock, reserved) == 72,
              "reserved offset must match the draft Superblock layout.");

OpxSuperblock make_default_superblock(
    std::uint64_t file_size = kSuperblockSerializedSize) noexcept;

bool has_valid_magic(const OpxSuperblock& superblock) noexcept;

OpxSuperblock read_superblock(std::istream& input,
                              std::uint64_t actual_file_size = 0);
void write_superblock(std::ostream& output, const OpxSuperblock& superblock);

OpxSuperblock read_superblock_file(const std::filesystem::path& path);
void write_superblock_file(const std::filesystem::path& path,
                           const OpxSuperblock& superblock);

} // namespace opx
