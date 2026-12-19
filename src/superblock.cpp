#include <opx/superblock.hpp>

#include <opx/binary_io.hpp>
#include <opx/validation.hpp>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <ios>
#include <limits>
#include <string>
#include <utility>

namespace opx {

namespace {

void throw_if_invalid(ValidationResult result) {
    if (!result.ok()) {
        throw OpxFormatError(std::move(result));
    }
}

ValidationResult short_file_result(std::uint64_t actual_file_size) {
    ValidationResult result;
    result.add(ValidationCode::invalid_file_size,
               "File is smaller than the OPX Superblock.");
    result.add(ValidationCode::invalid_file_size,
               "Actual file size is " + std::to_string(actual_file_size) +
                   " bytes; expected at least " +
                   std::to_string(kSuperblockSerializedSize) + " bytes.");
    return result;
}

} // namespace

OpxSuperblock make_default_superblock(std::uint64_t file_size) noexcept {
    OpxSuperblock superblock{};
    std::copy_n(kOpxMagic, 4, superblock.magic);
    superblock.major_version = kSupportedMajorVersion;
    superblock.minor_version = kSupportedMinorVersion;
    superblock.header_size = kSuperblockSerializedSize;
    superblock.file_size = file_size;
    return superblock;
}

bool has_valid_magic(const OpxSuperblock& superblock) noexcept {
    return std::memcmp(superblock.magic, kOpxMagic, 4) == 0;
}

OpxSuperblock read_superblock(std::istream& input,
                              std::uint64_t actual_file_size) {
    OpxSuperblock superblock{};

    io::read_bytes(input, superblock.magic, sizeof(superblock.magic));
    superblock.major_version = io::read_u16_le(input);
    superblock.minor_version = io::read_u16_le(input);
    superblock.header_size = io::read_u32_le(input);

    // Four explicit zero bytes keep the following uint64 fields 8-byte aligned
    // on disk. They are reserved and must remain zero for forward compatibility.
    const std::uint32_t alignment_padding = io::read_u32_le(input);

    superblock.file_size = io::read_u64_le(input);
    superblock.root_directory_offset = io::read_u64_le(input);
    superblock.spatial_index_offset = io::read_u64_le(input);
    superblock.metadata_offset = io::read_u64_le(input);
    superblock.feature_flags = io::read_u64_le(input);
    io::read_bytes(input, superblock.uuid, sizeof(superblock.uuid));
    io::read_bytes(input, superblock.reserved, sizeof(superblock.reserved));

    ValidationResult result =
        validate_superblock(superblock, actual_file_size);
    if (alignment_padding != 0) {
        result.add(ValidationCode::nonzero_alignment_padding,
                   "Superblock alignment padding must be zero.");
    }
    throw_if_invalid(std::move(result));

    return superblock;
}

void write_superblock(std::ostream& output,
                      const OpxSuperblock& superblock) {
    throw_if_invalid(validate_superblock(superblock));

    io::write_bytes(output, superblock.magic, sizeof(superblock.magic));
    io::write_u16_le(output, superblock.major_version);
    io::write_u16_le(output, superblock.minor_version);
    io::write_u32_le(output, superblock.header_size);

    // Write an explicit alignment pad instead of relying on in-memory padding.
    io::write_u32_le(output, 0);

    io::write_u64_le(output, superblock.file_size);
    io::write_u64_le(output, superblock.root_directory_offset);
    io::write_u64_le(output, superblock.spatial_index_offset);
    io::write_u64_le(output, superblock.metadata_offset);
    io::write_u64_le(output, superblock.feature_flags);
    io::write_bytes(output, superblock.uuid, sizeof(superblock.uuid));
    io::write_bytes(output, superblock.reserved, sizeof(superblock.reserved));
}

OpxSuperblock read_superblock_file(const std::filesystem::path& path) {
    const std::uint64_t actual_file_size =
        static_cast<std::uint64_t>(std::filesystem::file_size(path));
    if (actual_file_size < kSuperblockSerializedSize) {
        throw OpxFormatError(short_file_result(actual_file_size));
    }

    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw io::BinaryIoError("Failed to open OPX file for reading.");
    }
    return read_superblock(input, actual_file_size);
}

void write_superblock_file(const std::filesystem::path& path,
                           const OpxSuperblock& superblock) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        throw io::BinaryIoError("Failed to open OPX file for writing.");
    }
    write_superblock(output, superblock);

    if (superblock.file_size > kSuperblockSerializedSize) {
        if ((superblock.file_size - 1U) >
            static_cast<std::uint64_t>(
                std::numeric_limits<std::streamoff>::max())) {
            throw io::BinaryIoError("OPX file_size is too large to seek.");
        }

        output.seekp(static_cast<std::streamoff>(superblock.file_size - 1U));
        const char zero = '\0';
        output.write(&zero, 1);
        if (!output) {
            throw io::BinaryIoError("Failed to extend OPX file to file_size.");
        }
    }
}

} // namespace opx
