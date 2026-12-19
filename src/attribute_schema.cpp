#include <opx/attribute_schema.hpp>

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
            throw io::BinaryIoError("Truncated AttributeSchema payload.");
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

std::string hex_attribute_type(std::uint32_t type) {
    std::ostringstream output;
    output << "0x" << std::hex << std::setw(8) << std::setfill('0') << type;
    return output.str();
}

std::string read_string(PayloadReader& reader, const char* field_name) {
    const std::uint64_t byte_length = reader.read_u64();
    if (byte_length > kMaxAttributeStringBytes ||
        byte_length >
            static_cast<std::uint64_t>(
                std::numeric_limits<std::size_t>::max())) {
        throw OpxFormatError(single_error(
            ValidationCode::invalid_attribute_schema,
            std::string(field_name) + " string is too large."));
    }

    std::string value(static_cast<std::size_t>(byte_length), '\0');
    if (!value.empty()) {
        reader.read(value.data(), value.size());
    }

    const std::uint64_t padding = (8U - (byte_length % 8U)) % 8U;
    std::array<char, 8> padding_bytes{};
    if (padding != 0) {
        reader.read(padding_bytes.data(), static_cast<std::size_t>(padding));
        const bool all_zero = std::all_of(
            padding_bytes.begin(),
            padding_bytes.begin() + static_cast<std::ptrdiff_t>(padding),
            [](char value_byte) { return value_byte == '\0'; });
        if (!all_zero) {
            throw OpxFormatError(single_error(
                ValidationCode::nonzero_alignment_padding,
                std::string(field_name) + " string padding must be zero."));
        }
    }

    return value;
}

void write_string(std::ostream& output, const std::string& value) {
    io::write_u64_le(output, static_cast<std::uint64_t>(value.size()));
    if (!value.empty()) {
        io::write_bytes(output, value.data(), value.size());
    }

    const std::uint64_t padding = (8U - (value.size() % 8U)) % 8U;
    const std::array<char, 8> padding_bytes{};
    if (padding != 0) {
        io::write_bytes(output, padding_bytes.data(),
                        static_cast<std::size_t>(padding));
    }
}

void write_descriptor_fixed_fields(std::ostream& output,
                                   const AttributeDescriptor& descriptor) {
    io::write_u32_le(output, attribute_type_value(descriptor.type));
    io::write_u16_le(output, descriptor.component_count);

    const std::uint8_t no_data_present =
        descriptor.no_data_present ? 1U : 0U;
    io::write_bytes(output, &no_data_present, sizeof(no_data_present));

    const std::uint8_t reserved = 0;
    io::write_bytes(output, &reserved, sizeof(reserved));

    io::write_u64_le(output, descriptor.flags);
    io::write_i64_le(output, descriptor.scale.numerator);
    io::write_i64_le(output, descriptor.scale.denominator);
    io::write_i64_le(output, descriptor.offset);
    io::write_i64_le(output, descriptor.no_data_i64);
    io::write_u64_le(output, descriptor.no_data_u64);
    io::write_f64_le(output, descriptor.no_data_f64);
}

AttributeDescriptor read_descriptor(PayloadReader& reader) {
    AttributeDescriptor descriptor;
    descriptor.type = static_cast<AttributeType>(reader.read_u32());
    descriptor.component_count = reader.read_u16();

    const std::uint8_t no_data_present = reader.read_u8();
    const std::uint8_t reserved = reader.read_u8();
    descriptor.flags = reader.read_u64();
    descriptor.scale.numerator = reader.read_i64();
    descriptor.scale.denominator = reader.read_i64();
    descriptor.offset = reader.read_i64();
    descriptor.no_data_i64 = reader.read_i64();
    descriptor.no_data_u64 = reader.read_u64();
    descriptor.no_data_f64 = reader.read_f64();

    ValidationResult result;
    if (no_data_present > 1U) {
        result.add(ValidationCode::invalid_attribute_descriptor,
                   "AttributeDescriptor no_data_present must be 0 or 1.");
    }
    descriptor.no_data_present = no_data_present != 0;
    if (reserved != 0) {
        result.add(ValidationCode::nonzero_reserved_bytes,
                   "AttributeDescriptor reserved byte must be zero.");
    }
    throw_if_invalid(std::move(result));

    descriptor.name = read_string(reader, "attribute.name");
    descriptor.unit = read_string(reader, "attribute.unit");
    return descriptor;
}

} // namespace

AttributeDescriptor& AttributeSchema::add_attribute(
    std::string name,
    AttributeType type,
    std::uint16_t component_count) {
    AttributeDescriptor descriptor;
    descriptor.name = std::move(name);
    descriptor.type = type;
    descriptor.component_count = component_count;
    attributes.push_back(std::move(descriptor));
    return attributes.back();
}

AttributeDescriptor& AttributeSchema::add_int8(std::string name,
                                               std::uint16_t component_count) {
    return add_attribute(std::move(name), AttributeType::Int8,
                         component_count);
}

AttributeDescriptor& AttributeSchema::add_uint8(std::string name,
                                                std::uint16_t component_count) {
    return add_attribute(std::move(name), AttributeType::UInt8,
                         component_count);
}

AttributeDescriptor& AttributeSchema::add_int16(std::string name,
                                                std::uint16_t component_count) {
    return add_attribute(std::move(name), AttributeType::Int16,
                         component_count);
}

AttributeDescriptor& AttributeSchema::add_uint16(
    std::string name,
    std::uint16_t component_count) {
    return add_attribute(std::move(name), AttributeType::UInt16,
                         component_count);
}

AttributeDescriptor& AttributeSchema::add_int32(std::string name,
                                                std::uint16_t component_count) {
    return add_attribute(std::move(name), AttributeType::Int32,
                         component_count);
}

AttributeDescriptor& AttributeSchema::add_uint32(
    std::string name,
    std::uint16_t component_count) {
    return add_attribute(std::move(name), AttributeType::UInt32,
                         component_count);
}

AttributeDescriptor& AttributeSchema::add_int64(std::string name,
                                                std::uint16_t component_count) {
    return add_attribute(std::move(name), AttributeType::Int64,
                         component_count);
}

AttributeDescriptor& AttributeSchema::add_uint64(
    std::string name,
    std::uint16_t component_count) {
    return add_attribute(std::move(name), AttributeType::UInt64,
                         component_count);
}

AttributeDescriptor& AttributeSchema::add_float32(
    std::string name,
    std::uint16_t component_count) {
    return add_attribute(std::move(name), AttributeType::Float32,
                         component_count);
}

AttributeDescriptor& AttributeSchema::add_float64(
    std::string name,
    std::uint16_t component_count) {
    return add_attribute(std::move(name), AttributeType::Float64,
                         component_count);
}

const AttributeDescriptor* AttributeSchema::find(
    const std::string& name) const noexcept {
    const auto found = std::find_if(
        attributes.begin(), attributes.end(),
        [&name](const AttributeDescriptor& descriptor) {
            return descriptor.name == name;
        });
    return found == attributes.end() ? nullptr : &*found;
}

std::uint32_t attribute_type_value(AttributeType type) noexcept {
    return static_cast<std::uint32_t>(type);
}

bool is_known_attribute_type(std::uint32_t type) noexcept {
    switch (static_cast<AttributeType>(type)) {
    case AttributeType::Int8:
    case AttributeType::UInt8:
    case AttributeType::Int16:
    case AttributeType::UInt16:
    case AttributeType::Int32:
    case AttributeType::UInt32:
    case AttributeType::Int64:
    case AttributeType::UInt64:
    case AttributeType::Float32:
    case AttributeType::Float64:
        return true;
    }
    return false;
}

std::string attribute_type_name(AttributeType type) {
    switch (type) {
    case AttributeType::Int8:
        return "Int8";
    case AttributeType::UInt8:
        return "UInt8";
    case AttributeType::Int16:
        return "Int16";
    case AttributeType::UInt16:
        return "UInt16";
    case AttributeType::Int32:
        return "Int32";
    case AttributeType::UInt32:
        return "UInt32";
    case AttributeType::Int64:
        return "Int64";
    case AttributeType::UInt64:
        return "UInt64";
    case AttributeType::Float32:
        return "Float32";
    case AttributeType::Float64:
        return "Float64";
    }
    return "Unknown(" + hex_attribute_type(attribute_type_value(type)) + ")";
}

std::uint64_t attribute_type_size(AttributeType type) noexcept {
    switch (type) {
    case AttributeType::Int8:
    case AttributeType::UInt8:
        return 1;
    case AttributeType::Int16:
    case AttributeType::UInt16:
        return 2;
    case AttributeType::Int32:
    case AttributeType::UInt32:
    case AttributeType::Float32:
        return 4;
    case AttributeType::Int64:
    case AttributeType::UInt64:
    case AttributeType::Float64:
        return 8;
    }
    return 0;
}

bool attribute_type_is_float(AttributeType type) noexcept {
    return type == AttributeType::Float32 || type == AttributeType::Float64;
}

bool attribute_type_is_signed_integer(AttributeType type) noexcept {
    return type == AttributeType::Int8 || type == AttributeType::Int16 ||
           type == AttributeType::Int32 || type == AttributeType::Int64;
}

std::uint64_t attribute_schema_serialized_size(
    const AttributeSchema& schema) noexcept {
    std::uint64_t total = kAttributeSchemaHeaderSize;

    for (const AttributeDescriptor& descriptor : schema.attributes) {
        std::uint64_t next = 0;
        if (!checked_add(total, kAttributeDescriptorFixedSize, next)) {
            return std::numeric_limits<std::uint64_t>::max();
        }
        total = next;

        const std::uint64_t string_sizes[] = {
            static_cast<std::uint64_t>(descriptor.name.size()),
            static_cast<std::uint64_t>(descriptor.unit.size())};
        for (const std::uint64_t string_size : string_sizes) {
            if (!checked_add(total, padded_string_size(string_size), next)) {
                return std::numeric_limits<std::uint64_t>::max();
            }
            total = next;
        }
    }

    return total;
}

AttributeSchema read_attribute_schema(std::istream& input,
                                      std::uint64_t payload_size) {
    if (payload_size != 0 && payload_size < kAttributeSchemaHeaderSize) {
        throw io::BinaryIoError("Truncated AttributeSchema payload.");
    }

    PayloadReader reader(input, payload_size);
    std::array<char, 4> magic{};
    reader.read(magic.data(), magic.size());

    AttributeSchema schema;
    schema.version_major = reader.read_u16();
    schema.version_minor = reader.read_u16();
    schema.schema_id = reader.read_u32();
    const std::uint32_t attribute_count = reader.read_u32();
    const std::uint64_t reserved = reader.read_u64();

    ValidationResult result;
    if (std::memcmp(magic.data(), kAttributeSchemaMagic, magic.size()) != 0) {
        result.add(ValidationCode::invalid_attribute_schema_magic,
                   "AttributeSchema magic must be \"OPXA\".");
    }
    if (schema.version_major != kAttributeSchemaVersionMajor ||
        schema.version_minor > kAttributeSchemaVersionMinor) {
        result.add(ValidationCode::unsupported_version,
                   "Supported AttributeSchema version is 1.0.");
    }
    if (attribute_count > kMaxAttributeDescriptors) {
        result.add(ValidationCode::invalid_attribute_schema,
                   "AttributeSchema descriptor count exceeds the reader "
                   "limit.");
    }
    if (reserved != 0) {
        result.add(ValidationCode::nonzero_reserved_bytes,
                   "AttributeSchema reserved bytes must be zero.");
    }
    throw_if_invalid(std::move(result));

    schema.attributes.reserve(attribute_count);
    for (std::uint32_t i = 0; i < attribute_count; ++i) {
        schema.attributes.push_back(read_descriptor(reader));
    }

    result = validate_attribute_schema(schema);
    if (payload_size != 0 && reader.remaining() != 0) {
        result.add(ValidationCode::invalid_attribute_schema,
                   "AttributeSchema payload has trailing bytes.");
    }
    throw_if_invalid(std::move(result));

    return schema;
}

void write_attribute_schema(std::ostream& output,
                            const AttributeSchema& schema) {
    throw_if_invalid(validate_attribute_schema(schema));

    io::write_bytes(output, kAttributeSchemaMagic,
                    sizeof(kAttributeSchemaMagic));
    io::write_u16_le(output, schema.version_major);
    io::write_u16_le(output, schema.version_minor);
    io::write_u32_le(output, schema.schema_id);
    io::write_u32_le(output,
                     static_cast<std::uint32_t>(schema.attributes.size()));

    // Reserved bytes keep the descriptor array 8-byte aligned for future
    // schema-level fields without relying on C++ struct padding.
    io::write_u64_le(output, 0);

    for (const AttributeDescriptor& descriptor : schema.attributes) {
        write_descriptor_fixed_fields(output, descriptor);
        write_string(output, descriptor.name);
        write_string(output, descriptor.unit);
    }
}

AttributeSchema read_attribute_schema_file(const std::filesystem::path& path,
                                           std::uint64_t payload_offset,
                                           std::uint64_t payload_size) {
    if (payload_offset > static_cast<std::uint64_t>(
                             std::numeric_limits<std::streamoff>::max())) {
        throw io::BinaryIoError(
            "AttributeSchema payload offset is too large to seek.");
    }

    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw io::BinaryIoError("Failed to open OPX file for reading.");
    }

    input.seekg(static_cast<std::streamoff>(payload_offset));
    if (!input) {
        throw io::BinaryIoError(
            "Failed to seek to AttributeSchema payload.");
    }

    return read_attribute_schema(input, payload_size);
}

} // namespace opx
