#include <opx/opx.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iostream>
#include <sstream>
#include <string>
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

std::vector<std::uint8_t> f64_bytes(const std::vector<double>& values) {
    std::ostringstream output(std::ios::out | std::ios::binary);
    for (const double value : values) {
        opx::io::write_f64_le(output, value);
    }
    const std::string bytes = output.str();
    return std::vector<std::uint8_t>(bytes.begin(), bytes.end());
}

opx::SensorObservationStream make_f64_stream(
    opx::SensorStreamKind kind,
    const std::vector<double>& values) {
    opx::SensorObservationStream stream;
    stream.kind = kind;
    stream.type = opx::SensorStreamType::Float64;
    stream.scale = opx::RationalScale{1, 1};
    stream.data = f64_bytes(values);
    return stream;
}

opx::SensorObservationBlock make_sensor_block() {
    opx::SensorObservationBlock block;
    block.sensor_id = 7;
    block.station_id = 3;
    block.representation = opx::SensorRepresentation::Spherical;
    block.observation_count = 3;
    block.streams.push_back(make_f64_stream(
        opx::SensorStreamKind::HorizontalAngle, {0.0, 0.1, 0.2}));
    block.streams.push_back(make_f64_stream(
        opx::SensorStreamKind::VerticalAngle, {0.0, 0.01, 0.02}));
    block.streams.push_back(make_f64_stream(
        opx::SensorStreamKind::SlopeDistance, {10.0, 11.0, 12.0}));
    return block;
}

opx::SensorObservationBlock make_dataset_sensor_block() {
    opx::SensorObservationBlock block;
    block.sensor_id = 9;
    block.representation = opx::SensorRepresentation::SensorNative;
    block.observation_count = 0;
    return block;
}

std::string serialize_sensor(const opx::SensorObservationBlock& block) {
    std::ostringstream output(std::ios::out | std::ios::binary);
    opx::write_sensor_observation_block(output, block);
    return output.str();
}

opx::SensorObservationBlock deserialize_sensor(const std::string& bytes) {
    std::istringstream input(bytes, std::ios::in | std::ios::binary);
    return opx::read_sensor_observation_block(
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

opx::CrsBlock make_crs() {
    opx::CrsBlock crs;
    crs.local_engineering_crs_name = "sensor-test-crs";
    crs.coordinate_model.unit_name = "metre";
    crs.coordinate_model.scale_x = opx::RationalScale{1, 1};
    crs.coordinate_model.scale_y = opx::RationalScale{1, 1};
    crs.coordinate_model.scale_z = opx::RationalScale{1, 1};
    return crs;
}

opx::MetadataBlock make_metadata() {
    opx::MetadataBlock metadata;
    metadata.set_string("format.name", "OPX");
    metadata.set_string("test.name", "sensor-observation");
    return metadata;
}

void write_dataset_with_sensor(const std::filesystem::path& path) {
    std::filesystem::remove(path);
    const opx::CrsBlock crs = make_crs();
    const opx::MetadataBlock metadata = make_metadata();
    const opx::SensorObservationBlock sensor = make_dataset_sensor_block();

    constexpr std::uint32_t descriptor_count = 3;
    const std::uint64_t root_offset = opx::kSuperblockSerializedSize;
    const std::uint64_t crs_offset =
        root_offset + opx::root_directory_serialized_size(descriptor_count);
    const std::uint64_t crs_size = opx::crs_block_serialized_size(crs);
    const std::uint64_t metadata_offset = align_up_to_8(crs_offset + crs_size);
    const std::uint64_t metadata_size =
        opx::metadata_block_serialized_size(metadata);
    const std::uint64_t sensor_offset =
        align_up_to_8(metadata_offset + metadata_size);
    const std::uint64_t sensor_size =
        opx::sensor_observation_block_serialized_size(sensor);
    const std::uint64_t file_size =
        align_up_to_8(sensor_offset + sensor_size);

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
    opx::BlockDescriptor sensor_descriptor = opx::make_block_descriptor(
        opx::BlockType::SensorObservation, sensor_offset, sensor_size);
    assign_uuid(sensor_descriptor, 0xC0U);
    directory.descriptors.push_back(sensor_descriptor);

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
                          sensor_offset);
    opx::write_sensor_observation_block(output, sensor);
    write_zero_padding_to(output, sensor_offset + sensor_size, file_size);
}

void test_roundtrip(TestContext& context) {
    const opx::SensorObservationBlock decoded =
        deserialize_sensor(serialize_sensor(make_sensor_block()));
    context.expect(decoded.streams.size() == 3,
                   "SensorObservation stream count round-trips");
    context.expect(decoded.observation_count == 3,
                   "SensorObservation observation count round-trips");
    context.expect(decoded.streams.back().data == f64_bytes({10.0, 11.0, 12.0}),
                   "SensorObservation stream data round-trips");
}

void test_validation_failures(TestContext& context) {
    opx::SensorObservationBlock block = make_sensor_block();
    block.streams.pop_back();
    context.expect(!opx::validate_sensor_observation_block(block).ok(),
                   "missing spherical distance stream fails validation");

    block = make_sensor_block();
    block.streams.front().scale.denominator = 0;
    context.expect(!opx::validate_sensor_observation_block(block).ok(),
                   "zero sensor stream scale denominator fails validation");

    block = make_sensor_block();
    block.streams.back().data = f64_bytes({10.0, -1.0, 12.0});
    context.expect(!opx::validate_sensor_observation_block(block).ok(),
                   "negative distance stream value fails validation");

    block = make_sensor_block();
    block.linked_point_tile_uuid = uuid(0x66U);
    const opx::RootDirectory empty_directory;
    context.expect(!opx::validate_sensor_observation_block(
                       block, &empty_directory)
                        .ok(),
                   "missing linked PointTile UUID fails validation");
    const opx::RootDirectory matching_directory =
        make_directory_with_point_tile(uuid(0x66U));
    context.expect(opx::validate_sensor_observation_block(
                       block, &matching_directory)
                       .ok(),
                   "matching linked PointTile UUID validates");
}

void test_truncated_payload(TestContext& context) {
    std::string bytes = serialize_sensor(make_sensor_block());
    bytes.pop_back();
    bool threw = false;
    try {
        (void)deserialize_sensor(bytes);
    } catch (const std::exception&) {
        threw = true;
    }
    context.expect(threw, "truncated SensorObservation payload fails");
}

void test_dataset_reads_sensor_observations(TestContext& context) {
    const std::filesystem::path path =
        std::filesystem::current_path() / "opx-sensor-observation.opx";
    write_dataset_with_sensor(path);
    const opx::Dataset dataset = opx::open_dataset(path);
    context.expect(dataset.sensor_observation_blocks().size() == 1,
                   "Dataset reads SensorObservation blocks");
    context.expect(!dataset.sensor_observation_blocks().empty() &&
                       dataset.sensor_observation_blocks()
                               .front()
                               .sensor_id == 9,
                   "Dataset exposes SensorObservation contents");
    std::filesystem::remove(path);
}

} // namespace

int main() {
    TestContext context;
    try {
        test_roundtrip(context);
        test_validation_failures(context);
        test_truncated_payload(context);
        test_dataset_reads_sensor_observations(context);
    } catch (const std::exception& error) {
        std::cerr << "Unhandled exception: " << error.what() << '\n';
        return 1;
    }
    if (context.failures != 0) {
        std::cerr << context.failures << " test failure(s)\n";
        return 1;
    }
    std::cout << "All SensorObservation tests passed\n";
    return 0;
}

