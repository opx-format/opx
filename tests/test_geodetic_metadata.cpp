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

opx::MetadataValue metadata_string(std::string value) {
    opx::MetadataValue metadata_value;
    metadata_value.type = opx::MetadataValueType::String;
    metadata_value.string_value = std::move(value);
    return metadata_value;
}

opx::CrsBlock make_crs() {
    opx::CrsBlock crs;
    crs.epsg_code = 32633;
    crs.coordinate_model.unit_name = "metre";
    crs.coordinate_model.scale_x = opx::RationalScale{1, 1000000};
    crs.coordinate_model.scale_y = opx::RationalScale{1, 1000000};
    crs.coordinate_model.scale_z = opx::RationalScale{1, 1000000};
    return crs;
}

opx::MetadataBlock make_metadata() {
    opx::MetadataBlock metadata;
    metadata.set_string("format.name", "OPX");
    metadata.set_string("test.name", "geodetic");
    return metadata;
}

opx::GeodeticMetadataBlock make_geodetic_block() {
    opx::GeodeticMetadataBlock block;
    opx::GeodeticMetadataRecord record;
    record.record_id = 1;
    record.scope = opx::GeodeticMetadataScope::Dataset;
    record.name = "dataset vertical datum";
    record.vertical_datum_name = "DVR90";
    record.vertical_datum_authority = "EPSG";
    record.vertical_datum_code = "5799";
    record.geoid_model_name = "sample geoid";
    record.geoid_model_version = "2026.0";
    record.geoid_model_authority = "OPX";
    record.geoid_model_uri = "https://example.invalid/geoid";
    record.coordinate_epoch = 2026.25;
    record.vertical_deflection_present = true;
    record.deflection_xi_arcsec = 0.12;
    record.deflection_eta_arcsec = -0.05;
    record.metadata.push_back(
        opx::MetadataEntry{"source", metadata_string("test")});
    block.records.push_back(std::move(record));
    return block;
}

std::string serialize_geodetic(const opx::GeodeticMetadataBlock& block) {
    std::ostringstream output(std::ios::out | std::ios::binary);
    opx::write_geodetic_metadata_block(output, block);
    return output.str();
}

opx::GeodeticMetadataBlock deserialize_geodetic(const std::string& bytes) {
    std::istringstream input(bytes, std::ios::in | std::ios::binary);
    return opx::read_geodetic_metadata_block(
        input, static_cast<std::uint64_t>(bytes.size()));
}

void write_dataset_with_geodetic(const std::filesystem::path& path) {
    std::filesystem::remove(path);
    const opx::CrsBlock crs = make_crs();
    const opx::MetadataBlock metadata = make_metadata();
    const opx::GeodeticMetadataBlock geodetic = make_geodetic_block();

    constexpr std::uint32_t descriptor_count = 3;
    const std::uint64_t root_offset = opx::kSuperblockSerializedSize;
    const std::uint64_t crs_offset =
        root_offset + opx::root_directory_serialized_size(descriptor_count);
    const std::uint64_t crs_size = opx::crs_block_serialized_size(crs);
    const std::uint64_t metadata_offset = align_up_to_8(crs_offset + crs_size);
    const std::uint64_t metadata_size =
        opx::metadata_block_serialized_size(metadata);
    const std::uint64_t geodetic_offset =
        align_up_to_8(metadata_offset + metadata_size);
    const std::uint64_t geodetic_size =
        opx::geodetic_metadata_block_serialized_size(geodetic);
    const std::uint64_t file_size =
        align_up_to_8(geodetic_offset + geodetic_size);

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
    opx::BlockDescriptor geodetic_descriptor = opx::make_block_descriptor(
        opx::BlockType::GeodeticMetadata, geodetic_offset, geodetic_size);
    assign_uuid(geodetic_descriptor, 0xC0U);
    directory.descriptors.push_back(geodetic_descriptor);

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
                          geodetic_offset);
    opx::write_geodetic_metadata_block(output, geodetic);
    write_zero_padding_to(output, geodetic_offset + geodetic_size, file_size);
}

void test_roundtrip(TestContext& context) {
    const opx::GeodeticMetadataBlock decoded =
        deserialize_geodetic(serialize_geodetic(make_geodetic_block()));
    context.expect(decoded.records.size() == 1,
                   "GeodeticMetadata record count round-trips");
    context.expect(decoded.records.front().vertical_datum_code == "5799",
                   "vertical datum code round-trips");
    context.expect(decoded.records.front().coordinate_epoch &&
                       *decoded.records.front().coordinate_epoch == 2026.25,
                   "coordinate epoch round-trips");
}

void test_validation_failures(TestContext& context) {
    opx::GeodeticMetadataBlock block = make_geodetic_block();
    block.records.push_back(block.records.front());
    context.expect(!opx::validate_geodetic_metadata_block(block).ok(),
                   "duplicate GeodeticMetadata record id fails validation");

    block = make_geodetic_block();
    block.records.front().name.clear();
    context.expect(!opx::validate_geodetic_metadata_block(block).ok(),
                   "empty GeodeticMetadata record name fails validation");

    block = make_geodetic_block();
    block.records.front().coordinate_epoch =
        std::numeric_limits<double>::infinity();
    context.expect(!opx::validate_geodetic_metadata_block(block).ok(),
                   "non-finite coordinate epoch fails validation");
}

void test_truncated_payload(TestContext& context) {
    std::string bytes = serialize_geodetic(make_geodetic_block());
    bytes.pop_back();
    bool threw = false;
    try {
        (void)deserialize_geodetic(bytes);
    } catch (const std::exception&) {
        threw = true;
    }
    context.expect(threw, "truncated GeodeticMetadata payload fails");
}

void test_dataset_reads_geodetic_metadata(TestContext& context) {
    const std::filesystem::path path =
        std::filesystem::current_path() / "opx-geodetic-metadata.opx";
    write_dataset_with_geodetic(path);
    const opx::Dataset dataset = opx::open_dataset(path);
    context.expect(dataset.geodetic_metadata_blocks().size() == 1,
                   "Dataset reads GeodeticMetadata blocks");
    context.expect(!dataset.geodetic_metadata_blocks().empty() &&
                       dataset.geodetic_metadata_blocks()
                               .front()
                               .records.front()
                               .geoid_model_name == "sample geoid",
                   "Dataset exposes GeodeticMetadata contents");
    std::filesystem::remove(path);
}

} // namespace

int main() {
    TestContext context;
    try {
        test_roundtrip(context);
        test_validation_failures(context);
        test_truncated_payload(context);
        test_dataset_reads_geodetic_metadata(context);
    } catch (const std::exception& error) {
        std::cerr << "Unhandled exception: " << error.what() << '\n';
        return 1;
    }
    if (context.failures != 0) {
        std::cerr << context.failures << " test failure(s)\n";
        return 1;
    }
    std::cout << "All GeodeticMetadata tests passed\n";
    return 0;
}

