#include <opx/block_directory.hpp>

#include <opx/binary_io.hpp>
#include <opx/validation.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <ios>
#include <limits>
#include <sstream>
#include <string>
#include <utility>

namespace opx {

namespace {

void throw_if_invalid(ValidationResult result) {
    if (!result.ok()) {
        throw OpxFormatError(std::move(result));
    }
}

ValidationResult invalid_directory_result(std::uint64_t actual_file_size,
                                          std::uint64_t directory_offset) {
    ValidationResult result;
    result.add(ValidationCode::invalid_directory_size,
               "RootDirectory is outside the OPX file.");
    result.add(ValidationCode::invalid_directory_size,
               "Directory offset is " + std::to_string(directory_offset) +
                   " and actual file size is " +
                   std::to_string(actual_file_size) + " bytes.");
    return result;
}

std::string hex_block_type(std::uint32_t block_type) {
    std::ostringstream output;
    output << "0x" << std::hex << std::setw(8) << std::setfill('0')
           << block_type;
    return output.str();
}

} // namespace

std::uint32_t block_type_value(BlockType type) noexcept {
    return static_cast<std::uint32_t>(type);
}

bool is_known_block_type(std::uint32_t block_type) noexcept {
    switch (static_cast<BlockType>(block_type)) {
    case BlockType::Superblock:
    case BlockType::Crs:
    case BlockType::SceneGraph:
    case BlockType::SpatialIndex:
    case BlockType::PointTile:
    case BlockType::Image:
    case BlockType::VectorLayer:
    case BlockType::ControlPoints:
    case BlockType::Grid:
    case BlockType::Metadata:
    case BlockType::LodSummary:
    case BlockType::Transform:
    case BlockType::Integrity:
    case BlockType::GeodeticMetadata:
    case BlockType::Quality:
    case BlockType::SensorObservation:
    case BlockType::Extension:
        return true;
    }
    return false;
}

std::string block_type_name(std::uint32_t block_type) {
    switch (static_cast<BlockType>(block_type)) {
    case BlockType::Superblock:
        return "Superblock";
    case BlockType::Crs:
        return "Crs";
    case BlockType::SceneGraph:
        return "SceneGraph";
    case BlockType::SpatialIndex:
        return "SpatialIndex";
    case BlockType::PointTile:
        return "PointTile";
    case BlockType::Image:
        return "Image";
    case BlockType::VectorLayer:
        return "VectorLayer";
    case BlockType::ControlPoints:
        return "ControlPoints";
    case BlockType::Grid:
        return "Grid";
    case BlockType::Metadata:
        return "Metadata";
    case BlockType::LodSummary:
        return "LodSummary";
    case BlockType::Transform:
        return "Transform";
    case BlockType::Integrity:
        return "Integrity";
    case BlockType::GeodeticMetadata:
        return "GeodeticMetadata";
    case BlockType::Quality:
        return "Quality";
    case BlockType::SensorObservation:
        return "SensorObservation";
    case BlockType::Extension:
        return "Extension";
    }
    return "Unknown(" + hex_block_type(block_type) + ")";
}

bool block_descriptor_has_flag(const BlockDescriptor& descriptor,
                               std::uint64_t flag) noexcept {
    return (descriptor.flags & flag) != 0;
}

BlockDescriptor make_block_descriptor(BlockType block_type,
                                      std::uint64_t payload_offset,
                                      std::uint64_t payload_size,
                                      std::uint64_t flags) noexcept {
    BlockDescriptor descriptor{};
    descriptor.block_type = block_type_value(block_type);
    descriptor.version_major = 1;
    descriptor.version_minor = 0;
    if (block_type == BlockType::PointTile) {
        descriptor.version_minor = 1;
    }
    descriptor.payload_offset = payload_offset;
    descriptor.payload_size = payload_size;
    descriptor.flags = flags;
    return descriptor;
}

std::uint64_t root_directory_serialized_size(
    std::uint32_t descriptor_count) noexcept {
    return static_cast<std::uint64_t>(kRootDirectoryHeaderSize) +
           static_cast<std::uint64_t>(descriptor_count) *
               kBlockDescriptorSerializedSize;
}

std::uint64_t root_directory_serialized_size(
    const RootDirectory& directory) noexcept {
    const std::uint64_t descriptor_count =
        static_cast<std::uint64_t>(directory.descriptors.size());
    constexpr std::uint64_t max_count =
        (std::numeric_limits<std::uint64_t>::max() -
         kRootDirectoryHeaderSize) /
        kBlockDescriptorSerializedSize;
    if (descriptor_count > max_count) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return static_cast<std::uint64_t>(kRootDirectoryHeaderSize) +
           descriptor_count * kBlockDescriptorSerializedSize;
}

BlockDescriptor read_block_descriptor(std::istream& input) {
    BlockDescriptor descriptor{};
    descriptor.block_type = io::read_u32_le(input);
    descriptor.version_major = io::read_u16_le(input);
    descriptor.version_minor = io::read_u16_le(input);
    descriptor.payload_offset = io::read_u64_le(input);
    descriptor.payload_size = io::read_u64_le(input);
    descriptor.flags = io::read_u64_le(input);
    io::read_bytes(input, descriptor.uuid, sizeof(descriptor.uuid));
    return descriptor;
}

void write_block_descriptor(std::ostream& output,
                            const BlockDescriptor& descriptor) {
    io::write_u32_le(output, descriptor.block_type);
    io::write_u16_le(output, descriptor.version_major);
    io::write_u16_le(output, descriptor.version_minor);
    io::write_u64_le(output, descriptor.payload_offset);
    io::write_u64_le(output, descriptor.payload_size);
    io::write_u64_le(output, descriptor.flags);
    io::write_bytes(output, descriptor.uuid, sizeof(descriptor.uuid));
}

RootDirectory read_root_directory(std::istream& input,
                                  std::uint64_t actual_file_size,
                                  std::uint64_t directory_offset) {
    if (actual_file_size != 0) {
        const bool offset_outside_file = directory_offset >= actual_file_size;
        const bool header_beyond_file =
            !offset_outside_file &&
            (actual_file_size - directory_offset < kRootDirectoryHeaderSize);
        if (offset_outside_file || header_beyond_file) {
            throw OpxFormatError(
                invalid_directory_result(actual_file_size, directory_offset));
        }
    }

    std::array<char, 4> magic{};
    io::read_bytes(input, magic.data(), magic.size());

    RootDirectory directory;
    directory.version_major = io::read_u16_le(input);
    directory.version_minor = io::read_u16_le(input);
    const std::uint32_t descriptor_count = io::read_u32_le(input);
    const std::uint32_t alignment_padding = io::read_u32_le(input);

    ValidationResult result;
    if (std::memcmp(magic.data(), kRootDirectoryMagic, magic.size()) != 0) {
        result.add(ValidationCode::invalid_directory_magic,
                   "RootDirectory magic must be \"OPXD\".");
    }
    if (directory.version_major != kRootDirectoryVersionMajor ||
        directory.version_minor > kRootDirectoryVersionMinor) {
        result.add(ValidationCode::unsupported_version,
                   "Supported RootDirectory version is 1.0.");
    }
    if (alignment_padding != 0) {
        result.add(ValidationCode::nonzero_alignment_padding,
                   "RootDirectory alignment padding must be zero.");
    }
    if (descriptor_count > kMaxRootDirectoryDescriptors) {
        result.add(ValidationCode::invalid_descriptor_count,
                   "RootDirectory descriptor_count exceeds the reader limit.");
    }

    if (actual_file_size != 0 && directory_offset < actual_file_size) {
        const std::uint64_t available = actual_file_size - directory_offset;
        if (available >= kRootDirectoryHeaderSize) {
            const std::uint64_t max_descriptors =
                (available - kRootDirectoryHeaderSize) /
                kBlockDescriptorSerializedSize;
            if (descriptor_count > max_descriptors) {
                result.add(ValidationCode::invalid_descriptor_count,
                           "RootDirectory descriptor_count exceeds file size.");
            }
        }
    }

    throw_if_invalid(std::move(result));

    directory.descriptors.reserve(descriptor_count);
    for (std::uint32_t i = 0; i < descriptor_count; ++i) {
        directory.descriptors.push_back(read_block_descriptor(input));
    }

    return directory;
}

void write_root_directory(std::ostream& output,
                          const RootDirectory& directory) {
    ValidationResult result;
    if (directory.version_major != kRootDirectoryVersionMajor ||
        directory.version_minor > kRootDirectoryVersionMinor) {
        result.add(ValidationCode::unsupported_version,
                   "Supported RootDirectory version is 1.0.");
    }
    if (directory.descriptors.size() > kMaxRootDirectoryDescriptors) {
        result.add(ValidationCode::invalid_descriptor_count,
                   "RootDirectory descriptor_count exceeds the writer limit.");
    }
    throw_if_invalid(std::move(result));

    io::write_bytes(output, kRootDirectoryMagic, sizeof(kRootDirectoryMagic));
    io::write_u16_le(output, directory.version_major);
    io::write_u16_le(output, directory.version_minor);
    io::write_u32_le(output,
                     static_cast<std::uint32_t>(directory.descriptors.size()));

    // Keep the first descriptor 8-byte aligned without depending on padding in
    // any C++ type.
    io::write_u32_le(output, 0);

    for (const BlockDescriptor& descriptor : directory.descriptors) {
        write_block_descriptor(output, descriptor);
    }
}

RootDirectory read_root_directory_file(const std::filesystem::path& path,
                                       std::uint64_t directory_offset) {
    const std::uint64_t actual_file_size =
        static_cast<std::uint64_t>(std::filesystem::file_size(path));
    if (directory_offset > static_cast<std::uint64_t>(
                               std::numeric_limits<std::streamoff>::max())) {
        throw io::BinaryIoError("RootDirectory offset is too large to seek.");
    }

    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw io::BinaryIoError("Failed to open OPX file for reading.");
    }

    input.seekg(static_cast<std::streamoff>(directory_offset));
    if (!input) {
        throw io::BinaryIoError("Failed to seek to RootDirectory.");
    }

    return read_root_directory(input, actual_file_size, directory_offset);
}

void write_root_directory_file(const std::filesystem::path& path,
                               std::uint64_t directory_offset,
                               const RootDirectory& directory) {
    if (directory_offset > static_cast<std::uint64_t>(
                               std::numeric_limits<std::streamoff>::max())) {
        throw io::BinaryIoError("RootDirectory offset is too large to seek.");
    }

    std::fstream output(path, std::ios::binary | std::ios::in | std::ios::out);
    if (!output) {
        throw io::BinaryIoError("Failed to open OPX file for writing.");
    }

    output.seekp(static_cast<std::streamoff>(directory_offset));
    if (!output) {
        throw io::BinaryIoError("Failed to seek to RootDirectory.");
    }

    write_root_directory(output, directory);
}

} // namespace opx
