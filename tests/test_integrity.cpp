#include <opx/opx.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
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

std::array<std::uint8_t, 16> uuid(std::uint8_t seed) {
    std::array<std::uint8_t, 16> value{};
    for (std::size_t i = 0; i < value.size(); ++i) {
        value[i] = static_cast<std::uint8_t>(seed + i);
    }
    return value;
}

void assign_uuid(opx::BlockDescriptor& descriptor,
                 const std::array<std::uint8_t, 16>& value) {
    std::copy(value.begin(), value.end(), descriptor.uuid);
}

std::string serialize_integrity(const opx::IntegrityBlock& block) {
    std::ostringstream output(std::ios::out | std::ios::binary);
    opx::write_integrity_block(output, block);
    return output.str();
}

opx::IntegrityBlock deserialize_integrity(const std::string& bytes) {
    std::istringstream input(bytes, std::ios::in | std::ios::binary);
    return opx::read_integrity_block(
        input, static_cast<std::uint64_t>(bytes.size()));
}

opx::RootDirectory make_directory(
    const std::array<std::uint8_t, 16>& block_uuid) {
    opx::RootDirectory directory;
    opx::BlockDescriptor descriptor = opx::make_block_descriptor(
        opx::BlockType::Metadata, 128, 4);
    assign_uuid(descriptor, block_uuid);
    directory.descriptors.push_back(descriptor);
    return directory;
}

void test_crc32_known_vector(TestContext& context) {
    const std::string text = "123456789";
    const std::vector<std::uint8_t> bytes(text.begin(), text.end());
    context.expect(opx::crc32_bytes(bytes) == 0xcbf43926U,
                   "CRC32 known vector matches");
}

void test_crc32_streaming(TestContext& context) {
    const std::filesystem::path path =
        std::filesystem::current_path() / "opx-integrity-crc32.bin";
    std::vector<std::uint8_t> bytes(200'000);
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        bytes[i] = static_cast<std::uint8_t>((i * 37U) & 0xffU);
    }
    {
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        output.write(reinterpret_cast<const char*>(bytes.data()),
                     static_cast<std::streamsize>(bytes.size()));
    }
    const std::uint32_t expected = opx::crc32_bytes(bytes);
    {
        std::ifstream input(path, std::ios::binary);
        context.expect(opx::crc32_stream(input, bytes.size()) == expected,
                       "streamed CRC32 matches byte-vector CRC32");
    }
    context.expect(opx::crc32_file(path) == expected,
                   "file CRC32 matches byte-vector CRC32");
    std::filesystem::remove(path);
}

void test_integrity_roundtrip(TestContext& context) {
    const auto id = uuid(0xA0);
    const opx::RootDirectory directory = make_directory(id);
    const std::vector<std::uint8_t> payload{1, 2, 3, 4};
    const std::map<std::array<std::uint8_t, 16>, std::vector<std::uint8_t>>
        payloads{{id, payload}};
    const opx::IntegrityBlock block =
        opx::make_integrity_block(directory, payloads);
    const opx::IntegrityBlock decoded =
        deserialize_integrity(serialize_integrity(block));
    context.expect(decoded.entries.size() == 1,
                   "IntegrityBlock entry count round-trips");
    context.expect(decoded.entries.front().checksum ==
                       opx::crc32_bytes(payload),
                   "IntegrityBlock CRC round-trips");
}

void test_validation_failures(TestContext& context) {
    const auto id = uuid(0xA0);
    const opx::RootDirectory directory = make_directory(id);
    const std::vector<std::uint8_t> payload{1, 2, 3, 4};
    std::map<std::array<std::uint8_t, 16>, std::vector<std::uint8_t>>
        payloads{{id, payload}};
    opx::IntegrityBlock block = opx::make_integrity_block(directory,
                                                          payloads);

    opx::IntegrityBlock mismatch = block;
    mismatch.entries.front().checksum ^= 1U;
    context.expect(!opx::validate_integrity_block(
                       mismatch, &directory, &payloads)
                        .ok(),
                   "checksum mismatch fails validation");

    opx::IntegrityBlock missing = block;
    missing.entries.front().block_uuid = uuid(0xB0);
    context.expect(!opx::validate_integrity_block(
                       missing, &directory, &payloads)
                        .ok(),
                   "missing referenced block fails validation");

    opx::IntegrityBlock duplicate = block;
    duplicate.entries.push_back(duplicate.entries.front());
    context.expect(!opx::validate_integrity_block(
                       duplicate, &directory, &payloads)
                        .ok(),
                   "duplicate integrity entry fails validation");
}

void test_truncated_payload(TestContext& context) {
    const auto id = uuid(0xA0);
    const opx::RootDirectory directory = make_directory(id);
    const std::vector<std::uint8_t> payload{1, 2, 3, 4};
    const std::map<std::array<std::uint8_t, 16>, std::vector<std::uint8_t>>
        payloads{{id, payload}};
    std::string bytes =
        serialize_integrity(opx::make_integrity_block(directory, payloads));
    bytes.pop_back();
    bool threw = false;
    try {
        (void)deserialize_integrity(bytes);
    } catch (const std::exception&) {
        threw = true;
    }
    context.expect(threw, "truncated Integrity payload fails");
}

void test_rewrite_with_integrity(TestContext& context) {
    const std::filesystem::path input =
        std::filesystem::current_path() / "opx-integrity-input.opx";
    const std::filesystem::path output =
        std::filesystem::current_path() / "opx-integrity-output.opx";

    opx::DatasetBuilderOptions options;
    options.output_path = input;
    options.tiles_per_axis = 1;
    options.with_integrity = true;
    options.crs.local_engineering_crs_name = "integrity-test";
    options.crs.coordinate_model.unit_name = "unit";
    options.crs.coordinate_model.scale_x = opx::RationalScale{1, 1};
    options.crs.coordinate_model.scale_y = opx::RationalScale{1, 1};
    options.crs.coordinate_model.scale_z = opx::RationalScale{1, 1};
    options.metadata.set_string("format.name", "OPX");
    options.metadata.set_string("generator.name", "test-integrity");
    options.metadata.set_string("project.name", "integrity");

    opx::BuildPoint point;
    point.x = 1;
    point.y = 2;
    point.z = 3;
    point.classification = 2;
    opx::DatasetBuilder builder(options);
    builder.add_point(point);
    (void)builder.write();

    const opx::Dataset before = opx::open_dataset(input);
    context.expect(!before.integrity_blocks().empty(),
                   "sample with integrity validates");
    opx::rewrite_dataset_preserving_unknown_blocks(input, output);
    const opx::Dataset after = opx::open_dataset(output);
    context.expect(!after.integrity_blocks().empty(),
                   "rewrite with integrity validates");

    std::filesystem::remove(input);
    std::filesystem::remove(output);
}

} // namespace

int main() {
    TestContext context;
    try {
        test_crc32_known_vector(context);
        test_crc32_streaming(context);
        test_integrity_roundtrip(context);
        test_validation_failures(context);
        test_truncated_payload(context);
        test_rewrite_with_integrity(context);
    } catch (const std::exception& error) {
        std::cerr << "Unhandled exception: " << error.what() << '\n';
        return 1;
    }
    if (context.failures != 0) {
        std::cerr << context.failures << " test failure(s)\n";
        return 1;
    }
    std::cout << "All Integrity tests passed\n";
    return 0;
}
