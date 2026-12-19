#pragma once

#include <opx/block_directory.hpp>
#include <opx/coordinate_model.hpp>

#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <string>

namespace opx {

inline constexpr char kCrsBlockMagic[4] = {'O', 'P', 'X', 'C'};
inline constexpr std::uint16_t kCrsBlockVersionMajor = 1;
inline constexpr std::uint16_t kCrsBlockVersionMinor = 0;
inline constexpr std::uint64_t kKnownCrsFlags = 0;
inline constexpr std::uint64_t kCrsFixedPayloadSize = 104;
inline constexpr std::uint64_t kMaxCrsStringBytes = 16ULL * 1024ULL * 1024ULL;

struct CrsBlock {
    std::uint16_t version_major = kCrsBlockVersionMajor;
    std::uint16_t version_minor = kCrsBlockVersionMinor;
    std::uint64_t flags = 0;
    std::uint32_t epsg_code = 0;
    bool coordinate_epoch_present = false;
    double coordinate_epoch = 0.0;
    CoordinateModel coordinate_model;
    std::string wkt2;
    std::string projjson;
    std::string vertical_crs;
    std::string local_engineering_crs_name;
};

std::uint64_t crs_block_serialized_size(const CrsBlock& crs) noexcept;

CrsBlock read_crs_block(std::istream& input,
                        std::uint64_t payload_size = 0);
void write_crs_block(std::ostream& output, const CrsBlock& crs);

CrsBlock read_crs_block_file(const std::filesystem::path& path,
                             std::uint64_t payload_offset,
                             std::uint64_t payload_size);
CrsBlock read_crs_block_file(const std::filesystem::path& path,
                             const BlockDescriptor& descriptor);

} // namespace opx
