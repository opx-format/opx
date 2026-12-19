#pragma once

#include <opx/block_directory.hpp>
#include <opx/coordinate_model.hpp>
#include <opx/metadata.hpp>

#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <string>
#include <vector>

namespace opx {

inline constexpr char kGridBlockMagic[4] = {'O', 'P', 'X', 'H'};
inline constexpr std::uint16_t kGridBlockVersionMajor = 1;
inline constexpr std::uint16_t kGridBlockVersionMinor = 0;
inline constexpr std::uint64_t kKnownGridFlags = 0;
inline constexpr std::uint64_t kGridBlockHeaderSize = 32;
inline constexpr std::uint64_t kMaxGridStringBytes =
    16ULL * 1024ULL * 1024ULL;
inline constexpr std::uint64_t kMaxGridDefinitions = 1'000'000;
inline constexpr std::uint64_t kMaxTransformationDefinitions = 1'000'000;
inline constexpr std::uint64_t kMaxGridMetadataEntries = 1'000'000;
inline constexpr std::uint64_t kMaxTransformationGridRefs = 1'000'000;
inline constexpr std::uint64_t kMaxGridValues = 100'000'000;

enum class GridType : std::uint32_t {
    GeoidHeightGrid = 1,
    HorizontalShiftGrid = 2,
    VerticalShiftGrid = 3,
    CombinedTransformationGrid = 4,
    GenericScalarGrid = 5
};

struct GridDefinition {
    std::uint64_t grid_id = 0;
    std::string name;
    GridType grid_type = GridType::GenericScalarGrid;
    std::string source_crs;
    std::string target_crs;
    std::string unit_name;
    IntVector3 origin;
    RationalScale spacing_x;
    RationalScale spacing_y;
    std::uint64_t width = 0;
    std::uint64_t height = 0;
    std::uint16_t component_count = 0;
    bool no_data_present = false;
    double no_data_value = 0.0;
    std::vector<double> values;
    std::vector<MetadataEntry> metadata;
};

struct TransformationDefinition {
    std::uint64_t id = 0;
    std::string name;
    std::string source_crs;
    std::string target_crs;
    std::string method;
    std::vector<std::uint64_t> grid_ids;
    std::vector<MetadataEntry> parameters;
};

struct GridBlock {
    std::uint16_t version_major = kGridBlockVersionMajor;
    std::uint16_t version_minor = kGridBlockVersionMinor;
    std::uint64_t flags = 0;
    std::vector<GridDefinition> grids;
    std::vector<TransformationDefinition> transformations;
};

std::uint32_t grid_type_value(GridType type) noexcept;
bool is_known_grid_type(std::uint32_t type) noexcept;
std::string grid_type_name(GridType type);

std::uint64_t grid_expected_value_count(
    const GridDefinition& grid) noexcept;

std::uint64_t grid_block_serialized_size(
    const GridBlock& block) noexcept;

GridBlock read_grid_block(std::istream& input,
                          std::uint64_t payload_size = 0);
void write_grid_block(std::ostream& output, const GridBlock& block);

GridBlock read_grid_block_file(const std::filesystem::path& path,
                               std::uint64_t payload_offset,
                               std::uint64_t payload_size);
GridBlock read_grid_block_file(const std::filesystem::path& path,
                               const BlockDescriptor& descriptor);

} // namespace opx
