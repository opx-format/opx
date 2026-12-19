#pragma once

#include <opx/block_directory.hpp>

#include <array>
#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <map>
#include <string>
#include <vector>

namespace opx {

class RangeReader;

inline constexpr char kIntegrityBlockMagic[4] = {'O', 'P', 'X', 'Z'};
inline constexpr std::uint16_t kIntegrityBlockVersionMajor = 1;
inline constexpr std::uint16_t kIntegrityBlockVersionMinor = 0;
inline constexpr std::uint64_t kKnownIntegrityFlags = 0;
inline constexpr std::uint64_t kKnownIntegrityEntryFlags = 0;
inline constexpr std::uint64_t kIntegrityBlockHeaderSize = 24;
inline constexpr std::uint64_t kIntegrityEntrySerializedSize = 48;
inline constexpr std::uint64_t kMaxIntegrityEntries = 1'000'000;

enum class IntegrityAlgorithm : std::uint32_t {
    None = 0,
    CRC32 = 1
};

class Crc32 {
public:
    void update(const std::uint8_t* data, std::uint64_t size) noexcept;
    [[nodiscard]] std::uint32_t checksum() const noexcept;

private:
    std::uint32_t state_ = 0xffffffffU;
};

struct IntegrityEntry {
    IntegrityAlgorithm algorithm = IntegrityAlgorithm::CRC32;
    std::array<std::uint8_t, 16> block_uuid{};
    std::uint64_t payload_offset = 0;
    std::uint64_t payload_size = 0;
    std::uint32_t checksum = 0;
    std::uint64_t flags = 0;
};

struct IntegrityBlock {
    std::uint16_t version_major = kIntegrityBlockVersionMajor;
    std::uint16_t version_minor = kIntegrityBlockVersionMinor;
    std::uint64_t flags = 0;
    std::vector<IntegrityEntry> entries;
};

std::uint32_t integrity_algorithm_value(IntegrityAlgorithm algorithm) noexcept;
bool is_known_integrity_algorithm(std::uint32_t algorithm) noexcept;
std::string integrity_algorithm_name(IntegrityAlgorithm algorithm);

std::uint32_t crc32_bytes(const std::vector<std::uint8_t>& bytes) noexcept;
std::uint32_t crc32_bytes(const std::uint8_t* data,
                          std::uint64_t size) noexcept;
std::uint32_t crc32_stream(std::istream& input, std::uint64_t size);
std::uint32_t crc32_file(const std::filesystem::path& path);

IntegrityBlock make_integrity_block(
    const RootDirectory& directory,
    const std::map<std::array<std::uint8_t, 16>,
                   std::vector<std::uint8_t>>& payloads_by_uuid);

std::uint64_t integrity_block_serialized_size(
    const IntegrityBlock& block) noexcept;

IntegrityBlock read_integrity_block(std::istream& input,
                                    std::uint64_t payload_size = 0);
void write_integrity_block(std::ostream& output, const IntegrityBlock& block);

IntegrityBlock read_integrity_block_file(const std::filesystem::path& path,
                                         std::uint64_t payload_offset,
                                         std::uint64_t payload_size);
IntegrityBlock read_integrity_block_file(const std::filesystem::path& path,
                                         const BlockDescriptor& descriptor);

} // namespace opx
