#include <opx/opx.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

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
                 std::uint8_t seed) noexcept {
    for (std::size_t i = 0; i < sizeof(descriptor.uuid); ++i) {
        descriptor.uuid[i] = static_cast<std::uint8_t>(seed + i);
    }
}

opx::CrsBlock make_crs() {
    opx::CrsBlock crs;
    crs.local_engineering_crs_name = "transform-test-crs";
    crs.coordinate_model.unit_name = "unit";
    crs.coordinate_model.scale_x = opx::RationalScale{1, 1};
    crs.coordinate_model.scale_y = opx::RationalScale{1, 1};
    crs.coordinate_model.scale_z = opx::RationalScale{1, 1};
    return crs;
}

opx::MetadataBlock make_metadata() {
    opx::MetadataBlock metadata;
    metadata.set_string("format.name", "OPX");
    metadata.set_string("generator.name", "test-transform");
    metadata.set_string("project.name", "transform");
    return metadata;
}

opx::TransformRecord make_record(std::uint64_t id,
                                 std::string name,
                                 opx::TransformType type) {
    opx::TransformRecord record;
    record.transform_id = id;
    record.name = std::move(name);
    record.type = type;
    record.source_crs = "source";
    record.target_crs = "target";
    for (std::size_t i = 0; i < record.uuid.size(); ++i) {
        record.uuid[i] = static_cast<std::uint8_t>(id + i);
    }
    if (type == opx::TransformType::Matrix4x4) {
        record.matrix4x4 = {1, 0, 0, 0, 0, 1, 0, 0,
                            0, 0, 1, 0, 1, 2, 3, 1};
    }
    if (type == opx::TransformType::QuaternionTranslation) {
        record.quaternion_translation.qw = 1.0;
        record.quaternion_translation.tx = 1.0;
    }
    if (type == opx::TransformType::Helmert7Parameter) {
        record.helmert7.tx = 0.001;
        record.helmert7.ry = 0.002;
    }
    if (type == opx::TransformType::LocalEngineeringTransform) {
        record.local_engineering.origin = opx::IntVector3{1, 2, 3};
        record.local_engineering.rotation_quaternion = {0, 0, 0, 1};
        record.local_engineering.scale = 1.0;
    }
    if (type == opx::TransformType::StationPose) {
        record.station_pose.station_id = 7;
        record.station_pose.position = opx::IntVector3{10, 20, 30};
        record.station_pose.orientation_quaternion = {0, 0, 0, 1};
    }
    if (type == opx::TransformType::SensorPose) {
        record.sensor_pose.sensor_id = 8;
        record.sensor_pose.station_id = 7;
        record.sensor_pose.position = opx::IntVector3{11, 21, 31};
        record.sensor_pose.orientation_quaternion = {0, 0, 0, 1};
    }
    return record;
}

opx::TransformBlock make_block() {
    opx::TransformBlock block;
    block.transforms.push_back(
        make_record(1, "matrix", opx::TransformType::Matrix4x4));
    block.transforms.push_back(make_record(
        2, "quat", opx::TransformType::QuaternionTranslation));
    block.transforms.push_back(
        make_record(3, "helmert", opx::TransformType::Helmert7Parameter));
    block.transforms.push_back(make_record(
        4, "local", opx::TransformType::LocalEngineeringTransform));
    block.transforms.push_back(
        make_record(5, "station", opx::TransformType::StationPose));
    block.transforms.push_back(
        make_record(6, "sensor", opx::TransformType::SensorPose));
    block.transforms.back().parent_transform_id = 5;
    return block;
}

std::string serialize_transform(const opx::TransformBlock& block) {
    std::ostringstream output(std::ios::out | std::ios::binary);
    opx::write_transform_block(output, block);
    return output.str();
}

opx::TransformBlock deserialize_transform(const std::string& bytes) {
    std::istringstream input(bytes, std::ios::in | std::ios::binary);
    return opx::read_transform_block(
        input, static_cast<std::uint64_t>(bytes.size()));
}

void write_dataset_with_transform(const std::filesystem::path& path) {
    const opx::CrsBlock crs = make_crs();
    const opx::MetadataBlock metadata = make_metadata();
    const opx::TransformBlock transform = make_block();

    constexpr std::uint32_t descriptor_count = 3;
    const std::uint64_t root_offset = opx::kSuperblockSerializedSize;
    const std::uint64_t crs_offset =
        root_offset + opx::root_directory_serialized_size(descriptor_count);
    const std::uint64_t crs_size = opx::crs_block_serialized_size(crs);
    const std::uint64_t metadata_offset =
        align_up_to_8(crs_offset + crs_size);
    const std::uint64_t metadata_size =
        opx::metadata_block_serialized_size(metadata);
    const std::uint64_t transform_offset =
        align_up_to_8(metadata_offset + metadata_size);
    const std::uint64_t transform_size =
        opx::transform_block_serialized_size(transform);
    const std::uint64_t file_size =
        align_up_to_8(transform_offset + transform_size);

    opx::OpxSuperblock superblock = opx::make_default_superblock(file_size);
    superblock.root_directory_offset = root_offset;
    superblock.metadata_offset = metadata_offset;
    superblock.feature_flags = opx::kFeatureRequiresMetadataBlock |
                               opx::kFeatureRequiresCrsBlock;

    opx::RootDirectory directory;
    opx::BlockDescriptor crs_descriptor = opx::make_block_descriptor(
        opx::BlockType::Crs, crs_offset, crs_size, opx::kBlockFlagRequired);
    assign_uuid(crs_descriptor, 0xA0);
    directory.descriptors.push_back(crs_descriptor);
    opx::BlockDescriptor metadata_descriptor = opx::make_block_descriptor(
        opx::BlockType::Metadata,
        metadata_offset,
        metadata_size,
        opx::kBlockFlagRequired);
    assign_uuid(metadata_descriptor, 0xB0);
    directory.descriptors.push_back(metadata_descriptor);
    opx::BlockDescriptor transform_descriptor = opx::make_block_descriptor(
        opx::BlockType::Transform, transform_offset, transform_size);
    assign_uuid(transform_descriptor, 0xC0);
    directory.descriptors.push_back(transform_descriptor);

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
    write_zero_padding_to(output,
                          metadata_offset + metadata_size,
                          transform_offset);
    opx::write_transform_block(output, transform);
    write_zero_padding_to(output, transform_offset + transform_size,
                          file_size);
}

void test_roundtrips(TestContext& context) {
    const opx::TransformBlock decoded =
        deserialize_transform(serialize_transform(make_block()));
    context.expect(decoded.transforms.size() == 6,
                   "all transform record variants round-trip");
    context.expect(decoded.transforms[0].matrix4x4[15] == 1.0,
                   "Matrix4x4 round-trips");
    context.expect(decoded.transforms[1].quaternion_translation.tx == 1.0,
                   "QuaternionTranslation round-trips");
    context.expect(decoded.transforms[2].helmert7.ry == 0.002,
                   "Helmert7Parameter round-trips");
    context.expect(decoded.transforms[3].local_engineering.origin.x == 1,
                   "LocalEngineeringTransform round-trips");
    context.expect(decoded.transforms[4].station_pose.station_id == 7,
                   "StationPose round-trips");
    context.expect(decoded.transforms[5].sensor_pose.sensor_id == 8,
                   "SensorPose round-trips");
}

void test_validation_failures(TestContext& context) {
    opx::TransformBlock block = make_block();
    block.transforms[1].transform_id = block.transforms[0].transform_id;
    context.expect(!opx::validate_transform_block(block).ok(),
                   "duplicate transform ID fails validation");

    block = make_block();
    block.transforms[1].quaternion_translation.qw = 0.0;
    context.expect(!opx::validate_transform_block(block).ok(),
                   "invalid quaternion fails validation");

    block = make_block();
    block.transforms[0].parent_transform_id = 999;
    context.expect(!opx::validate_transform_block(block).ok(),
                   "missing parent fails validation");
}

void test_truncated_payload(TestContext& context) {
    std::string bytes = serialize_transform(make_block());
    bytes.pop_back();
    bool threw = false;
    try {
        (void)deserialize_transform(bytes);
    } catch (const std::exception&) {
        threw = true;
    }
    context.expect(threw, "truncated Transform payload fails");
}

void test_dataset_reads_transforms(TestContext& context) {
    const std::filesystem::path path =
        std::filesystem::current_path() / "opx-transform-dataset.opx";
    write_dataset_with_transform(path);
    const opx::Dataset dataset = opx::open_dataset(path);
    context.expect(dataset.transform_blocks().size() == 1,
                   "Dataset reads Transform blocks");
    std::filesystem::remove(path);
}

} // namespace

int main() {
    TestContext context;
    try {
        test_roundtrips(context);
        test_validation_failures(context);
        test_truncated_payload(context);
        test_dataset_reads_transforms(context);
    } catch (const std::exception& error) {
        std::cerr << "Unhandled exception: " << error.what() << '\n';
        return 1;
    }

    if (context.failures != 0) {
        std::cerr << context.failures << " test failure(s)\n";
        return 1;
    }
    std::cout << "All Transform tests passed\n";
    return 0;
}
