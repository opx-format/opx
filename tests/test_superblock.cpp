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

std::string serialize(const opx::OpxSuperblock& superblock) {
    std::ostringstream output(std::ios::out | std::ios::binary);
    opx::write_superblock(output, superblock);
    return output.str();
}

opx::OpxSuperblock deserialize(const std::string& bytes) {
    std::istringstream input(bytes, std::ios::in | std::ios::binary);
    return opx::read_superblock(
        input, static_cast<std::uint64_t>(bytes.size()));
}

opx::OpxSuperblock deserialize_with_file_size(const std::string& bytes,
                                              std::uint64_t actual_file_size) {
    std::istringstream input(bytes, std::ios::in | std::ios::binary);
    return opx::read_superblock(input, actual_file_size);
}

bool throws_format_error(const std::string& bytes) {
    try {
        (void)deserialize(bytes);
    } catch (const opx::OpxFormatError&) {
        return true;
    }
    return false;
}

bool throws_binary_io_error(const std::string& bytes) {
    try {
        (void)deserialize(bytes);
    } catch (const opx::io::BinaryIoError&) {
        return true;
    }
    return false;
}

void test_round_trip_superblock(TestContext& context) {
    opx::OpxSuperblock superblock = opx::make_default_superblock();
    for (std::size_t i = 0; i < sizeof(superblock.uuid); ++i) {
        superblock.uuid[i] = static_cast<std::uint8_t>(i);
    }

    const std::string bytes = serialize(superblock);
    context.expect(bytes.size() == opx::kSuperblockSerializedSize,
                   "serialized Superblock size is stable");
    context.expect(bytes[0] == 'O' && bytes[1] == 'P' && bytes[2] == 'X' &&
                       bytes[3] == '\0',
                   "magic is written first");
    context.expect(static_cast<unsigned char>(bytes[4]) == 1U &&
                       static_cast<unsigned char>(bytes[5]) == 0U,
                   "major version is little-endian");
    context.expect(static_cast<unsigned char>(bytes[8]) ==
                       (opx::kSuperblockSerializedSize & 0xffU),
                   "header_size is little-endian");
    context.expect(bytes[12] == '\0' && bytes[13] == '\0' &&
                       bytes[14] == '\0' && bytes[15] == '\0',
                   "alignment padding is zeroed");

    const opx::OpxSuperblock decoded = deserialize(bytes);
    context.expect(opx::has_valid_magic(decoded), "decoded magic is valid");
    context.expect(decoded.major_version == 1, "decoded major version");
    context.expect(decoded.minor_version == 0, "decoded minor version");
    context.expect(decoded.header_size == opx::kSuperblockSerializedSize,
                   "decoded header size");
    context.expect(decoded.file_size == opx::kSuperblockSerializedSize,
                   "decoded file size");
    context.expect(decoded.uuid[15] == 15, "decoded uuid bytes");
}

void test_validation_rejects_bad_magic(TestContext& context) {
    std::string bytes = serialize(opx::make_default_superblock());
    bytes[0] = 'X';
    context.expect(throws_format_error(bytes), "bad magic is rejected");
}

void test_validation_rejects_unsupported_version(TestContext& context) {
    std::string bytes = serialize(opx::make_default_superblock());
    bytes[4] = 2;
    context.expect(throws_format_error(bytes),
                   "unsupported major version is rejected");

    bytes = serialize(opx::make_default_superblock());
    bytes[6] = 1;
    context.expect(throws_format_error(bytes),
                   "unsupported minor version is rejected");
}

void test_validation_rejects_file_size_mismatch(TestContext& context) {
    opx::OpxSuperblock superblock = opx::make_default_superblock();
    superblock.file_size = opx::kSuperblockSerializedSize + 8;

    const std::string bytes = serialize(superblock);
    context.expect(throws_format_error(bytes),
                   "file_size mismatch is rejected");
}

void test_validation_rejects_header_size_mismatch(TestContext& context) {
    std::string bytes = serialize(opx::make_default_superblock());
    bytes[8] = 0;
    context.expect(throws_format_error(bytes),
                   "header_size mismatch is rejected");
}

void test_validation_rejects_offsets_and_flags(TestContext& context) {
    opx::OpxSuperblock superblock = opx::make_default_superblock(256);
    superblock.metadata_offset = 13;
    superblock.feature_flags = 1ULL << 63U;

    const opx::ValidationResult result = opx::validate_superblock(superblock);
    context.expect(!result.ok(),
                   "invalid offset and feature flags are rejected");
    context.expect(result.errors.size() >= 2,
                   "multiple validation errors are kept");
}

void test_validation_rejects_offset_at_end_of_file(TestContext& context) {
    opx::OpxSuperblock superblock = opx::make_default_superblock(256);
    superblock.root_directory_offset = superblock.file_size;

    const opx::ValidationResult result = opx::validate_superblock(superblock);
    context.expect(!result.ok(), "offset at end of file is rejected");
}

void test_large_file_size_round_trips(TestContext& context) {
    constexpr std::uint64_t large_file_size =
        5ULL * 1024ULL * 1024ULL * 1024ULL + 12345ULL;
    opx::OpxSuperblock superblock =
        opx::make_default_superblock(large_file_size);
    superblock.root_directory_offset = opx::kSuperblockSerializedSize;

    const std::string bytes = serialize(superblock);
    const opx::OpxSuperblock decoded =
        deserialize_with_file_size(bytes, large_file_size);
    context.expect(decoded.file_size == large_file_size,
                   "Superblock preserves file_size beyond 4 GiB");
    context.expect(decoded.root_directory_offset ==
                       opx::kSuperblockSerializedSize,
                   "Superblock preserves uint64 directory offset");
}

void test_validation_rejects_reserved_bytes(TestContext& context) {
    opx::OpxSuperblock superblock = opx::make_default_superblock();
    superblock.reserved[0] = 1;

    const opx::ValidationResult result = opx::validate_superblock(superblock);
    context.expect(!result.ok(), "reserved bytes must be zero");
}

void test_validation_rejects_alignment_padding(TestContext& context) {
    std::string bytes = serialize(opx::make_default_superblock());
    bytes[12] = 1;
    context.expect(throws_format_error(bytes),
                   "alignment padding must be zero");
}

void test_truncated_input_is_rejected(TestContext& context) {
    const std::string bytes =
        serialize(opx::make_default_superblock()).substr(0, 12);
    context.expect(throws_binary_io_error(bytes),
                   "truncated Superblock input is rejected");
}

} // namespace

int main() {
    TestContext context;

    try {
        test_round_trip_superblock(context);
        test_validation_rejects_bad_magic(context);
        test_validation_rejects_unsupported_version(context);
        test_validation_rejects_file_size_mismatch(context);
        test_validation_rejects_header_size_mismatch(context);
        test_validation_rejects_offsets_and_flags(context);
        test_validation_rejects_offset_at_end_of_file(context);
        test_large_file_size_round_trips(context);
        test_validation_rejects_reserved_bytes(context);
        test_validation_rejects_alignment_padding(context);
        test_truncated_input_is_rejected(context);
    } catch (const std::exception& error) {
        std::cerr << "Unhandled exception: " << error.what() << '\n';
        return 1;
    }

    if (context.failures != 0) {
        std::cerr << context.failures << " test failure(s)\n";
        return 1;
    }

    std::cout << "All Superblock tests passed\n";
    return 0;
}
