#include <opx/opx.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iostream>
#include <limits>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {

struct TestContext {
    int failures = 0;

    void expect(bool condition, const char* message) {
        if (!condition) {
            std::cerr << "FAIL: " << message << '\n';
            ++failures;
        }
    }
};

std::filesystem::path test_path(const std::string& name) {
    return std::filesystem::current_path() / name;
}

std::uint64_t align_up_to_8(std::uint64_t value) {
    return ((value + 7U) / 8U) * static_cast<std::uint64_t>(8U);
}

void write_zero_padding_to(std::ostream& output,
                           std::uint64_t current_offset,
                           std::uint64_t target_offset) {
    const std::array<char, 8> padding{};
    std::uint64_t remaining = target_offset - current_offset;
    while (remaining != 0) {
        const std::size_t chunk =
            static_cast<std::size_t>(std::min<std::uint64_t>(
                remaining, padding.size()));
        opx::io::write_bytes(output, padding.data(), chunk);
        remaining -= chunk;
    }
}

std::string serialize_grid(const opx::GridBlock& block) {
    std::ostringstream output(std::ios::out | std::ios::binary);
    opx::write_grid_block(output, block);
    return output.str();
}

opx::GridBlock deserialize_grid(const std::string& bytes) {
    std::istringstream input(bytes, std::ios::in | std::ios::binary);
    return opx::read_grid_block(input,
                                static_cast<std::uint64_t>(bytes.size()));
}

opx::MetadataValue metadata_string(std::string value) {
    opx::MetadataValue metadata_value;
    metadata_value.type = opx::MetadataValueType::String;
    metadata_value.string_value = std::move(value);
    return metadata_value;
}

opx::MetadataValue metadata_float64(double value) {
    opx::MetadataValue metadata_value;
    metadata_value.type = opx::MetadataValueType::Float64;
    metadata_value.float64_value = value;
    return metadata_value;
}

opx::CrsBlock make_test_crs() {
    opx::CrsBlock crs;
    crs.local_engineering_crs_name = "OPX grid test CRS";
    crs.coordinate_model.unit_name = "integer_unit";
    crs.coordinate_model.scale_x = opx::RationalScale{1, 1};
    crs.coordinate_model.scale_y = opx::RationalScale{1, 1};
    crs.coordinate_model.scale_z = opx::RationalScale{1, 1};
    return crs;
}

opx::MetadataBlock make_metadata() {
    opx::MetadataBlock metadata;
    metadata.set_string("format.name", "OPX");
    metadata.set_string("test.name", "grid");
    return metadata;
}

void assign_uuid(opx::BlockDescriptor& descriptor,
                 std::uint8_t prefix) noexcept {
    for (std::size_t i = 0; i < sizeof(descriptor.uuid); ++i) {
        descriptor.uuid[i] = static_cast<std::uint8_t>(prefix + i);
    }
}

opx::GridDefinition make_grid(std::uint64_t id,
                              std::string name,
                              opx::GridType type,
                              std::uint16_t component_count = 1) {
    opx::GridDefinition grid;
    grid.grid_id = id;
    grid.name = std::move(name);
    grid.grid_type = type;
    grid.source_crs = "EPSG:32633";
    grid.target_crs = "EPSG:32633+grid";
    grid.unit_name = "metre";
    grid.origin = opx::IntVector3{0, 5700000, 0};
    grid.spacing_x = opx::RationalScale{1, 1};
    grid.spacing_y = opx::RationalScale{1, 1};
    grid.width = 2;
    grid.height = 2;
    grid.component_count = component_count;
    grid.no_data_present = false;
    grid.no_data_value = -9999.0;
    const std::uint64_t value_count = opx::grid_expected_value_count(grid);
    for (std::uint64_t i = 0; i < value_count; ++i) {
        grid.values.push_back(42.0 + static_cast<double>(i));
    }
    return grid;
}

opx::TransformationDefinition make_transformation(std::uint64_t grid_id) {
    opx::TransformationDefinition transformation;
    transformation.id = 10;
    transformation.name = "sample-transform";
    transformation.source_crs = "EPSG:32633";
    transformation.target_crs = "EPSG:32633+grid";
    transformation.method = "grid-shift";
    transformation.grid_ids.push_back(grid_id);
    transformation.parameters.push_back(opx::MetadataEntry{
        "interpolation", metadata_string("bilinear")});
    return transformation;
}

opx::GridBlock make_grid_block() {
    opx::GridBlock block;
    block.grids.push_back(make_grid(
        1, "sample-geoid", opx::GridType::GeoidHeightGrid));
    block.transformations.push_back(make_transformation(1));
    return block;
}

void write_dataset_with_grid(const std::filesystem::path& path) {
    std::filesystem::remove(path);

    const opx::CrsBlock crs = make_test_crs();
    const opx::MetadataBlock metadata = make_metadata();
    const opx::GridBlock grid = make_grid_block();

    constexpr std::uint32_t descriptor_count = 3;
    const std::uint64_t root_directory_offset =
        opx::kSuperblockSerializedSize;
    const std::uint64_t crs_payload_offset =
        root_directory_offset +
        opx::root_directory_serialized_size(descriptor_count);
    const std::uint64_t crs_payload_size = opx::crs_block_serialized_size(crs);
    const std::uint64_t metadata_payload_offset =
        align_up_to_8(crs_payload_offset + crs_payload_size);
    const std::uint64_t metadata_payload_size =
        opx::metadata_block_serialized_size(metadata);
    const std::uint64_t grid_payload_offset =
        align_up_to_8(metadata_payload_offset + metadata_payload_size);
    const std::uint64_t grid_payload_size =
        opx::grid_block_serialized_size(grid);
    const std::uint64_t file_size =
        align_up_to_8(grid_payload_offset + grid_payload_size);

    opx::OpxSuperblock superblock = opx::make_default_superblock(file_size);
    superblock.root_directory_offset = root_directory_offset;
    superblock.metadata_offset = metadata_payload_offset;
    superblock.feature_flags = opx::kFeatureRequiresMetadataBlock |
                               opx::kFeatureRequiresCrsBlock;

    opx::RootDirectory directory;
    opx::BlockDescriptor crs_descriptor = opx::make_block_descriptor(
        opx::BlockType::Crs,
        crs_payload_offset,
        crs_payload_size,
        opx::kBlockFlagRequired);
    assign_uuid(crs_descriptor, 0xA0U);
    directory.descriptors.push_back(crs_descriptor);

    opx::BlockDescriptor metadata_descriptor = opx::make_block_descriptor(
        opx::BlockType::Metadata,
        metadata_payload_offset,
        metadata_payload_size,
        opx::kBlockFlagRequired);
    assign_uuid(metadata_descriptor, 0xB0U);
    directory.descriptors.push_back(metadata_descriptor);

    opx::BlockDescriptor grid_descriptor = opx::make_block_descriptor(
        opx::BlockType::Grid,
        grid_payload_offset,
        grid_payload_size);
    assign_uuid(grid_descriptor, 0xC0U);
    directory.descriptors.push_back(grid_descriptor);

    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    opx::write_superblock(output, superblock);
    opx::write_root_directory(output, directory);
    write_zero_padding_to(output,
                          root_directory_offset +
                              opx::root_directory_serialized_size(directory),
                          crs_payload_offset);
    opx::write_crs_block(output, crs);
    write_zero_padding_to(output,
                          crs_payload_offset + crs_payload_size,
                          metadata_payload_offset);
    opx::write_metadata_block(output, metadata);
    write_zero_padding_to(output,
                          metadata_payload_offset + metadata_payload_size,
                          grid_payload_offset);
    opx::write_grid_block(output, grid);
    write_zero_padding_to(output,
                          grid_payload_offset + grid_payload_size,
                          file_size);
}

void test_grid_block_roundtrip(TestContext& context) {
    const opx::GridBlock decoded =
        deserialize_grid(serialize_grid(make_grid_block()));
    context.expect(decoded.grids.size() == 1,
                   "GridBlock grid count round-trips");
    context.expect(decoded.transformations.size() == 1,
                   "GridBlock transformation count round-trips");
}

void test_geoid_height_grid_roundtrip(TestContext& context) {
    const opx::GridBlock decoded =
        deserialize_grid(serialize_grid(make_grid_block()));
    context.expect(!decoded.grids.empty() &&
                       decoded.grids.front().grid_type ==
                           opx::GridType::GeoidHeightGrid,
                   "GeoidHeightGrid type round-trips");
    context.expect(!decoded.grids.empty() &&
                       decoded.grids.front().values.size() == 4,
                   "GeoidHeightGrid values round-trip");
}

void test_horizontal_shift_grid_roundtrip(TestContext& context) {
    opx::GridBlock block;
    block.grids.push_back(make_grid(
        2, "horizontal-shift", opx::GridType::HorizontalShiftGrid, 2));
    const opx::GridBlock decoded = deserialize_grid(serialize_grid(block));
    context.expect(!decoded.grids.empty() &&
                       decoded.grids.front().component_count == 2,
                   "HorizontalShiftGrid component count round-trips");
    context.expect(!decoded.grids.empty() &&
                       decoded.grids.front().grid_type ==
                           opx::GridType::HorizontalShiftGrid,
                   "HorizontalShiftGrid type round-trips");
}

void test_transformation_roundtrip(TestContext& context) {
    const opx::GridBlock decoded =
        deserialize_grid(serialize_grid(make_grid_block()));
    context.expect(!decoded.transformations.empty() &&
                       decoded.transformations.front().grid_ids.front() == 1,
                   "TransformationDefinition grid id round-trips");
    context.expect(!decoded.transformations.empty() &&
                       decoded.transformations.front().method == "grid-shift",
                   "TransformationDefinition method round-trips");
}

void test_metadata_roundtrip(TestContext& context) {
    opx::GridBlock block = make_grid_block();
    block.grids.front().metadata.push_back(
        opx::MetadataEntry{"accuracy.rms", metadata_float64(0.012)});
    const opx::GridBlock decoded = deserialize_grid(serialize_grid(block));
    context.expect(!decoded.grids.empty() &&
                       decoded.grids.front().metadata.size() == 1,
                   "Grid metadata entries round-trip");
    context.expect(!decoded.transformations.empty() &&
                       decoded.transformations.front().parameters.size() == 1,
                   "Transformation parameters round-trip");
}

void test_duplicate_grid_id(TestContext& context) {
    opx::GridBlock block = make_grid_block();
    block.grids.push_back(make_grid(
        1, "duplicate", opx::GridType::VerticalShiftGrid));
    context.expect(!opx::validate_grid_block(block).ok(),
                   "duplicate grid id fails validation");
}

void test_duplicate_transformation_id(TestContext& context) {
    opx::GridBlock block = make_grid_block();
    block.transformations.push_back(make_transformation(1));
    context.expect(!opx::validate_grid_block(block).ok(),
                   "duplicate transformation id fails validation");
}

void test_transformation_missing_grid(TestContext& context) {
    opx::GridBlock block = make_grid_block();
    block.transformations.front().grid_ids.front() = 999;
    context.expect(!opx::validate_grid_block(block).ok(),
                   "transformation missing grid reference fails validation");
}

void test_zero_dimensions(TestContext& context) {
    opx::GridBlock block = make_grid_block();
    block.grids.front().width = 0;
    block.grids.front().values.clear();
    context.expect(!opx::validate_grid_block(block).ok(),
                   "zero grid width fails validation");
}

void test_zero_component_count(TestContext& context) {
    opx::GridBlock block = make_grid_block();
    block.grids.front().component_count = 0;
    block.grids.front().values.clear();
    context.expect(!opx::validate_grid_block(block).ok(),
                   "zero component_count fails validation");
}

void test_invalid_spacing_denominator(TestContext& context) {
    opx::GridBlock block = make_grid_block();
    block.grids.front().spacing_x.denominator = 0;
    context.expect(!opx::validate_grid_block(block).ok(),
                   "zero spacing denominator fails validation");
}

void test_wrong_value_count(TestContext& context) {
    opx::GridBlock block = make_grid_block();
    block.grids.front().values.pop_back();
    context.expect(!opx::validate_grid_block(block).ok(),
                   "wrong grid value count fails validation");
}

void test_nonfinite_value_rules(TestContext& context) {
    opx::GridBlock block = make_grid_block();
    block.grids.front().values.front() =
        std::numeric_limits<double>::quiet_NaN();
    context.expect(!opx::validate_grid_block(block).ok(),
                   "non-finite grid value fails without no-data");

    block.grids.front().no_data_present = true;
    block.grids.front().no_data_value =
        std::numeric_limits<double>::quiet_NaN();
    context.expect(opx::validate_grid_block(block).ok(),
                   "matching NaN no-data value is allowed");
}

void test_truncated_payload(TestContext& context) {
    std::string bytes = serialize_grid(make_grid_block());
    bytes.pop_back();

    bool threw = false;
    try {
        (void)deserialize_grid(bytes);
    } catch (const std::exception&) {
        threw = true;
    }
    context.expect(threw, "truncated Grid payload fails to read");
}

void test_dataset_reads_grid_blocks(TestContext& context) {
    const std::filesystem::path path = test_path("opx-grid-dataset.opx");
    write_dataset_with_grid(path);

    const opx::Dataset dataset = opx::open_dataset(path);
    const std::vector<opx::GridBlock> grids = dataset.grid_blocks();
    context.expect(grids.size() == 1, "Dataset reads Grid blocks");
    context.expect(!grids.empty() && grids.front().grids.size() == 1,
                   "Dataset exposes Grid block contents");

    std::filesystem::remove(path);
}

} // namespace

int main() {
    TestContext context;

    try {
        test_grid_block_roundtrip(context);
        test_geoid_height_grid_roundtrip(context);
        test_horizontal_shift_grid_roundtrip(context);
        test_transformation_roundtrip(context);
        test_metadata_roundtrip(context);
        test_duplicate_grid_id(context);
        test_duplicate_transformation_id(context);
        test_transformation_missing_grid(context);
        test_zero_dimensions(context);
        test_zero_component_count(context);
        test_invalid_spacing_denominator(context);
        test_wrong_value_count(context);
        test_nonfinite_value_rules(context);
        test_truncated_payload(context);
        test_dataset_reads_grid_blocks(context);
    } catch (const std::exception& error) {
        std::cerr << "Unhandled exception: " << error.what() << '\n';
        return 1;
    }

    if (context.failures != 0) {
        std::cerr << context.failures << " test failure(s)\n";
        return 1;
    }

    std::cout << "All Grid tests passed\n";
    return 0;
}
