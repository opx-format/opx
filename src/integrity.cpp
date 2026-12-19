#include <opx/integrity.hpp>

#include <opx/binary_io.hpp>
#include <opx/validation.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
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

constexpr std::array<std::uint32_t, 256> make_crc32_table() noexcept {
    std::array<std::uint32_t, 256> table{};
    for (std::uint32_t i = 0; i < table.size(); ++i) {
        std::uint32_t value = i;
        for (int bit = 0; bit < 8; ++bit) {
            const std::uint32_t mask =
                static_cast<std::uint32_t>(0U - (value & 1U));
            value = (value >> 1U) ^ (0xedb88320U & mask);
        }
        table[i] = value;
    }
    return table;
}

inline constexpr auto kCrc32Table = make_crc32_table();

ValidationResult single_error(ValidationCode code, std::string message) {
    ValidationResult result;
    result.add(code, std::move(message));
    return result;
}

void throw_if_invalid(ValidationResult result) {
    if (!result.ok()) {
        throw OpxFormatError(std::move(result));
    }
}

class PayloadReader {
public:
    PayloadReader(std::istream& input, std::uint64_t remaining) noexcept
        : input_(input), bounded_(remaining != 0), remaining_(remaining) {}

    [[nodiscard]] std::uint64_t remaining() const noexcept {
        return remaining_;
    }

    void read(void* data, std::size_t size) {
        require(size);
        io::read_bytes(input_, data, size);
        consume(size);
    }

    std::uint16_t read_u16() {
        require(2);
        const std::uint16_t value = io::read_u16_le(input_);
        consume(2);
        return value;
    }

    std::uint32_t read_u32() {
        require(4);
        const std::uint32_t value = io::read_u32_le(input_);
        consume(4);
        return value;
    }

    std::uint64_t read_u64() {
        require(8);
        const std::uint64_t value = io::read_u64_le(input_);
        consume(8);
        return value;
    }

private:
    void require(std::uint64_t size) const {
        if (bounded_ && size > remaining_) {
            throw io::BinaryIoError("Truncated Integrity block payload.");
        }
    }

    void consume(std::uint64_t size) noexcept {
        if (bounded_) {
            remaining_ -= size;
        }
    }

    std::istream& input_;
    bool bounded_;
    std::uint64_t remaining_;
};

std::string hex_u32(std::uint32_t value) {
    std::ostringstream output;
    output << "0x" << std::hex << std::setw(8) << std::setfill('0')
           << value;
    return output.str();
}

std::array<std::uint8_t, 16> descriptor_uuid(
    const BlockDescriptor& descriptor) noexcept {
    std::array<std::uint8_t, 16> uuid{};
    std::copy(descriptor.uuid, descriptor.uuid + uuid.size(), uuid.begin());
    return uuid;
}

} // namespace

std::uint32_t integrity_algorithm_value(
    IntegrityAlgorithm algorithm) noexcept {
    return static_cast<std::uint32_t>(algorithm);
}

bool is_known_integrity_algorithm(std::uint32_t algorithm) noexcept {
    switch (static_cast<IntegrityAlgorithm>(algorithm)) {
    case IntegrityAlgorithm::None:
    case IntegrityAlgorithm::CRC32:
        return true;
    }
    return false;
}

std::string integrity_algorithm_name(IntegrityAlgorithm algorithm) {
    switch (algorithm) {
    case IntegrityAlgorithm::None:
        return "None";
    case IntegrityAlgorithm::CRC32:
        return "CRC32";
    }
    return "Unknown(" + hex_u32(integrity_algorithm_value(algorithm)) + ")";
}

void Crc32::update(const std::uint8_t* data, std::uint64_t size) noexcept {
    for (std::uint64_t i = 0; i < size; ++i) {
        const std::uint8_t index =
            static_cast<std::uint8_t>((state_ ^ data[i]) & 0xffU);
        state_ = (state_ >> 8U) ^ kCrc32Table[index];
    }
}

std::uint32_t Crc32::checksum() const noexcept {
    return state_ ^ 0xffffffffU;
}

std::uint32_t crc32_bytes(const std::uint8_t* data,
                          std::uint64_t size) noexcept {
    Crc32 crc;
    crc.update(data, size);
    return crc.checksum();
}

std::uint32_t crc32_bytes(const std::vector<std::uint8_t>& bytes) noexcept {
    return bytes.empty() ? crc32_bytes(nullptr, 0)
                         : crc32_bytes(bytes.data(), bytes.size());
}

std::uint32_t crc32_stream(std::istream& input, std::uint64_t size) {
    Crc32 crc;
    std::array<std::uint8_t, 64 * 1024> buffer{};
    std::uint64_t remaining = size;
    while (remaining != 0) {
        const std::size_t chunk = static_cast<std::size_t>(
            std::min<std::uint64_t>(remaining, buffer.size()));
        input.read(reinterpret_cast<char*>(buffer.data()),
                   static_cast<std::streamsize>(chunk));
        if (input.gcount() != static_cast<std::streamsize>(chunk)) {
            throw io::BinaryIoError(
                "Truncated payload while computing CRC32.");
        }
        crc.update(buffer.data(), chunk);
        remaining -= chunk;
    }
    return crc.checksum();
}

std::uint32_t crc32_file(const std::filesystem::path& path) {
    const std::uint64_t size =
        static_cast<std::uint64_t>(std::filesystem::file_size(path));
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw io::BinaryIoError("Failed to open payload for CRC32: " +
                                path.string());
    }
    return crc32_stream(input, size);
}

IntegrityBlock make_integrity_block(
    const RootDirectory& directory,
    const std::map<std::array<std::uint8_t, 16>,
                   std::vector<std::uint8_t>>& payloads_by_uuid) {
    IntegrityBlock block;
    block.entries.reserve(payloads_by_uuid.size());

    for (const BlockDescriptor& descriptor : directory.descriptors) {
        if (descriptor.block_type == block_type_value(BlockType::Integrity)) {
            continue;
        }

        const auto uuid = descriptor_uuid(descriptor);
        const auto found = payloads_by_uuid.find(uuid);
        if (found == payloads_by_uuid.end()) {
            continue;
        }

        IntegrityEntry entry;
        entry.algorithm = IntegrityAlgorithm::CRC32;
        entry.block_uuid = uuid;
        entry.payload_offset = descriptor.payload_offset;
        entry.payload_size = descriptor.payload_size;
        entry.checksum = crc32_bytes(found->second);
        block.entries.push_back(entry);
    }

    return block;
}

std::uint64_t integrity_block_serialized_size(
    const IntegrityBlock& block) noexcept {
    const std::uint64_t count =
        static_cast<std::uint64_t>(block.entries.size());
    if (count > (std::numeric_limits<std::uint64_t>::max() -
                 kIntegrityBlockHeaderSize) /
                    kIntegrityEntrySerializedSize) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return kIntegrityBlockHeaderSize + count * kIntegrityEntrySerializedSize;
}

IntegrityBlock read_integrity_block(std::istream& input,
                                    std::uint64_t payload_size) {
    if (payload_size != 0 && payload_size < kIntegrityBlockHeaderSize) {
        throw io::BinaryIoError("Truncated Integrity block payload.");
    }

    PayloadReader reader(input, payload_size);
    std::array<char, 4> magic{};
    reader.read(magic.data(), magic.size());

    IntegrityBlock block;
    block.version_major = reader.read_u16();
    block.version_minor = reader.read_u16();
    block.flags = reader.read_u64();
    const std::uint64_t entry_count = reader.read_u64();

    ValidationResult result;
    if (std::memcmp(magic.data(), kIntegrityBlockMagic, magic.size()) != 0) {
        result.add(ValidationCode::invalid_integrity_magic,
                   "Integrity block magic must be \"OPXZ\".");
    }
    if (block.version_major != kIntegrityBlockVersionMajor ||
        block.version_minor > kIntegrityBlockVersionMinor) {
        result.add(ValidationCode::unsupported_version,
                   "Supported Integrity block version is 1.0.");
    }
    if ((block.flags & ~kKnownIntegrityFlags) != 0) {
        result.add(ValidationCode::unsupported_integrity_flags,
                   "Unsupported Integrity block flag bits are set.");
    }
    if (entry_count > kMaxIntegrityEntries ||
        entry_count >
            static_cast<std::uint64_t>(
                std::numeric_limits<std::size_t>::max())) {
        result.add(ValidationCode::invalid_integrity_payload,
                   "Integrity entry count exceeds the reader limit.");
    }
    throw_if_invalid(std::move(result));

    block.entries.reserve(static_cast<std::size_t>(entry_count));
    for (std::uint64_t i = 0; i < entry_count; ++i) {
        const std::uint32_t raw_algorithm = reader.read_u32();
        IntegrityEntry entry;
        entry.checksum = reader.read_u32();
        reader.read(entry.block_uuid.data(), entry.block_uuid.size());
        entry.payload_offset = reader.read_u64();
        entry.payload_size = reader.read_u64();
        entry.flags = reader.read_u64();

        if (!is_known_integrity_algorithm(raw_algorithm)) {
            throw OpxFormatError(single_error(
                ValidationCode::unsupported_integrity_algorithm,
                "Integrity algorithm " + hex_u32(raw_algorithm) +
                    " is unsupported."));
        }
        entry.algorithm = static_cast<IntegrityAlgorithm>(raw_algorithm);
        block.entries.push_back(entry);
    }

    result = validate_integrity_block(block);
    if (payload_size != 0 && reader.remaining() != 0) {
        result.add(ValidationCode::invalid_integrity_payload,
                   "Integrity payload has trailing bytes.");
    }
    throw_if_invalid(std::move(result));
    return block;
}

void write_integrity_block(std::ostream& output,
                           const IntegrityBlock& block) {
    throw_if_invalid(validate_integrity_block(block));

    io::write_bytes(output, kIntegrityBlockMagic,
                    sizeof(kIntegrityBlockMagic));
    io::write_u16_le(output, block.version_major);
    io::write_u16_le(output, block.version_minor);
    io::write_u64_le(output, block.flags);
    io::write_u64_le(output,
                     static_cast<std::uint64_t>(block.entries.size()));
    for (const IntegrityEntry& entry : block.entries) {
        io::write_u32_le(output, integrity_algorithm_value(entry.algorithm));
        io::write_u32_le(output, entry.checksum);
        io::write_bytes(output, entry.block_uuid.data(),
                        entry.block_uuid.size());
        io::write_u64_le(output, entry.payload_offset);
        io::write_u64_le(output, entry.payload_size);
        io::write_u64_le(output, entry.flags);
    }
}

IntegrityBlock read_integrity_block_file(const std::filesystem::path& path,
                                         std::uint64_t payload_offset,
                                         std::uint64_t payload_size) {
    if (payload_offset > static_cast<std::uint64_t>(
                             std::numeric_limits<std::streamoff>::max())) {
        throw io::BinaryIoError("Integrity payload offset is too large to "
                                "seek.");
    }

    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw io::BinaryIoError("Failed to open OPX file for reading.");
    }
    input.seekg(static_cast<std::streamoff>(payload_offset));
    if (!input) {
        throw io::BinaryIoError("Failed to seek to Integrity block payload.");
    }
    return read_integrity_block(input, payload_size);
}

IntegrityBlock read_integrity_block_file(const std::filesystem::path& path,
                                         const BlockDescriptor& descriptor) {
    return read_integrity_block_file(path, descriptor.payload_offset,
                                     descriptor.payload_size);
}

} // namespace opx
