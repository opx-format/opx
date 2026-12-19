#include <opx/opx.hpp>

#include <cstddef>
#include <cstdint>
#include <exception>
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

constexpr std::uint64_t kDirectoryOffset = opx::kSuperblockSerializedSize;

std::string serialize(const opx::RootDirectory& directory) {
    std::ostringstream output(std::ios::out | std::ios::binary);
    opx::write_root_directory(output, directory);
    return output.str();
}

opx::RootDirectory deserialize(const std::string& bytes) {
    std::istringstream input(bytes, std::ios::in | std::ios::binary);
    return opx::read_root_directory(input,
                                    static_cast<std::uint64_t>(bytes.size()),
                                    0);
}

opx::OpxSuperblock make_superblock_for_directory(
    const opx::RootDirectory& directory,
    std::uint64_t file_size) {
    opx::OpxSuperblock superblock = opx::make_default_superblock(file_size);
    superblock.root_directory_offset = kDirectoryOffset;
    if (!directory.descriptors.empty()) {
        superblock.metadata_offset = directory.descriptors.front().payload_offset;
    }
    return superblock;
}

opx::BlockDescriptor make_metadata_descriptor(std::uint64_t payload_offset,
                                              std::uint64_t payload_size) {
    opx::BlockDescriptor descriptor = opx::make_block_descriptor(
        opx::BlockType::Metadata,
        payload_offset,
        payload_size,
        opx::kBlockFlagRequired);
    for (std::size_t i = 0; i < sizeof(descriptor.uuid); ++i) {
        descriptor.uuid[i] = static_cast<std::uint8_t>(i + 1U);
    }
    return descriptor;
}

opx::ValidationResult validate_directory(
    const opx::RootDirectory& directory,
    std::uint64_t file_size) {
    const opx::OpxSuperblock superblock =
        make_superblock_for_directory(directory, file_size);
    return opx::validate_root_directory(directory, superblock,
                                        kDirectoryOffset);
}

bool throws_directory_read_error(const std::string& bytes) {
    try {
        (void)deserialize(bytes);
    } catch (const opx::io::BinaryIoError&) {
        return true;
    } catch (const opx::OpxFormatError&) {
        return true;
    }
    return false;
}

void test_empty_directory(TestContext& context) {
    opx::RootDirectory directory;
    const std::uint64_t file_size =
        kDirectoryOffset + opx::root_directory_serialized_size(directory);
    const opx::ValidationResult result =
        validate_directory(directory, file_size);
    context.expect(result.ok(), "empty RootDirectory is valid");

    const std::string bytes = serialize(directory);
    context.expect(bytes.size() == opx::kRootDirectoryHeaderSize,
                   "empty RootDirectory has stable serialized size");
    const opx::RootDirectory decoded = deserialize(bytes);
    context.expect(decoded.descriptors.empty(),
                   "empty RootDirectory round-trips");
}

void test_valid_directory_with_metadata_block(TestContext& context) {
    opx::RootDirectory directory;
    const std::uint64_t payload_offset =
        kDirectoryOffset + opx::root_directory_serialized_size(1);
    directory.descriptors.push_back(make_metadata_descriptor(payload_offset, 16));
    const std::uint64_t file_size = payload_offset + 16;

    const opx::ValidationResult result =
        validate_directory(directory, file_size);
    context.expect(result.ok(), "metadata block directory is valid");

    const std::string bytes = serialize(directory);
    context.expect(bytes.size() ==
                       opx::root_directory_serialized_size(directory),
                   "RootDirectory serialized size includes descriptors");
    const opx::RootDirectory decoded = deserialize(bytes);
    context.expect(decoded.descriptors.size() == 1,
                   "metadata descriptor round-trips");
    context.expect(decoded.descriptors[0].block_type ==
                       opx::block_type_value(opx::BlockType::Metadata),
                   "metadata block type round-trips");
}

void test_uint64_payload_range_round_trips(TestContext& context) {
    constexpr std::uint64_t payload_offset =
        5ULL * 1024ULL * 1024ULL * 1024ULL + 128ULL;
    constexpr std::uint64_t payload_size =
        4ULL * 1024ULL * 1024ULL * 1024ULL + 64ULL;

    opx::RootDirectory directory;
    directory.descriptors.push_back(
        make_metadata_descriptor(payload_offset, payload_size));
    const std::uint64_t file_size = payload_offset + payload_size;

    const opx::ValidationResult result =
        validate_directory(directory, file_size);
    context.expect(result.ok(),
                   "RootDirectory accepts block ranges beyond 4 GiB");

    const opx::RootDirectory decoded = deserialize(serialize(directory));
    context.expect(decoded.descriptors.size() == 1,
                   "large descriptor round-trips");
    context.expect(decoded.descriptors[0].payload_offset == payload_offset,
                   "payload_offset preserves uint64 value");
    context.expect(decoded.descriptors[0].payload_size == payload_size,
                   "payload_size preserves uint64 value");
}

void test_unknown_optional_block(TestContext& context) {
    opx::RootDirectory directory;
    const std::uint64_t payload_offset =
        kDirectoryOffset + opx::root_directory_serialized_size(1);
    opx::BlockDescriptor descriptor{};
    descriptor.block_type = 0x9000U;
    descriptor.version_major = 1;
    descriptor.payload_offset = payload_offset;
    descriptor.payload_size = 8;
    directory.descriptors.push_back(descriptor);

    const opx::ValidationResult result =
        validate_directory(directory, payload_offset + 8);
    context.expect(result.ok(), "unknown optional block type is allowed");
}

void test_unknown_required_block(TestContext& context) {
    opx::RootDirectory directory;
    const std::uint64_t payload_offset =
        kDirectoryOffset + opx::root_directory_serialized_size(1);
    opx::BlockDescriptor descriptor{};
    descriptor.block_type = 0x9000U;
    descriptor.version_major = 1;
    descriptor.payload_offset = payload_offset;
    descriptor.payload_size = 8;
    descriptor.flags = opx::kBlockFlagRequired;
    directory.descriptors.push_back(descriptor);

    const opx::ValidationResult result =
        validate_directory(directory, payload_offset + 8);
    context.expect(!result.ok(), "unknown required block type is rejected");
}

void test_overlapping_block_ranges(TestContext& context) {
    opx::RootDirectory directory;
    const std::uint64_t payload_offset =
        kDirectoryOffset + opx::root_directory_serialized_size(2);
    directory.descriptors.push_back(make_metadata_descriptor(payload_offset, 32));

    opx::BlockDescriptor descriptor = opx::make_block_descriptor(
        opx::BlockType::Crs, payload_offset + 16, 16);
    directory.descriptors.push_back(descriptor);

    const opx::ValidationResult result =
        validate_directory(directory, payload_offset + 48);
    context.expect(!result.ok(), "overlapping block ranges are rejected");
}

void test_block_range_beyond_eof(TestContext& context) {
    opx::RootDirectory directory;
    const std::uint64_t payload_offset =
        kDirectoryOffset + opx::root_directory_serialized_size(1);
    directory.descriptors.push_back(make_metadata_descriptor(payload_offset, 64));

    const opx::ValidationResult result =
        validate_directory(directory, payload_offset + 8);
    context.expect(!result.ok(), "block range beyond EOF is rejected");
}

void test_unaligned_block_offset(TestContext& context) {
    opx::RootDirectory directory;
    const std::uint64_t payload_offset =
        kDirectoryOffset + opx::root_directory_serialized_size(1) + 1;
    directory.descriptors.push_back(make_metadata_descriptor(payload_offset, 8));

    const opx::ValidationResult result =
        validate_directory(directory, payload_offset + 8);
    context.expect(!result.ok(), "unaligned block payload offset is rejected");
}

void test_invalid_directory_offset(TestContext& context) {
    opx::RootDirectory directory;
    const std::uint64_t payload_offset =
        kDirectoryOffset + opx::root_directory_serialized_size(1);
    directory.descriptors.push_back(make_metadata_descriptor(payload_offset, 8));

    opx::OpxSuperblock superblock =
        make_superblock_for_directory(directory, payload_offset + 8);
    superblock.root_directory_offset = kDirectoryOffset + 4;

    const opx::ValidationResult result = opx::validate_root_directory(
        directory, superblock, superblock.root_directory_offset);
    context.expect(!result.ok(), "invalid directory offset is rejected");
}

void test_truncated_directory(TestContext& context) {
    const std::string bytes = serialize(opx::RootDirectory{}).substr(0, 10);
    context.expect(throws_directory_read_error(bytes),
                   "truncated RootDirectory input is rejected");
}

void test_encrypted_reserved_flag(TestContext& context) {
    opx::RootDirectory directory;
    const std::uint64_t payload_offset =
        kDirectoryOffset + opx::root_directory_serialized_size(1);
    opx::BlockDescriptor descriptor =
        make_metadata_descriptor(payload_offset, 8);
    descriptor.flags |= opx::kBlockFlagEncryptedReserved;
    directory.descriptors.push_back(descriptor);

    const opx::ValidationResult result =
        validate_directory(directory, payload_offset + 8);
    context.expect(!result.ok(),
                   "encrypted/reserved descriptor flag is rejected");
}

void test_metadata_required_feature_flag(TestContext& context) {
    opx::RootDirectory directory;
    const std::uint64_t file_size =
        kDirectoryOffset + opx::root_directory_serialized_size(directory);
    opx::OpxSuperblock superblock =
        make_superblock_for_directory(directory, file_size);
    superblock.feature_flags = opx::kFeatureRequiresMetadataBlock;

    const opx::ValidationResult result = opx::validate_root_directory(
        directory, superblock, kDirectoryOffset);
    context.expect(!result.ok(),
                   "metadata-required feature flag requires Metadata block");
}

} // namespace

int main() {
    TestContext context;

    try {
        test_empty_directory(context);
        test_valid_directory_with_metadata_block(context);
        test_uint64_payload_range_round_trips(context);
        test_unknown_optional_block(context);
        test_unknown_required_block(context);
        test_overlapping_block_ranges(context);
        test_block_range_beyond_eof(context);
        test_unaligned_block_offset(context);
        test_invalid_directory_offset(context);
        test_truncated_directory(context);
        test_encrypted_reserved_flag(context);
        test_metadata_required_feature_flag(context);
    } catch (const std::exception& error) {
        std::cerr << "Unhandled exception: " << error.what() << '\n';
        return 1;
    }

    if (context.failures != 0) {
        std::cerr << context.failures << " test failure(s)\n";
        return 1;
    }

    std::cout << "All BlockDirectory tests passed\n";
    return 0;
}
