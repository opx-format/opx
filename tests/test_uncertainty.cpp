#include <opx/opx.hpp>

#include <algorithm>
#include <array>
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

std::uint64_t align_up_to_8(std::uint64_t value) {
    return ((value + 7U) / 8U) * static_cast<std::uint64_t>(8U);
}

void write_zero_padding_to(std::ostream& output,
                           std::uint64_t current_offset,
                           std::uint64_t target_offset) {
    const std::array<char, 8> padding{};
    while (current_offset < target_offset) {
        const std::uint64_t remaining = target_offset - current_offset;
        const std::size_t chunk = static_cast<std::size_t>(
            std::min<std::uint64_t>(remaining, padding.size()));
        opx::io::write_bytes(output, padding.data(), chunk);
        current_offset += chunk;
    }
}

void assign_uuid(opx::BlockDescriptor& descriptor,
                 std::uint8_t prefix) noexcept {
    for (std::size_t i = 0; i < sizeof(descriptor.uuid); ++i) {
        descriptor.uuid[i] = static_cast<std::uint8_t>(prefix + i);
    }
}

std::array<std::uint8_t, 16> uuid(std::uint8_t prefix) {
    std::array<std::uint8_t, 16> value{};
    for (std::size_t i = 0; i < value.size(); ++i) {
        value[i] = static_cast<std::uint8_t>(prefix + i);
    }
    return value;
}

opx::CrsBlock make_crs() {
    opx::CrsBlock crs;
    crs.local_engineering_crs_name = "quality-test-crs";
    crs.coordinate_model.unit_name = "metre";
    crs.coordinate_model.scale_x = opx::RationalScale{1, 1};
    crs.coordinate_model.scale_y = opx::RationalScale{1, 1};
    crs.coordinate_model.scale_z = opx::RationalScale{1, 1};
    return crs;
}

opx::MetadataBlock make_metadata() {
    opx::MetadataBlock metadata;
    metadata.set_string("format.name", "OPX");
    metadata.set_string("test.name", "quality");
    return metadata;
}

opx::QualityBlock make_quality_block() {
    opx::QualityBlock block;
    opx::QualityRecord dataset_quality;
    dataset_quality.target_kind = opx::QualityTargetKind::Dataset;
    dataset_quality.covariance_type = opx::CovarianceType::Scalar;
    dataset_quality.values = {0.0025};
    dataset_quality.unit = "m^2";
    dataset_quality.confidence_level = 0.95;
    block.records.push_back(std::move(dataset_quality));

    opx::QualityRecord tile_quality;
    tile_quality.target_kind = opx::QualityTargetKind::PointTile;
    tile_quality.target_uuid = uuid(0x44U);
    tile_quality.covariance_type = opx::CovarianceType::Diagonal3;
    tile_quality.values = {0.01, 0.01, 0.04};
    tile_quality.unit = "m^2";
    block.records.push_back(std::move(tile_quality));
    return block;
}

std::string serialize_quality(const opx::QualityBlock& block) {
    std::ostringstream output(std::ios::out | std::ios::binary);
    opx::write_quality_block(output, block);
    return output.str();
}

opx::QualityBlock deserialize_quality(const std::string& bytes) {
    std::istringstream input(bytes, std::ios::in | std::ios::binary);
    return opx::read_quality_block(
        input, static_cast<std::uint64_t>(bytes.size()));
}

opx::RootDirectory make_directory_with_point_tile(
    const std::array<std::uint8_t, 16>& point_tile_uuid) {
    opx::RootDirectory directory;
    opx::BlockDescriptor descriptor = opx::make_block_descriptor(
        opx::BlockType::PointTile, 1024, 256);
    std::copy(point_tile_uuid.begin(), point_tile_uuid.end(),
              descriptor.uuid);
    directory.descriptors.push_back(descriptor);
    return directory;
}

void write_dataset_with_quality(const std::filesystem::path& path) {
    std::filesystem::remove(path);
    const opx::CrsBlock crs = make_crs();
    const opx::MetadataBlock metadata = make_metadata();
    opx::QualityBlock quality = make_quality_block();
    quality.records.pop_back();

    constexpr std::uint32_t descriptor_count = 3;
    const std::uint64_t root_offset = opx::kSuperblockSerializedSize;
    const std::uint64_t crs_offset =
        root_offset + opx::root_directory_serialized_size(descriptor_count);
    const std::uint64_t crs_size = opx::crs_block_serialized_size(crs);
    const std::uint64_t metadata_offset = align_up_to_8(crs_offset + crs_size);
    const std::uint64_t metadata_size =
        opx::metadata_block_serialized_size(metadata);
    const std::uint64_t quality_offset =
        align_up_to_8(metadata_offset + metadata_size);
    const std::uint64_t quality_size =
        opx::quality_block_serialized_size(quality);
    const std::uint64_t file_size =
        align_up_to_8(quality_offset + quality_size);

    opx::OpxSuperblock superblock = opx::make_default_superblock(file_size);
    superblock.root_directory_offset = root_offset;
    superblock.metadata_offset = metadata_offset;
    superblock.feature_flags = opx::kFeatureRequiresMetadataBlock |
                               opx::kFeatureRequiresCrsBlock;

    opx::RootDirectory directory;
    opx::BlockDescriptor crs_descriptor = opx::make_block_descriptor(
        opx::BlockType::Crs, crs_offset, crs_size, opx::kBlockFlagRequired);
    assign_uuid(crs_descriptor, 0xA0U);
    directory.descriptors.push_back(crs_descriptor);
    opx::BlockDescriptor metadata_descriptor = opx::make_block_descriptor(
        opx::BlockType::Metadata, metadata_offset, metadata_size,
        opx::kBlockFlagRequired);
    assign_uuid(metadata_descriptor, 0xB0U);
    directory.descriptors.push_back(metadata_descriptor);
    opx::BlockDescriptor quality_descriptor = opx::make_block_descriptor(
        opx::BlockType::Quality, quality_offset, quality_size);
    assign_uuid(quality_descriptor, 0xC0U);
    directory.descriptors.push_back(quality_descriptor);

    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    opx::write_superblock(output, superblock);
    opx::write_root_directory(output, directory);
    write_zero_padding_to(output,
                          root_offset +
                              opx::root_directory_serialized_size(directory),
                          crs_offset);
    opx::write_crs_block(output, crs);
    write_zero_padding_to(output, crs_offset + crs_size, metadata_offset);
    opx::write_metadata_block(output, metadata);
    write_zero_padding_to(output, metadata_offset + metadata_size,
                          quality_offset);
    opx::write_quality_block(output, quality);
    write_zero_padding_to(output, quality_offset + quality_size, file_size);
}

void test_roundtrip(TestContext& context) {
    const opx::QualityBlock decoded =
        deserialize_quality(serialize_quality(make_quality_block()));
    context.expect(decoded.records.size() == 2,
                   "Quality record count round-trips");
    context.expect(decoded.records.front().values.front() == 0.0025,
                   "Quality scalar value round-trips");
    context.expect(decoded.records.back().values.size() == 3,
                   "Quality diagonal covariance round-trips");
}

void test_validation_failures(TestContext& context) {
    opx::QualityBlock block = make_quality_block();
    block.records.front().values.front() = -1.0;
    context.expect(!opx::validate_quality_block(block).ok(),
                   "negative scalar quality fails validation");

    block = make_quality_block();
    block.records.back().values.pop_back();
    context.expect(!opx::validate_quality_block(block).ok(),
                   "wrong covariance value count fails validation");

    block = make_quality_block();
    const opx::RootDirectory empty_directory;
    context.expect(!opx::validate_quality_block(block, &empty_directory).ok(),
                   "missing PointTile UUID reference fails validation");

    const opx::RootDirectory matching_directory =
        make_directory_with_point_tile(uuid(0x44U));
    context.expect(opx::validate_quality_block(block, &matching_directory).ok(),
                   "matching PointTile UUID reference validates");
}

void test_truncated_payload(TestContext& context) {
    std::string bytes = serialize_quality(make_quality_block());
    bytes.pop_back();
    bool threw = false;
    try {
        (void)deserialize_quality(bytes);
    } catch (const std::exception&) {
        threw = true;
    }
    context.expect(threw, "truncated Quality payload fails");
}

void test_dataset_reads_quality(TestContext& context) {
    const std::filesystem::path path =
        std::filesystem::current_path() / "opx-quality.opx";
    write_dataset_with_quality(path);
    const opx::Dataset dataset = opx::open_dataset(path);
    context.expect(dataset.quality_blocks().size() == 1,
                   "Dataset reads Quality blocks");
    context.expect(!dataset.quality_blocks().empty() &&
                       dataset.quality_blocks()
                               .front()
                               .records.front()
                               .confidence_level.has_value(),
                   "Dataset exposes Quality contents");
    std::filesystem::remove(path);
}

} // namespace

int main() {
    TestContext context;
    try {
        test_roundtrip(context);
        test_validation_failures(context);
        test_truncated_payload(context);
        test_dataset_reads_quality(context);
    } catch (const std::exception& error) {
        std::cerr << "Unhandled exception: " << error.what() << '\n';
        return 1;
    }
    if (context.failures != 0) {
        std::cerr << context.failures << " test failure(s)\n";
        return 1;
    }
    std::cout << "All Quality tests passed\n";
    return 0;
}

