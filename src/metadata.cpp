#include <opx/metadata.hpp>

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

std::uint64_t padded_string_size(std::uint64_t byte_size) noexcept {
    const std::uint64_t padding = (8U - (byte_size % 8U)) % 8U;
    if (byte_size >
        std::numeric_limits<std::uint64_t>::max() - 8U - padding) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return 8U + byte_size + padding;
}

bool checked_add(std::uint64_t left,
                 std::uint64_t right,
                 std::uint64_t& result) noexcept {
    if (right > std::numeric_limits<std::uint64_t>::max() - left) {
        return false;
    }
    result = left + right;
    return true;
}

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

    std::uint8_t read_u8() {
        std::uint8_t value = 0;
        read(&value, sizeof(value));
        return value;
    }

    std::uint16_t read_u16() {
        require(2);
        const std::uint16_t value = io::read_u16_le(input_);
        consume(2);
        return value;
    }

    std::uint64_t read_u64() {
        require(8);
        const std::uint64_t value = io::read_u64_le(input_);
        consume(8);
        return value;
    }

    std::int64_t read_i64() {
        require(8);
        const std::int64_t value = io::read_i64_le(input_);
        consume(8);
        return value;
    }

    double read_f64() {
        require(8);
        const double value = io::read_f64_le(input_);
        consume(8);
        return value;
    }

private:
    void require(std::uint64_t size) const {
        if (bounded_ && size > remaining_) {
            throw io::BinaryIoError("Truncated Metadata block payload.");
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

std::string hex_metadata_value_type(std::uint8_t type) {
    std::ostringstream output;
    output << "0x" << std::hex << std::setw(2) << std::setfill('0')
           << static_cast<unsigned int>(type);
    return output.str();
}

void read_zero_padding(PayloadReader& reader,
                       std::uint64_t byte_count,
                       const char* field_name) {
    std::array<char, 8> padding{};
    if (byte_count == 0) {
        return;
    }
    reader.read(padding.data(), static_cast<std::size_t>(byte_count));
    const bool all_zero = std::all_of(
        padding.begin(),
        padding.begin() + static_cast<std::ptrdiff_t>(byte_count),
        [](char value) { return value == '\0'; });
    if (!all_zero) {
        throw OpxFormatError(single_error(
            ValidationCode::nonzero_alignment_padding,
            std::string(field_name) + " padding must be zero."));
    }
}

std::string read_string(PayloadReader& reader, const char* field_name) {
    const std::uint64_t byte_length = reader.read_u64();
    if (byte_length > kMaxMetadataStringBytes ||
        byte_length >
            static_cast<std::uint64_t>(
                std::numeric_limits<std::size_t>::max())) {
        throw OpxFormatError(single_error(
            ValidationCode::invalid_metadata_payload,
            std::string(field_name) + " string is too large."));
    }

    std::string value(static_cast<std::size_t>(byte_length), '\0');
    if (!value.empty()) {
        reader.read(value.data(), value.size());
    }

    const std::uint64_t padding = (8U - (byte_length % 8U)) % 8U;
    read_zero_padding(reader, padding, field_name);
    return value;
}

void write_zero_padding(std::ostream& output, std::uint64_t byte_count) {
    const std::array<char, 8> padding{};
    if (byte_count != 0) {
        io::write_bytes(output,
                        padding.data(),
                        static_cast<std::size_t>(byte_count));
    }
}

void write_string(std::ostream& output, const std::string& value) {
    io::write_u64_le(output, static_cast<std::uint64_t>(value.size()));
    if (!value.empty()) {
        io::write_bytes(output, value.data(), value.size());
    }

    const std::uint64_t padding = (8U - (value.size() % 8U)) % 8U;
    write_zero_padding(output, padding);
}

MetadataValue make_null_value() {
    MetadataValue value;
    value.type = MetadataValueType::Null;
    return value;
}

MetadataValue make_string_value(std::string string_value) {
    MetadataValue value;
    value.type = MetadataValueType::String;
    value.string_value = std::move(string_value);
    return value;
}

MetadataValue make_int64_value(std::int64_t int64_value) {
    MetadataValue value;
    value.type = MetadataValueType::Int64;
    value.int64_value = int64_value;
    return value;
}

MetadataValue make_uint64_value(std::uint64_t uint64_value) {
    MetadataValue value;
    value.type = MetadataValueType::UInt64;
    value.uint64_value = uint64_value;
    return value;
}

MetadataValue make_float64_value(double float64_value) {
    MetadataValue value;
    value.type = MetadataValueType::Float64;
    value.float64_value = float64_value;
    return value;
}

MetadataValue make_bool_value(bool bool_value) {
    MetadataValue value;
    value.type = MetadataValueType::Bool;
    value.bool_value = bool_value;
    return value;
}

void set_value(MetadataBlock& metadata,
               std::string key,
               MetadataValue value) {
    if (MetadataValue* existing = metadata.find(key)) {
        *existing = std::move(value);
        return;
    }

    MetadataEntry entry;
    entry.key = std::move(key);
    entry.value = std::move(value);
    metadata.entries.push_back(std::move(entry));
}

const MetadataValue& require_value(const MetadataBlock& metadata,
                                   const std::string& key) {
    const MetadataValue* value = metadata.find(key);
    if (value == nullptr) {
        throw MetadataError("Metadata key \"" + key + "\" was not found.");
    }
    return *value;
}

const MetadataValue& require_type(const MetadataBlock& metadata,
                                  const std::string& key,
                                  MetadataValueType type) {
    const MetadataValue& value = require_value(metadata, key);
    if (value.type != type) {
        throw MetadataError("Metadata key \"" + key + "\" is " +
                            metadata_value_type_name(value.type) +
                            ", not " + metadata_value_type_name(type) + ".");
    }
    return value;
}

std::uint64_t value_payload_size(const MetadataValue& value) noexcept {
    switch (value.type) {
    case MetadataValueType::Null:
        return 0;
    case MetadataValueType::String:
        return padded_string_size(
            static_cast<std::uint64_t>(value.string_value.size()));
    case MetadataValueType::Int64:
    case MetadataValueType::UInt64:
    case MetadataValueType::Float64:
    case MetadataValueType::Bool:
        return 8;
    }
    return std::numeric_limits<std::uint64_t>::max();
}

} // namespace

MetadataError::MetadataError(const std::string& message)
    : std::runtime_error(message) {}

void MetadataBlock::set_string(std::string key, std::string value) {
    set_value(*this, std::move(key), make_string_value(std::move(value)));
}

void MetadataBlock::set_int64(std::string key, std::int64_t value) {
    set_value(*this, std::move(key), make_int64_value(value));
}

void MetadataBlock::set_uint64(std::string key, std::uint64_t value) {
    set_value(*this, std::move(key), make_uint64_value(value));
}

void MetadataBlock::set_float64(std::string key, double value) {
    set_value(*this, std::move(key), make_float64_value(value));
}

void MetadataBlock::set_bool(std::string key, bool value) {
    set_value(*this, std::move(key), make_bool_value(value));
}

void MetadataBlock::set_null(std::string key) {
    set_value(*this, std::move(key), make_null_value());
}

bool MetadataBlock::has(const std::string& key) const noexcept {
    return find(key) != nullptr;
}

const MetadataValue* MetadataBlock::find(
    const std::string& key) const noexcept {
    const auto found = std::find_if(
        entries.begin(), entries.end(), [&key](const MetadataEntry& entry) {
            return entry.key == key;
        });
    return found == entries.end() ? nullptr : &found->value;
}

MetadataValue* MetadataBlock::find(const std::string& key) noexcept {
    const auto found = std::find_if(
        entries.begin(), entries.end(), [&key](const MetadataEntry& entry) {
            return entry.key == key;
        });
    return found == entries.end() ? nullptr : &found->value;
}

std::string MetadataBlock::get_string(const std::string& key) const {
    return require_type(*this, key, MetadataValueType::String).string_value;
}

std::int64_t MetadataBlock::get_int64(const std::string& key) const {
    return require_type(*this, key, MetadataValueType::Int64).int64_value;
}

std::uint64_t MetadataBlock::get_uint64(const std::string& key) const {
    return require_type(*this, key, MetadataValueType::UInt64).uint64_value;
}

double MetadataBlock::get_float64(const std::string& key) const {
    return require_type(*this, key, MetadataValueType::Float64).float64_value;
}

bool MetadataBlock::get_bool(const std::string& key) const {
    return require_type(*this, key, MetadataValueType::Bool).bool_value;
}

void MetadataBlock::require_null(const std::string& key) const {
    (void)require_type(*this, key, MetadataValueType::Null);
}

std::uint8_t metadata_value_type_value(MetadataValueType type) noexcept {
    return static_cast<std::uint8_t>(type);
}

bool is_known_metadata_value_type(std::uint8_t type) noexcept {
    switch (static_cast<MetadataValueType>(type)) {
    case MetadataValueType::Null:
    case MetadataValueType::String:
    case MetadataValueType::Int64:
    case MetadataValueType::UInt64:
    case MetadataValueType::Float64:
    case MetadataValueType::Bool:
        return true;
    }
    return false;
}

std::string metadata_value_type_name(MetadataValueType type) {
    switch (type) {
    case MetadataValueType::Null:
        return "Null";
    case MetadataValueType::String:
        return "String";
    case MetadataValueType::Int64:
        return "Int64";
    case MetadataValueType::UInt64:
        return "UInt64";
    case MetadataValueType::Float64:
        return "Float64";
    case MetadataValueType::Bool:
        return "Bool";
    }
    return "Unknown(" +
           hex_metadata_value_type(metadata_value_type_value(type)) + ")";
}

std::uint64_t metadata_block_serialized_size(
    const MetadataBlock& metadata) noexcept {
    std::uint64_t total = kMetadataHeaderSize;

    for (const MetadataEntry& entry : metadata.entries) {
        std::uint64_t next = 0;
        const std::uint64_t key_size =
            padded_string_size(static_cast<std::uint64_t>(entry.key.size()));
        if (key_size == std::numeric_limits<std::uint64_t>::max() ||
            !checked_add(total, key_size, next)) {
            return std::numeric_limits<std::uint64_t>::max();
        }
        total = next;

        if (!checked_add(total, 8, next)) {
            return std::numeric_limits<std::uint64_t>::max();
        }
        total = next;

        const std::uint64_t payload_size = value_payload_size(entry.value);
        if (payload_size == std::numeric_limits<std::uint64_t>::max() ||
            !checked_add(total, payload_size, next)) {
            return std::numeric_limits<std::uint64_t>::max();
        }
        total = next;
    }

    return total;
}

MetadataBlock read_metadata_block(std::istream& input,
                                  std::uint64_t payload_size) {
    if (payload_size != 0 && payload_size < kMetadataHeaderSize) {
        throw io::BinaryIoError("Truncated Metadata block payload.");
    }

    PayloadReader reader(input, payload_size);
    std::array<char, 4> magic{};
    reader.read(magic.data(), magic.size());

    MetadataBlock metadata;
    metadata.version_major = reader.read_u16();
    metadata.version_minor = reader.read_u16();
    metadata.flags = reader.read_u64();
    const std::uint64_t entry_count = reader.read_u64();

    ValidationResult result;
    if (std::memcmp(magic.data(), kMetadataBlockMagic, magic.size()) != 0) {
        result.add(ValidationCode::invalid_metadata_magic,
                   "Metadata block magic must be \"OPXM\".");
    }
    if (metadata.version_major != kMetadataBlockVersionMajor ||
        metadata.version_minor > kMetadataBlockVersionMinor) {
        result.add(ValidationCode::unsupported_version,
                   "Supported Metadata block version is 1.0.");
    }
    if ((metadata.flags & ~kKnownMetadataFlags) != 0) {
        result.add(ValidationCode::unsupported_metadata_flags,
                   "Unsupported Metadata block flag bits are set.");
    }
    if (entry_count > kMaxMetadataEntries ||
        entry_count >
            static_cast<std::uint64_t>(
                std::numeric_limits<std::size_t>::max())) {
        result.add(ValidationCode::invalid_metadata_payload,
                   "Metadata entry_count exceeds the reader limit.");
    }
    throw_if_invalid(std::move(result));

    metadata.entries.reserve(static_cast<std::size_t>(entry_count));
    for (std::uint64_t i = 0; i < entry_count; ++i) {
        MetadataEntry entry;
        entry.key = read_string(reader, "metadata.key");

        const std::uint8_t type = reader.read_u8();
        read_zero_padding(reader, 7, "metadata.value_type");
        if (!is_known_metadata_value_type(type)) {
            throw OpxFormatError(single_error(
                ValidationCode::invalid_metadata_payload,
                "Metadata value type " + hex_metadata_value_type(type) +
                    " is unsupported."));
        }

        entry.value.type = static_cast<MetadataValueType>(type);
        switch (entry.value.type) {
        case MetadataValueType::Null:
            break;
        case MetadataValueType::String:
            entry.value.string_value = read_string(reader, "metadata.value");
            break;
        case MetadataValueType::Int64:
            entry.value.int64_value = reader.read_i64();
            break;
        case MetadataValueType::UInt64:
            entry.value.uint64_value = reader.read_u64();
            break;
        case MetadataValueType::Float64:
            entry.value.float64_value = reader.read_f64();
            break;
        case MetadataValueType::Bool: {
            const std::uint8_t bool_value = reader.read_u8();
            read_zero_padding(reader, 7, "metadata.bool");
            if (bool_value > 1U) {
                throw OpxFormatError(single_error(
                    ValidationCode::invalid_metadata_payload,
                    "Metadata bool values must be encoded as 0 or 1."));
            }
            entry.value.bool_value = bool_value != 0;
            break;
        }
        }

        metadata.entries.push_back(std::move(entry));
    }

    result = validate_metadata_block(metadata);
    if (payload_size != 0 && reader.remaining() != 0) {
        result.add(ValidationCode::invalid_metadata_payload,
                   "Metadata payload has trailing bytes.");
    }
    throw_if_invalid(std::move(result));

    return metadata;
}

void write_metadata_block(std::ostream& output,
                          const MetadataBlock& metadata) {
    throw_if_invalid(validate_metadata_block(metadata));

    io::write_bytes(output, kMetadataBlockMagic,
                    sizeof(kMetadataBlockMagic));
    io::write_u16_le(output, metadata.version_major);
    io::write_u16_le(output, metadata.version_minor);
    io::write_u64_le(output, metadata.flags);
    io::write_u64_le(output,
                     static_cast<std::uint64_t>(metadata.entries.size()));

    for (const MetadataEntry& entry : metadata.entries) {
        write_string(output, entry.key);
        const std::uint8_t type = metadata_value_type_value(entry.value.type);
        io::write_bytes(output, &type, sizeof(type));
        write_zero_padding(output, 7);

        switch (entry.value.type) {
        case MetadataValueType::Null:
            break;
        case MetadataValueType::String:
            write_string(output, entry.value.string_value);
            break;
        case MetadataValueType::Int64:
            io::write_i64_le(output, entry.value.int64_value);
            break;
        case MetadataValueType::UInt64:
            io::write_u64_le(output, entry.value.uint64_value);
            break;
        case MetadataValueType::Float64:
            io::write_f64_le(output, entry.value.float64_value);
            break;
        case MetadataValueType::Bool: {
            const std::uint8_t value = entry.value.bool_value ? 1U : 0U;
            io::write_bytes(output, &value, sizeof(value));
            write_zero_padding(output, 7);
            break;
        }
        }
    }
}

MetadataBlock read_metadata_block_file(const std::filesystem::path& path,
                                       std::uint64_t payload_offset,
                                       std::uint64_t payload_size) {
    if (payload_offset > static_cast<std::uint64_t>(
                             std::numeric_limits<std::streamoff>::max())) {
        throw io::BinaryIoError(
            "Metadata payload offset is too large to seek.");
    }

    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw io::BinaryIoError("Failed to open OPX file for reading.");
    }

    input.seekg(static_cast<std::streamoff>(payload_offset));
    if (!input) {
        throw io::BinaryIoError("Failed to seek to Metadata block payload.");
    }

    return read_metadata_block(input, payload_size);
}

MetadataBlock read_metadata_block_file(const std::filesystem::path& path,
                                       const BlockDescriptor& descriptor) {
    return read_metadata_block_file(path, descriptor.payload_offset,
                                    descriptor.payload_size);
}

} // namespace opx
