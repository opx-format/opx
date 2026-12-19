#pragma once

#include <opx/block_directory.hpp>
#include <opx/metadata.hpp>

#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <optional>
#include <string>
#include <vector>

namespace opx {

inline constexpr char kGeodeticMetadataBlockMagic[4] = {'O', 'P', 'X', 'Q'};
inline constexpr std::uint16_t kGeodeticMetadataBlockVersionMajor = 1;
inline constexpr std::uint16_t kGeodeticMetadataBlockVersionMinor = 0;
inline constexpr std::uint64_t kKnownGeodeticMetadataFlags = 0;
inline constexpr std::uint64_t kGeodeticMetadataBlockHeaderSize = 24;
inline constexpr std::uint64_t kMaxGeodeticMetadataRecords = 1'000'000;
inline constexpr std::uint64_t kMaxGeodeticMetadataStringBytes =
    16ULL * 1024ULL * 1024ULL;
inline constexpr std::uint64_t kMaxGeodeticMetadataEntries = 1'000'000;

enum class GeodeticMetadataScope : std::uint32_t {
    Dataset = 1,
    Station = 2,
    Transform = 3
};

struct GeodeticMetadataRecord {
    std::uint64_t record_id = 0;
    GeodeticMetadataScope scope = GeodeticMetadataScope::Dataset;
    std::uint64_t target_id = 0;
    std::string name;
    std::string vertical_datum_name;
    std::string vertical_datum_authority;
    std::string vertical_datum_code;
    std::string geoid_model_name;
    std::string geoid_model_version;
    std::string geoid_model_authority;
    std::string geoid_model_uri;
    std::optional<double> coordinate_epoch;
    bool vertical_deflection_present = false;
    double deflection_xi_arcsec = 0.0;
    double deflection_eta_arcsec = 0.0;
    std::vector<MetadataEntry> metadata;
};

struct GeodeticMetadataBlock {
    std::uint16_t version_major = kGeodeticMetadataBlockVersionMajor;
    std::uint16_t version_minor = kGeodeticMetadataBlockVersionMinor;
    std::uint64_t flags = 0;
    std::vector<GeodeticMetadataRecord> records;
};

std::uint32_t geodetic_metadata_scope_value(
    GeodeticMetadataScope scope) noexcept;
bool is_known_geodetic_metadata_scope(std::uint32_t scope) noexcept;
std::string geodetic_metadata_scope_name(GeodeticMetadataScope scope);

std::uint64_t geodetic_metadata_block_serialized_size(
    const GeodeticMetadataBlock& block) noexcept;

GeodeticMetadataBlock read_geodetic_metadata_block(
    std::istream& input,
    std::uint64_t payload_size = 0);
void write_geodetic_metadata_block(
    std::ostream& output,
    const GeodeticMetadataBlock& block);

GeodeticMetadataBlock read_geodetic_metadata_block_file(
    const std::filesystem::path& path,
    std::uint64_t payload_offset,
    std::uint64_t payload_size);
GeodeticMetadataBlock read_geodetic_metadata_block_file(
    const std::filesystem::path& path,
    const BlockDescriptor& descriptor);

} // namespace opx
