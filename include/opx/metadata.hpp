#pragma once

#include <opx/block_directory.hpp>

#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <stdexcept>
#include <string>
#include <vector>

namespace opx {

inline constexpr char kMetadataBlockMagic[4] = {'O', 'P', 'X', 'M'};
inline constexpr std::uint16_t kMetadataBlockVersionMajor = 1;
inline constexpr std::uint16_t kMetadataBlockVersionMinor = 0;
inline constexpr std::uint64_t kKnownMetadataFlags = 0;
inline constexpr std::uint64_t kMetadataHeaderSize = 24;
inline constexpr std::uint64_t kMaxMetadataEntries = 1'000'000;
inline constexpr std::uint64_t kMaxMetadataStringBytes =
    16ULL * 1024ULL * 1024ULL;

enum class MetadataValueType : std::uint8_t {
    Null = 0,
    String = 1,
    Int64 = 2,
    UInt64 = 3,
    Float64 = 4,
    Bool = 5
};

struct MetadataValue {
    MetadataValueType type = MetadataValueType::Null;
    std::string string_value;
    std::int64_t int64_value = 0;
    std::uint64_t uint64_value = 0;
    double float64_value = 0.0;
    bool bool_value = false;
};

struct MetadataEntry {
    std::string key;
    MetadataValue value;
};

class MetadataError final : public std::runtime_error {
public:
    explicit MetadataError(const std::string& message);
};

struct MetadataBlock {
    std::uint16_t version_major = kMetadataBlockVersionMajor;
    std::uint16_t version_minor = kMetadataBlockVersionMinor;
    std::uint64_t flags = 0;
    std::vector<MetadataEntry> entries;

    void set_string(std::string key, std::string value);
    void set_int64(std::string key, std::int64_t value);
    void set_uint64(std::string key, std::uint64_t value);
    void set_float64(std::string key, double value);
    void set_bool(std::string key, bool value);
    void set_null(std::string key);

    [[nodiscard]] bool has(const std::string& key) const noexcept;
    [[nodiscard]] const MetadataValue* find(
        const std::string& key) const noexcept;
    [[nodiscard]] MetadataValue* find(const std::string& key) noexcept;

    [[nodiscard]] std::string get_string(const std::string& key) const;
    [[nodiscard]] std::int64_t get_int64(const std::string& key) const;
    [[nodiscard]] std::uint64_t get_uint64(const std::string& key) const;
    [[nodiscard]] double get_float64(const std::string& key) const;
    [[nodiscard]] bool get_bool(const std::string& key) const;
    void require_null(const std::string& key) const;
};

std::uint8_t metadata_value_type_value(MetadataValueType type) noexcept;
bool is_known_metadata_value_type(std::uint8_t type) noexcept;
std::string metadata_value_type_name(MetadataValueType type);

std::uint64_t metadata_block_serialized_size(
    const MetadataBlock& metadata) noexcept;

MetadataBlock read_metadata_block(std::istream& input,
                                  std::uint64_t payload_size = 0);
void write_metadata_block(std::ostream& output,
                          const MetadataBlock& metadata);

MetadataBlock read_metadata_block_file(const std::filesystem::path& path,
                                       std::uint64_t payload_offset,
                                       std::uint64_t payload_size);
MetadataBlock read_metadata_block_file(const std::filesystem::path& path,
                                       const BlockDescriptor& descriptor);

} // namespace opx
