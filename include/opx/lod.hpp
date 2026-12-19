#pragma once

#include <opx/block_directory.hpp>

#include <array>
#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <map>
#include <vector>

namespace opx {

inline constexpr char kLodSummaryMagic[4] = {'O', 'P', 'X', 'L'};
inline constexpr std::uint16_t kLodSummaryVersionMajor = 1;
inline constexpr std::uint16_t kLodSummaryVersionMinor = 0;
inline constexpr std::uint64_t kKnownLodSummaryFlags = 0;
inline constexpr std::uint64_t kLodSummaryHeaderSize = 24;
inline constexpr std::uint64_t kLodSummaryFixedSize = 40;
inline constexpr std::uint64_t kMaxLodSummaries = 4'000'000;
inline constexpr std::uint64_t kMaxLodSampleIndices = 100'000'000;
inline constexpr std::uint64_t kDefaultMaxLodSamplesPerTileLevel = 1024;

enum class LodMode {
    FullResolution,
    Coarse,
    Adaptive
};

struct QueryOptions {
    LodMode lod_mode = LodMode::FullResolution;
    std::uint64_t max_points = 0;
    std::uint32_t requested_lod_level = 0;
    bool exact_filter = true;
};

struct LodLevel {
    std::uint32_t level = 0;
    std::uint64_t stride = 1;
};

struct LodSummary {
    std::array<std::uint8_t, 16> point_tile_uuid{};
    std::uint32_t lod_level = 0;
    std::uint64_t represented_point_count = 0;
    std::uint64_t sample_point_count = 0;
    std::vector<std::uint32_t> sample_indices;
};

struct LodSummaryBlock {
    std::uint16_t version_major = kLodSummaryVersionMajor;
    std::uint16_t version_minor = kLodSummaryVersionMinor;
    std::uint64_t flags = 0;
    std::vector<LodSummary> summaries;
};

std::string lod_mode_name(LodMode mode);
std::uint64_t lod_summary_block_serialized_size(
    const LodSummaryBlock& block) noexcept;
std::vector<std::uint32_t> generate_lod_sample_indices(
    std::uint64_t point_count,
    std::uint32_t lod_level,
    std::uint64_t max_sample_count = 0);
void add_lod_summaries_for_tile(
    LodSummaryBlock& block,
    const std::array<std::uint8_t, 16>& point_tile_uuid,
    std::uint64_t point_count,
    std::uint32_t max_lod_level = 2,
    std::uint64_t max_samples_per_level =
        kDefaultMaxLodSamplesPerTileLevel);

LodSummaryBlock read_lod_summary_block(std::istream& input,
                                       std::uint64_t payload_size = 0);
void write_lod_summary_block(std::ostream& output,
                             const LodSummaryBlock& block);
LodSummaryBlock read_lod_summary_block_file(
    const std::filesystem::path& path,
    std::uint64_t payload_offset,
    std::uint64_t payload_size);
LodSummaryBlock read_lod_summary_block_file(
    const std::filesystem::path& path,
    const BlockDescriptor& descriptor);

} // namespace opx
