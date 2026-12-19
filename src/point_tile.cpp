#include <opx/point_tile.hpp>

#include <opx/binary_io.hpp>
#include <opx/validation.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <ios>
#include <limits>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace opx {

namespace {

bool checked_add(std::uint64_t left,
                 std::uint64_t right,
                 std::uint64_t& result) noexcept {
    if (right > std::numeric_limits<std::uint64_t>::max() - left) {
        return false;
    }
    result = left + right;
    return true;
}

bool checked_mul(std::uint64_t left,
                 std::uint64_t right,
                 std::uint64_t& result) noexcept {
    if (left != 0 &&
        right > std::numeric_limits<std::uint64_t>::max() / left) {
        return false;
    }
    result = left * right;
    return true;
}

bool align_up_to_8(std::uint64_t value, std::uint64_t& aligned) noexcept {
    const std::uint64_t padding = (8U - (value % 8U)) % 8U;
    return checked_add(value, padding, aligned);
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

    std::vector<std::uint8_t> read_bytes_vector(std::uint64_t size,
                                                const char* field_name) {
        if (size > static_cast<std::uint64_t>(
                       std::numeric_limits<std::size_t>::max())) {
            throw io::BinaryIoError(
                std::string(field_name) +
                " is too large for this platform.");
        }
        std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
        if (!bytes.empty()) {
            read(bytes.data(), bytes.size());
        }
        return bytes;
    }

    std::uint8_t read_u8() {
        std::uint8_t value = 0;
        read(&value, sizeof(value));
        return value;
    }

    std::int8_t read_i8() {
        const std::uint8_t value = read_u8();
        return std::bit_cast<std::int8_t>(value);
    }

    std::uint16_t read_u16() {
        require(2);
        const std::uint16_t value = io::read_u16_le(input_);
        consume(2);
        return value;
    }

    std::int16_t read_i16() {
        return std::bit_cast<std::int16_t>(read_u16());
    }

    std::uint32_t read_u32() {
        require(4);
        const std::uint32_t value = io::read_u32_le(input_);
        consume(4);
        return value;
    }

    std::int32_t read_i32() {
        return std::bit_cast<std::int32_t>(read_u32());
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

    float read_f32() {
        require(4);
        const float value = io::read_f32_le(input_);
        consume(4);
        return value;
    }

    double read_f64() {
        require(8);
        const double value = io::read_f64_le(input_);
        consume(8);
        return value;
    }

    void align_to_8(const char* field_name) {
        const std::uint64_t padding = (8U - (offset_ % 8U)) % 8U;
        std::array<char, 8> padding_bytes{};
        if (padding == 0) {
            return;
        }

        read(padding_bytes.data(), static_cast<std::size_t>(padding));
        const bool all_zero = std::all_of(
            padding_bytes.begin(),
            padding_bytes.begin() + static_cast<std::ptrdiff_t>(padding),
            [](char value) { return value == '\0'; });
        if (!all_zero) {
            throw OpxFormatError(single_error(
                ValidationCode::nonzero_alignment_padding,
                std::string(field_name) + " alignment padding must be zero."));
        }
    }

    void require_stream_bytes(std::uint64_t byte_size,
                              const char* stream_name) const {
        if (bounded_ && byte_size > remaining_) {
            throw io::BinaryIoError(
                std::string("Truncated PointTile ") + stream_name +
                " stream.");
        }
    }

private:
    void require(std::uint64_t size) const {
        if (bounded_ && size > remaining_) {
            throw io::BinaryIoError("Truncated PointTile payload.");
        }
    }

    void consume(std::uint64_t size) noexcept {
        offset_ += size;
        if (bounded_) {
            remaining_ -= size;
        }
    }

    std::istream& input_;
    bool bounded_;
    std::uint64_t remaining_;
    std::uint64_t offset_ = 0;
};

class ByteReader {
public:
    explicit ByteReader(const std::vector<std::uint8_t>& bytes) noexcept
        : bytes_(bytes) {}

    [[nodiscard]] bool done() const noexcept {
        return offset_ == bytes_.size();
    }

    std::uint8_t read_u8() {
        require(1);
        return bytes_[offset_++];
    }

    std::int8_t read_i8() {
        return std::bit_cast<std::int8_t>(read_u8());
    }

    std::uint16_t read_u16() {
        require(2);
        const std::uint16_t value =
            static_cast<std::uint16_t>(bytes_[offset_]) |
            static_cast<std::uint16_t>(
                static_cast<std::uint16_t>(bytes_[offset_ + 1U]) << 8U);
        offset_ += 2U;
        return value;
    }

    std::int16_t read_i16() {
        return std::bit_cast<std::int16_t>(read_u16());
    }

    std::uint32_t read_u32() {
        require(4);
        std::uint32_t value = 0;
        for (std::size_t i = 0; i < 4U; ++i) {
            value |= static_cast<std::uint32_t>(bytes_[offset_ + i])
                     << (8U * i);
        }
        offset_ += 4U;
        return value;
    }

    std::int32_t read_i32() {
        return std::bit_cast<std::int32_t>(read_u32());
    }

    std::uint64_t read_u64() {
        require(8);
        std::uint64_t value = 0;
        for (std::size_t i = 0; i < 8U; ++i) {
            value |= static_cast<std::uint64_t>(bytes_[offset_ + i])
                     << (8U * i);
        }
        offset_ += 8U;
        return value;
    }

    std::int64_t read_i64() {
        return std::bit_cast<std::int64_t>(read_u64());
    }

    float read_f32() {
        return std::bit_cast<float>(read_u32());
    }

    double read_f64() {
        return std::bit_cast<double>(read_u64());
    }

private:
    void require(std::size_t size) const {
        if (size > bytes_.size() - offset_) {
            throw io::BinaryIoError("Truncated decompressed PointTile stream.");
        }
    }

    const std::vector<std::uint8_t>& bytes_;
    std::size_t offset_ = 0;
};

std::string hex_position_delta_type(std::uint32_t type) {
    std::ostringstream output;
    output << "0x" << std::hex << std::setw(8) << std::setfill('0') << type;
    return output.str();
}

std::string read_schema_string(PayloadReader& reader, const char* field_name) {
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
    reader.align_to_8(field_name);
    return value;
}

AttributeDescriptor read_embedded_descriptor(PayloadReader& reader) {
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

    descriptor.name = read_schema_string(reader, "attribute.name");
    descriptor.unit = read_schema_string(reader, "attribute.unit");
    return descriptor;
}

AttributeSchema read_embedded_attribute_schema(PayloadReader& reader) {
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
                   "Embedded AttributeSchema magic must be \"OPXA\".");
    }
    if (schema.version_major != kAttributeSchemaVersionMajor ||
        schema.version_minor > kAttributeSchemaVersionMinor) {
        result.add(ValidationCode::unsupported_version,
                   "Supported AttributeSchema version is 1.0.");
    }
    if (attribute_count > kMaxAttributeDescriptors) {
        result.add(ValidationCode::invalid_attribute_schema,
                   "Embedded AttributeSchema descriptor count exceeds the "
                   "reader limit.");
    }
    if (reserved != 0) {
        result.add(ValidationCode::nonzero_reserved_bytes,
                   "Embedded AttributeSchema reserved bytes must be zero.");
    }
    throw_if_invalid(std::move(result));

    schema.attributes.reserve(attribute_count);
    for (std::uint32_t i = 0; i < attribute_count; ++i) {
        schema.attributes.push_back(read_embedded_descriptor(reader));
    }

    throw_if_invalid(validate_attribute_schema(schema));
    return schema;
}

std::uint64_t stream_byte_size(std::uint64_t point_count,
                               std::uint64_t element_size) {
    std::uint64_t byte_size = 0;
    if (!checked_mul(point_count, element_size, byte_size)) {
        throw io::BinaryIoError("PointTile stream byte size overflows uint64.");
    }
    return byte_size;
}

std::size_t checked_point_count(std::uint64_t point_count,
                                std::uint64_t element_size,
                                const char* stream_name,
                                const PayloadReader& reader) {
    const std::uint64_t byte_size =
        stream_byte_size(point_count, element_size);
    reader.require_stream_bytes(byte_size, stream_name);
    if (point_count >
        static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max())) {
        throw io::BinaryIoError(
            std::string("PointTile ") + stream_name +
            " stream is too large for this platform.");
    }
    return static_cast<std::size_t>(point_count);
}

std::vector<std::int32_t> read_i32_stream(PayloadReader& reader,
                                          std::uint64_t point_count,
                                          const char* stream_name) {
    const std::size_t count =
        checked_point_count(point_count, 4, stream_name, reader);
    std::vector<std::int32_t> values;
    values.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        values.push_back(reader.read_i32());
    }
    return values;
}

std::vector<std::int64_t> read_i64_stream(PayloadReader& reader,
                                          std::uint64_t point_count,
                                          const char* stream_name) {
    const std::size_t count =
        checked_point_count(point_count, 8, stream_name, reader);
    std::vector<std::int64_t> values;
    values.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        values.push_back(reader.read_i64());
    }
    return values;
}

CompressionDescriptor read_compression_descriptor(PayloadReader& reader) {
    CompressionDescriptor descriptor;
    const std::uint32_t codec = reader.read_u32();
    const std::uint32_t reserved = reader.read_u32();
    descriptor.uncompressed_size = reader.read_u64();
    descriptor.compressed_size = reader.read_u64();
    descriptor.flags = reader.read_u64();

    ValidationResult result;
    if (!is_known_compression_codec(codec)) {
        result.add(ValidationCode::unsupported_compression_codec,
                   "PointTile stream compression codec is unknown.");
    }
    if (reserved != 0) {
        result.add(ValidationCode::nonzero_reserved_bytes,
                   "CompressionDescriptor reserved bytes must be zero.");
    }
    throw_if_invalid(std::move(result));

    descriptor.codec = static_cast<CompressionCodec>(codec);
    return descriptor;
}

void write_compression_descriptor(std::ostream& output,
                                  const CompressionDescriptor& descriptor) {
    io::write_u32_le(output, compression_codec_value(descriptor.codec));
    io::write_u32_le(output, 0);
    io::write_u64_le(output, descriptor.uncompressed_size);
    io::write_u64_le(output, descriptor.compressed_size);
    io::write_u64_le(output, descriptor.flags);
}

void append_u8(std::vector<std::uint8_t>& output, std::uint8_t value) {
    output.push_back(value);
}

void append_u16_le(std::vector<std::uint8_t>& output, std::uint16_t value) {
    output.push_back(static_cast<std::uint8_t>(value & 0xffU));
    output.push_back(static_cast<std::uint8_t>((value >> 8U) & 0xffU));
}

void append_u32_le(std::vector<std::uint8_t>& output, std::uint32_t value) {
    for (int i = 0; i < 4; ++i) {
        output.push_back(static_cast<std::uint8_t>(
            (value >> (8U * static_cast<unsigned>(i))) & 0xffU));
    }
}

void append_u64_le(std::vector<std::uint8_t>& output, std::uint64_t value) {
    for (int i = 0; i < 8; ++i) {
        output.push_back(static_cast<std::uint8_t>(
            (value >> (8U * static_cast<unsigned>(i))) & 0xffU));
    }
}

void append_i8(std::vector<std::uint8_t>& output, std::int8_t value) {
    append_u8(output, std::bit_cast<std::uint8_t>(value));
}

void append_i16_le(std::vector<std::uint8_t>& output, std::int16_t value) {
    append_u16_le(output, std::bit_cast<std::uint16_t>(value));
}

void append_i32_le(std::vector<std::uint8_t>& output, std::int32_t value) {
    append_u32_le(output, std::bit_cast<std::uint32_t>(value));
}

void append_i64_le(std::vector<std::uint8_t>& output, std::int64_t value) {
    append_u64_le(output, std::bit_cast<std::uint64_t>(value));
}

void append_f32_le(std::vector<std::uint8_t>& output, float value) {
    append_u32_le(output, std::bit_cast<std::uint32_t>(value));
}

void append_f64_le(std::vector<std::uint8_t>& output, double value) {
    append_u64_le(output, std::bit_cast<std::uint64_t>(value));
}

void write_alignment_padding(std::ostream& output, std::uint64_t& offset) {
    std::uint64_t aligned = 0;
    if (!align_up_to_8(offset, aligned)) {
        throw io::BinaryIoError("PointTile padding offset overflows uint64.");
    }
    const std::uint64_t padding = aligned - offset;
    const std::array<char, 8> padding_bytes{};
    if (padding != 0) {
        io::write_bytes(output, padding_bytes.data(),
                        static_cast<std::size_t>(padding));
        offset = aligned;
    }
}

AttributeValueStream read_attribute_stream(PayloadReader& reader,
                                           const AttributeDescriptor& attribute,
                                           std::uint16_t component_index,
                                           std::uint64_t point_count) {
    AttributeValueStream stream;
    stream.attribute_name = attribute.name;
    stream.component_index = component_index;
    stream.type = attribute.type;

    const std::size_t count = checked_point_count(
        point_count, attribute_type_size(attribute.type),
        attribute.name.c_str(), reader);
    switch (attribute.type) {
    case AttributeType::Int8:
        stream.signed_values.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            stream.signed_values.push_back(reader.read_i8());
        }
        break;
    case AttributeType::UInt8:
        stream.unsigned_values.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            stream.unsigned_values.push_back(reader.read_u8());
        }
        break;
    case AttributeType::Int16:
        stream.signed_values.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            stream.signed_values.push_back(reader.read_i16());
        }
        break;
    case AttributeType::UInt16:
        stream.unsigned_values.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            stream.unsigned_values.push_back(reader.read_u16());
        }
        break;
    case AttributeType::Int32:
        stream.signed_values.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            stream.signed_values.push_back(reader.read_i32());
        }
        break;
    case AttributeType::UInt32:
        stream.unsigned_values.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            stream.unsigned_values.push_back(reader.read_u32());
        }
        break;
    case AttributeType::Int64:
        stream.signed_values.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            stream.signed_values.push_back(reader.read_i64());
        }
        break;
    case AttributeType::UInt64:
        stream.unsigned_values.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            stream.unsigned_values.push_back(reader.read_u64());
        }
        break;
    case AttributeType::Float32:
        stream.float_values.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            stream.float_values.push_back(reader.read_f32());
        }
        break;
    case AttributeType::Float64:
        stream.float_values.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            stream.float_values.push_back(reader.read_f64());
        }
        break;
    }

    return stream;
}

const AttributeValueStream* find_stream(const PointTile& tile,
                                        const std::string& attribute_name,
                                        std::uint16_t component_index) {
    const auto found = std::find_if(
        tile.attribute_streams.begin(), tile.attribute_streams.end(),
        [&attribute_name, component_index](const AttributeValueStream& stream) {
            return stream.attribute_name == attribute_name &&
                   stream.component_index == component_index;
        });
    return found == tile.attribute_streams.end() ? nullptr : &*found;
}

std::vector<std::uint8_t> i32_stream_bytes(
    const std::vector<std::int32_t>& values) {
    std::vector<std::uint8_t> bytes;
    bytes.reserve(values.size() * 4U);
    for (const std::int32_t value : values) {
        append_i32_le(bytes, value);
    }
    return bytes;
}

std::vector<std::uint8_t> i64_stream_bytes(
    const std::vector<std::int64_t>& values) {
    std::vector<std::uint8_t> bytes;
    bytes.reserve(values.size() * 8U);
    for (const std::int64_t value : values) {
        append_i64_le(bytes, value);
    }
    return bytes;
}

std::vector<std::uint8_t> attribute_stream_bytes(
    const AttributeValueStream& stream) {
    std::vector<std::uint8_t> bytes;
    switch (stream.type) {
    case AttributeType::Int8:
        bytes.reserve(stream.signed_values.size());
        for (const std::int64_t value : stream.signed_values) {
            append_i8(bytes, static_cast<std::int8_t>(value));
        }
        break;
    case AttributeType::UInt8:
        bytes.reserve(stream.unsigned_values.size());
        for (const std::uint64_t value : stream.unsigned_values) {
            append_u8(bytes, static_cast<std::uint8_t>(value));
        }
        break;
    case AttributeType::Int16:
        bytes.reserve(stream.signed_values.size() * 2U);
        for (const std::int64_t value : stream.signed_values) {
            append_i16_le(bytes, static_cast<std::int16_t>(value));
        }
        break;
    case AttributeType::UInt16:
        bytes.reserve(stream.unsigned_values.size() * 2U);
        for (const std::uint64_t value : stream.unsigned_values) {
            append_u16_le(bytes, static_cast<std::uint16_t>(value));
        }
        break;
    case AttributeType::Int32:
        bytes.reserve(stream.signed_values.size() * 4U);
        for (const std::int64_t value : stream.signed_values) {
            append_i32_le(bytes, static_cast<std::int32_t>(value));
        }
        break;
    case AttributeType::UInt32:
        bytes.reserve(stream.unsigned_values.size() * 4U);
        for (const std::uint64_t value : stream.unsigned_values) {
            append_u32_le(bytes, static_cast<std::uint32_t>(value));
        }
        break;
    case AttributeType::Int64:
        bytes.reserve(stream.signed_values.size() * 8U);
        for (const std::int64_t value : stream.signed_values) {
            append_i64_le(bytes, value);
        }
        break;
    case AttributeType::UInt64:
        bytes.reserve(stream.unsigned_values.size() * 8U);
        for (const std::uint64_t value : stream.unsigned_values) {
            append_u64_le(bytes, value);
        }
        break;
    case AttributeType::Float32:
        bytes.reserve(stream.float_values.size() * 4U);
        for (const double value : stream.float_values) {
            append_f32_le(bytes, static_cast<float>(value));
        }
        break;
    case AttributeType::Float64:
        bytes.reserve(stream.float_values.size() * 8U);
        for (const double value : stream.float_values) {
            append_f64_le(bytes, value);
        }
        break;
    }
    return bytes;
}

std::vector<std::int32_t> parse_i32_stream(
    const std::vector<std::uint8_t>& bytes,
    std::uint64_t point_count,
    const char* stream_name) {
    const std::uint64_t expected_size = stream_byte_size(point_count, 4);
    if (bytes.size() != expected_size) {
        throw io::BinaryIoError(std::string("PointTile ") + stream_name +
                                " stream byte count is invalid.");
    }
    std::vector<std::int32_t> values(static_cast<std::size_t>(point_count));
    if constexpr (std::endian::native == std::endian::little) {
        // The disk representation is explicitly little-endian. A checked
        // bulk copy preserves every bit while avoiding per-value assembly on
        // the overwhelmingly common native little-endian platforms.
        if (!bytes.empty()) {
            std::memcpy(values.data(), bytes.data(), bytes.size());
        }
        return values;
    }

    ByteReader reader(bytes);
    for (std::uint64_t i = 0; i < point_count; ++i) {
        values[static_cast<std::size_t>(i)] = reader.read_i32();
    }
    return values;
}

std::vector<std::int64_t> parse_i64_stream(
    const std::vector<std::uint8_t>& bytes,
    std::uint64_t point_count,
    const char* stream_name) {
    const std::uint64_t expected_size = stream_byte_size(point_count, 8);
    if (bytes.size() != expected_size) {
        throw io::BinaryIoError(std::string("PointTile ") + stream_name +
                                " stream byte count is invalid.");
    }
    std::vector<std::int64_t> values(static_cast<std::size_t>(point_count));
    if constexpr (std::endian::native == std::endian::little) {
        if (!bytes.empty()) {
            std::memcpy(values.data(), bytes.data(), bytes.size());
        }
        return values;
    }

    ByteReader reader(bytes);
    for (std::uint64_t i = 0; i < point_count; ++i) {
        values[static_cast<std::size_t>(i)] = reader.read_i64();
    }
    return values;
}

AttributeValueStream parse_attribute_stream(
    const std::vector<std::uint8_t>& bytes,
    const AttributeDescriptor& attribute,
    std::uint16_t component_index,
    std::uint64_t point_count) {
    const std::uint64_t expected_size =
        stream_byte_size(point_count, attribute_type_size(attribute.type));
    if (bytes.size() != expected_size) {
        throw io::BinaryIoError("PointTile attribute stream byte count is "
                                "invalid.");
    }

    AttributeValueStream stream;
    stream.attribute_name = attribute.name;
    stream.component_index = component_index;
    stream.type = attribute.type;
    ByteReader reader(bytes);

    const std::size_t count = static_cast<std::size_t>(point_count);
    switch (attribute.type) {
    case AttributeType::Int8:
        stream.signed_values.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            stream.signed_values.push_back(reader.read_i8());
        }
        break;
    case AttributeType::UInt8:
        stream.unsigned_values.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            stream.unsigned_values.push_back(reader.read_u8());
        }
        break;
    case AttributeType::Int16:
        stream.signed_values.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            stream.signed_values.push_back(reader.read_i16());
        }
        break;
    case AttributeType::UInt16:
        stream.unsigned_values.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            stream.unsigned_values.push_back(reader.read_u16());
        }
        break;
    case AttributeType::Int32:
        stream.signed_values.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            stream.signed_values.push_back(reader.read_i32());
        }
        break;
    case AttributeType::UInt32:
        stream.unsigned_values.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            stream.unsigned_values.push_back(reader.read_u32());
        }
        break;
    case AttributeType::Int64:
        stream.signed_values.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            stream.signed_values.push_back(reader.read_i64());
        }
        break;
    case AttributeType::UInt64:
        stream.unsigned_values.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            stream.unsigned_values.push_back(reader.read_u64());
        }
        break;
    case AttributeType::Float32:
        stream.float_values.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            stream.float_values.push_back(reader.read_f32());
        }
        break;
    case AttributeType::Float64:
        stream.float_values.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            stream.float_values.push_back(reader.read_f64());
        }
        break;
    }

    if (!reader.done()) {
        throw io::BinaryIoError("PointTile decompressed stream has trailing "
                                "bytes.");
    }
    return stream;
}

std::uint64_t add_aligned_stream_size(std::uint64_t total,
                                      std::uint64_t byte_size) noexcept {
    std::uint64_t aligned = 0;
    if (!align_up_to_8(total, aligned)) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    std::uint64_t next = 0;
    if (!checked_add(aligned, byte_size, next)) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return next;
}

struct PreparedStream {
    CompressionDescriptor descriptor;
    std::vector<std::uint8_t> payload;
    std::uint64_t uncompressed_size = 0;
    bool one_byte_attribute = false;
};

CompressionDescriptor requested_descriptor(const PointTile& tile,
                                           std::uint32_t stream_index) {
    if (tile.stream_compression.empty()) {
        return CompressionDescriptor{};
    }
    return tile.stream_compression[stream_index];
}

void ensure_stream_compression_size(const PointTile& tile) {
    if (!tile.stream_compression.empty() &&
        tile.stream_compression.size() != point_tile_stream_count(tile)) {
        throw OpxFormatError(single_error(
            ValidationCode::invalid_compression_payload,
            "PointTile stream_compression size must be empty or match "
            "stream_count."));
    }
}

PreparedStream prepare_stream(const CompressionDescriptor& requested,
                              std::vector<std::uint8_t> raw,
                              bool one_byte_attribute) {
    if (requested.codec == CompressionCodec::RleUInt8 &&
        !one_byte_attribute) {
        throw OpxFormatError(single_error(
            ValidationCode::unsupported_compression_codec,
            "RleUInt8 compression is supported only for one-byte attribute "
            "streams."));
    }

    PreparedStream stream;
    stream.one_byte_attribute = one_byte_attribute;
    stream.uncompressed_size = static_cast<std::uint64_t>(raw.size());
    stream.descriptor = requested;
    stream.descriptor.uncompressed_size = stream.uncompressed_size;
    stream.descriptor.flags = requested.flags;
    try {
        stream.payload = compress_bytes(requested.codec, raw);
    } catch (const CompressionError& error) {
        throw OpxFormatError(single_error(
            ValidationCode::unsupported_compression_codec, error.what()));
    }
    stream.descriptor.compressed_size =
        static_cast<std::uint64_t>(stream.payload.size());
    return stream;
}

std::vector<PreparedStream> prepare_streams(const PointTile& tile) {
    ensure_stream_compression_size(tile);

    std::vector<PreparedStream> streams;
    const std::uint32_t stream_count = point_tile_stream_count(tile);
    streams.reserve(stream_count);

    std::uint32_t stream_index = 0;
    if (tile.position_delta_type == PositionDeltaType::Int32) {
        streams.push_back(prepare_stream(
            requested_descriptor(tile, stream_index++),
            i32_stream_bytes(tile.positions.x_i32),
            false));
        streams.push_back(prepare_stream(
            requested_descriptor(tile, stream_index++),
            i32_stream_bytes(tile.positions.y_i32),
            false));
        streams.push_back(prepare_stream(
            requested_descriptor(tile, stream_index++),
            i32_stream_bytes(tile.positions.z_i32),
            false));
    } else {
        streams.push_back(prepare_stream(
            requested_descriptor(tile, stream_index++),
            i64_stream_bytes(tile.positions.x_i64),
            false));
        streams.push_back(prepare_stream(
            requested_descriptor(tile, stream_index++),
            i64_stream_bytes(tile.positions.y_i64),
            false));
        streams.push_back(prepare_stream(
            requested_descriptor(tile, stream_index++),
            i64_stream_bytes(tile.positions.z_i64),
            false));
    }

    for (const AttributeDescriptor& attribute : tile.schema.attributes) {
        for (std::uint16_t component = 0;
             component < attribute.component_count;
             ++component) {
            const AttributeValueStream* stream =
                find_stream(tile, attribute.name, component);
            if (stream == nullptr) {
                throw OpxFormatError(single_error(
                    ValidationCode::invalid_point_tile_payload,
                    "PointTile is missing an attribute stream."));
            }
            streams.push_back(prepare_stream(
                requested_descriptor(tile, stream_index++),
                attribute_stream_bytes(*stream),
                attribute_type_size(attribute.type) == 1U));
        }
    }

    return streams;
}

} // namespace

std::uint32_t position_delta_type_value(PositionDeltaType type) noexcept {
    return static_cast<std::uint32_t>(type);
}

bool is_known_position_delta_type(std::uint32_t type) noexcept {
    switch (static_cast<PositionDeltaType>(type)) {
    case PositionDeltaType::Int32:
    case PositionDeltaType::Int64:
        return true;
    }
    return false;
}

std::string position_delta_type_name(PositionDeltaType type) {
    switch (type) {
    case PositionDeltaType::Int32:
        return "Int32";
    case PositionDeltaType::Int64:
        return "Int64";
    }
    return "Unknown(" +
           hex_position_delta_type(position_delta_type_value(type)) + ")";
}

std::uint32_t point_tile_stream_count(const PointTile& tile) noexcept {
    std::uint64_t total = 3;
    for (const AttributeDescriptor& attribute : tile.schema.attributes) {
        total += attribute.component_count;
        if (total > std::numeric_limits<std::uint32_t>::max()) {
            return std::numeric_limits<std::uint32_t>::max();
        }
    }
    return static_cast<std::uint32_t>(total);
}

std::uint64_t point_tile_serialized_size(const PointTile& tile) noexcept {
    std::vector<PreparedStream> streams;
    try {
        streams = prepare_streams(tile);
    } catch (...) {
        return std::numeric_limits<std::uint64_t>::max();
    }

    if (tile.version_minor == 0) {
        for (const PreparedStream& stream : streams) {
            if (stream.descriptor.codec != CompressionCodec::None ||
                stream.descriptor.flags != 0) {
                return std::numeric_limits<std::uint64_t>::max();
            }
        }
    }

    std::uint64_t total = kPointTileHeaderSize;
    std::uint64_t next = 0;
    if (!checked_add(total, attribute_schema_serialized_size(tile.schema),
                     next)) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    total = next;

    if (tile.version_minor > 0) {
        if (!checked_mul(static_cast<std::uint64_t>(streams.size()),
                         kCompressionDescriptorSerializedSize,
                         next)) {
            return std::numeric_limits<std::uint64_t>::max();
        }
        if (!checked_add(total, next, total)) {
            return std::numeric_limits<std::uint64_t>::max();
        }
    }

    for (const PreparedStream& stream : streams) {
        total = add_aligned_stream_size(
            total, static_cast<std::uint64_t>(stream.payload.size()));
        if (total == std::numeric_limits<std::uint64_t>::max()) {
            return total;
        }
    }

    std::uint64_t aligned = 0;
    if (!align_up_to_8(total, aligned)) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return aligned;
}

std::uint32_t point_tile_attribute_stream_index(
    const PointTile& tile,
    const std::string& attribute_name,
    std::uint16_t component_index) {
    std::uint32_t stream_index = 3;
    for (const AttributeDescriptor& attribute : tile.schema.attributes) {
        if (attribute.name == attribute_name) {
            if (component_index >= attribute.component_count) {
                throw OpxFormatError(single_error(
                    ValidationCode::invalid_point_tile_payload,
                    "PointTile attribute component index is out of range."));
            }
            return stream_index + component_index;
        }
        stream_index += attribute.component_count;
    }
    throw OpxFormatError(single_error(
        ValidationCode::invalid_point_tile_payload,
        "PointTile attribute \"" + attribute_name + "\" was not found."));
}

void set_point_tile_stream_compression(PointTile& tile,
                                       std::uint32_t stream_index,
                                       CompressionCodec codec) {
    const std::uint32_t stream_count = point_tile_stream_count(tile);
    if (stream_index >= stream_count) {
        throw OpxFormatError(single_error(
            ValidationCode::invalid_point_tile_payload,
            "PointTile compression stream index is out of range."));
    }
    if (tile.stream_compression.empty()) {
        tile.stream_compression.resize(stream_count);
    } else if (tile.stream_compression.size() != stream_count) {
        throw OpxFormatError(single_error(
            ValidationCode::invalid_compression_payload,
            "PointTile stream_compression size must match stream_count."));
    }
    tile.stream_compression[stream_index] = CompressionDescriptor{};
    tile.stream_compression[stream_index].codec = codec;
}

void set_point_tile_attribute_compression(
    PointTile& tile,
    const std::string& attribute_name,
    CompressionCodec codec,
    std::uint16_t component_index) {
    set_point_tile_stream_compression(
        tile,
        point_tile_attribute_stream_index(tile, attribute_name, component_index),
        codec);
}

PointTile read_point_tile_metadata(std::istream& input,
                                   std::uint64_t payload_size) {
    if (payload_size != 0 && payload_size < kPointTileHeaderSize) {
        throw io::BinaryIoError("Truncated PointTile payload.");
    }

    PayloadReader reader(input, payload_size);
    std::array<char, 4> magic{};
    reader.read(magic.data(), magic.size());

    PointTile tile;
    tile.version_major = reader.read_u16();
    tile.version_minor = reader.read_u16();
    tile.flags = reader.read_u64();
    tile.point_count = reader.read_u64();
    const std::uint32_t schema_id = reader.read_u32();
    const std::uint32_t position_delta_type = reader.read_u32();
    tile.declared_stream_count = reader.read_u32();
    const std::uint32_t reserved = reader.read_u32();

    tile.tile_origin.x = reader.read_i64();
    tile.tile_origin.y = reader.read_i64();
    tile.tile_origin.z = reader.read_i64();
    tile.tile_bbox_min_delta.x = reader.read_i64();
    tile.tile_bbox_min_delta.y = reader.read_i64();
    tile.tile_bbox_min_delta.z = reader.read_i64();
    tile.tile_bbox_max_delta.x = reader.read_i64();
    tile.tile_bbox_max_delta.y = reader.read_i64();
    tile.tile_bbox_max_delta.z = reader.read_i64();

    ValidationResult result;
    if (std::memcmp(magic.data(), kPointTileMagic, magic.size()) != 0) {
        result.add(ValidationCode::invalid_point_tile_magic,
                   "PointTile magic must be \"OPXT\".");
    }
    if (tile.version_major != kPointTileVersionMajor ||
        tile.version_minor > kPointTileVersionMinor) {
        result.add(ValidationCode::unsupported_version,
                   "Supported PointTile versions are 1.0 and 1.1.");
    }
    if ((tile.flags & ~kKnownPointTileFlags) != 0) {
        result.add(ValidationCode::unsupported_point_tile_flags,
                   "Unsupported PointTile flag bits are set.");
    }
    if (!is_known_position_delta_type(position_delta_type)) {
        result.add(ValidationCode::invalid_point_tile_payload,
                   "PointTile position_delta_type is unsupported.");
    }
    if (reserved != 0) {
        result.add(ValidationCode::nonzero_reserved_bytes,
                   "PointTile reserved header bytes must be zero.");
    }
    throw_if_invalid(std::move(result));
    result = ValidationResult{};

    tile.position_delta_type =
        static_cast<PositionDeltaType>(position_delta_type);
    tile.schema = read_embedded_attribute_schema(reader);
    if (tile.schema.schema_id != schema_id) {
        result.add(ValidationCode::invalid_point_tile_payload,
                   "PointTile schema_id does not match embedded schema.");
    }
    if (tile.declared_stream_count != point_tile_stream_count(tile)) {
        result.add(ValidationCode::invalid_point_tile_payload,
                   "PointTile stream_count does not match the embedded "
                   "schema.");
    }
    throw_if_invalid(std::move(result));

    if (tile.version_minor > 0) {
        tile.stream_compression.reserve(tile.declared_stream_count);
        for (std::uint32_t i = 0; i < tile.declared_stream_count; ++i) {
            tile.stream_compression.push_back(
                read_compression_descriptor(reader));
        }
        return tile;
    }

    const auto none_descriptor =
        [](std::uint64_t byte_size) {
        CompressionDescriptor descriptor;
        descriptor.uncompressed_size = byte_size;
        descriptor.compressed_size = byte_size;
        return descriptor;
    };

    const std::uint64_t position_element_size =
        tile.position_delta_type == PositionDeltaType::Int64 ? 8U : 4U;
    const std::uint64_t position_size =
        stream_byte_size(tile.point_count, position_element_size);
    for (int i = 0; i < 3; ++i) {
        tile.stream_compression.push_back(none_descriptor(position_size));
    }
    for (const AttributeDescriptor& attribute : tile.schema.attributes) {
        const std::uint64_t attribute_size = stream_byte_size(
            tile.point_count, attribute_type_size(attribute.type));
        for (std::uint16_t component = 0;
             component < attribute.component_count;
             ++component) {
            tile.stream_compression.push_back(none_descriptor(attribute_size));
        }
    }
    return tile;
}

PointTile read_point_tile(std::istream& input, std::uint64_t payload_size) {
    if (payload_size != 0 && payload_size < kPointTileHeaderSize) {
        throw io::BinaryIoError("Truncated PointTile payload.");
    }

    PayloadReader reader(input, payload_size);
    std::array<char, 4> magic{};
    reader.read(magic.data(), magic.size());

    PointTile tile;
    tile.version_major = reader.read_u16();
    tile.version_minor = reader.read_u16();
    tile.flags = reader.read_u64();
    tile.point_count = reader.read_u64();
    const std::uint32_t schema_id = reader.read_u32();
    const std::uint32_t position_delta_type = reader.read_u32();
    tile.declared_stream_count = reader.read_u32();
    const std::uint32_t reserved = reader.read_u32();

    tile.tile_origin.x = reader.read_i64();
    tile.tile_origin.y = reader.read_i64();
    tile.tile_origin.z = reader.read_i64();
    tile.tile_bbox_min_delta.x = reader.read_i64();
    tile.tile_bbox_min_delta.y = reader.read_i64();
    tile.tile_bbox_min_delta.z = reader.read_i64();
    tile.tile_bbox_max_delta.x = reader.read_i64();
    tile.tile_bbox_max_delta.y = reader.read_i64();
    tile.tile_bbox_max_delta.z = reader.read_i64();

    ValidationResult result;
    if (std::memcmp(magic.data(), kPointTileMagic, magic.size()) != 0) {
        result.add(ValidationCode::invalid_point_tile_magic,
                   "PointTile magic must be \"OPXT\".");
    }
    if (tile.version_major != kPointTileVersionMajor ||
        tile.version_minor > kPointTileVersionMinor) {
        result.add(ValidationCode::unsupported_version,
                   "Supported PointTile versions are 1.0 and 1.1.");
    }
    if ((tile.flags & ~kKnownPointTileFlags) != 0) {
        result.add(ValidationCode::unsupported_point_tile_flags,
                   "Unsupported PointTile flag bits are set.");
    }
    if (!is_known_position_delta_type(position_delta_type)) {
        result.add(ValidationCode::invalid_point_tile_payload,
                   "PointTile position_delta_type is unsupported.");
    }
    if (reserved != 0) {
        result.add(ValidationCode::nonzero_reserved_bytes,
                   "PointTile reserved header bytes must be zero.");
    }
    throw_if_invalid(std::move(result));
    result = ValidationResult{};

    tile.position_delta_type =
        static_cast<PositionDeltaType>(position_delta_type);
    tile.schema = read_embedded_attribute_schema(reader);
    if (tile.schema.schema_id != schema_id) {
        result.add(ValidationCode::invalid_point_tile_payload,
                   "PointTile schema_id does not match embedded schema.");
    }
    if (tile.declared_stream_count != point_tile_stream_count(tile)) {
        result.add(ValidationCode::invalid_point_tile_payload,
                   "PointTile stream_count does not match the embedded "
                   "schema.");
    }
    throw_if_invalid(std::move(result));

    if (tile.version_minor > 0) {
        tile.stream_compression.reserve(tile.declared_stream_count);
        for (std::uint32_t i = 0; i < tile.declared_stream_count; ++i) {
            tile.stream_compression.push_back(
                read_compression_descriptor(reader));
        }
    }

    const auto none_descriptor =
        [](std::uint64_t byte_size) {
        CompressionDescriptor descriptor;
        descriptor.uncompressed_size = byte_size;
        descriptor.compressed_size = byte_size;
        return descriptor;
    };

    const auto read_compressed_stream =
        [&reader](const CompressionDescriptor& descriptor,
                  std::uint64_t expected_size,
                  bool one_byte_attribute,
                  const char* stream_name) {
        if (descriptor.codec == CompressionCodec::RleUInt8 &&
            !one_byte_attribute) {
            throw OpxFormatError(single_error(
                ValidationCode::unsupported_compression_codec,
                "RleUInt8 compression is supported only for one-byte "
                "attribute streams."));
        }
        if (!is_codec_supported(descriptor.codec)) {
            throw OpxFormatError(single_error(
                ValidationCode::unsupported_compression_codec,
                "Unsupported compression codec " +
                    codec_name(descriptor.codec) + "."));
        }

        reader.align_to_8(stream_name);
        std::vector<std::uint8_t> compressed =
            reader.read_bytes_vector(descriptor.compressed_size, stream_name);
        try {
            validate_compression_descriptor(
                descriptor,
                static_cast<std::uint64_t>(compressed.size()),
                expected_size);
            if (descriptor.codec == CompressionCodec::None) {
                return compressed;
            }
            return decompress_bytes(descriptor.codec, compressed,
                                    descriptor.uncompressed_size);
        } catch (const CompressionError& error) {
            throw OpxFormatError(single_error(
                ValidationCode::invalid_compression_payload,
                std::string(stream_name) + ": " + error.what()));
        }
    };

    std::uint32_t stream_index = 0;
    if (tile.version_minor == 0) {
        if (tile.position_delta_type == PositionDeltaType::Int32) {
            const std::uint64_t byte_size =
                stream_byte_size(tile.point_count, 4);
            reader.align_to_8("x_delta");
            tile.positions.x_i32 =
                read_i32_stream(reader, tile.point_count, "x_delta");
            tile.stream_compression.push_back(none_descriptor(byte_size));
            reader.align_to_8("y_delta");
            tile.positions.y_i32 =
                read_i32_stream(reader, tile.point_count, "y_delta");
            tile.stream_compression.push_back(none_descriptor(byte_size));
            reader.align_to_8("z_delta");
            tile.positions.z_i32 =
                read_i32_stream(reader, tile.point_count, "z_delta");
            tile.stream_compression.push_back(none_descriptor(byte_size));
        } else {
            const std::uint64_t byte_size =
                stream_byte_size(tile.point_count, 8);
            reader.align_to_8("x_delta");
            tile.positions.x_i64 =
                read_i64_stream(reader, tile.point_count, "x_delta");
            tile.stream_compression.push_back(none_descriptor(byte_size));
            reader.align_to_8("y_delta");
            tile.positions.y_i64 =
                read_i64_stream(reader, tile.point_count, "y_delta");
            tile.stream_compression.push_back(none_descriptor(byte_size));
            reader.align_to_8("z_delta");
            tile.positions.z_i64 =
                read_i64_stream(reader, tile.point_count, "z_delta");
            tile.stream_compression.push_back(none_descriptor(byte_size));
        }

        for (const AttributeDescriptor& attribute : tile.schema.attributes) {
            const std::uint64_t byte_size = stream_byte_size(
                tile.point_count, attribute_type_size(attribute.type));
            for (std::uint16_t component = 0;
                 component < attribute.component_count;
                 ++component) {
                reader.align_to_8(attribute.name.c_str());
                tile.attribute_streams.push_back(read_attribute_stream(
                    reader, attribute, component, tile.point_count));
                tile.stream_compression.push_back(none_descriptor(byte_size));
            }
        }
    } else {
        if (tile.position_delta_type == PositionDeltaType::Int32) {
            const std::uint64_t byte_size =
                stream_byte_size(tile.point_count, 4);
            tile.positions.x_i32 = parse_i32_stream(
                read_compressed_stream(tile.stream_compression[stream_index++],
                                       byte_size,
                                       false,
                                       "x_delta"),
                tile.point_count,
                "x_delta");
            tile.positions.y_i32 = parse_i32_stream(
                read_compressed_stream(tile.stream_compression[stream_index++],
                                       byte_size,
                                       false,
                                       "y_delta"),
                tile.point_count,
                "y_delta");
            tile.positions.z_i32 = parse_i32_stream(
                read_compressed_stream(tile.stream_compression[stream_index++],
                                       byte_size,
                                       false,
                                       "z_delta"),
                tile.point_count,
                "z_delta");
        } else {
            const std::uint64_t byte_size =
                stream_byte_size(tile.point_count, 8);
            tile.positions.x_i64 = parse_i64_stream(
                read_compressed_stream(tile.stream_compression[stream_index++],
                                       byte_size,
                                       false,
                                       "x_delta"),
                tile.point_count,
                "x_delta");
            tile.positions.y_i64 = parse_i64_stream(
                read_compressed_stream(tile.stream_compression[stream_index++],
                                       byte_size,
                                       false,
                                       "y_delta"),
                tile.point_count,
                "y_delta");
            tile.positions.z_i64 = parse_i64_stream(
                read_compressed_stream(tile.stream_compression[stream_index++],
                                       byte_size,
                                       false,
                                       "z_delta"),
                tile.point_count,
                "z_delta");
        }

        for (const AttributeDescriptor& attribute : tile.schema.attributes) {
            const std::uint64_t byte_size = stream_byte_size(
                tile.point_count, attribute_type_size(attribute.type));
            const bool one_byte_attribute =
                attribute_type_size(attribute.type) == 1U;
            for (std::uint16_t component = 0;
                 component < attribute.component_count;
                 ++component) {
                tile.attribute_streams.push_back(parse_attribute_stream(
                    read_compressed_stream(
                        tile.stream_compression[stream_index++],
                        byte_size,
                        one_byte_attribute,
                        attribute.name.c_str()),
                    attribute,
                    component,
                    tile.point_count));
            }
        }
    }

    reader.align_to_8("PointTile payload");

    result = validate_point_tile(tile);
    if (payload_size != 0 && reader.remaining() != 0) {
        result.add(ValidationCode::invalid_point_tile_payload,
                   "PointTile payload has trailing bytes.");
    }
    throw_if_invalid(std::move(result));
    return tile;
}

void write_point_tile(std::ostream& output, const PointTile& tile) {
    std::vector<PreparedStream> streams = prepare_streams(tile);
    PointTile normalized = tile;
    normalized.declared_stream_count = point_tile_stream_count(tile);
    normalized.stream_compression.clear();
    normalized.stream_compression.reserve(streams.size());
    for (const PreparedStream& stream : streams) {
        normalized.stream_compression.push_back(stream.descriptor);
    }
    if (normalized.version_minor == 0) {
        for (const CompressionDescriptor& descriptor :
             normalized.stream_compression) {
            if (descriptor.codec != CompressionCodec::None ||
                descriptor.flags != 0) {
                throw OpxFormatError(single_error(
                    ValidationCode::invalid_compression_payload,
                    "PointTile version 1.0 cannot store compressed "
                    "streams."));
            }
        }
        normalized.stream_compression.clear();
    }
    throw_if_invalid(validate_point_tile(normalized));

    io::write_bytes(output, kPointTileMagic, sizeof(kPointTileMagic));
    io::write_u16_le(output, tile.version_major);
    io::write_u16_le(output, tile.version_minor);
    io::write_u64_le(output, tile.flags);
    io::write_u64_le(output, tile.point_count);
    io::write_u32_le(output, tile.schema.schema_id);
    io::write_u32_le(output, position_delta_type_value(tile.position_delta_type));
    io::write_u32_le(output, point_tile_stream_count(tile));

    // Reserved bytes leave room for a future schema reference mode while
    // keeping tile origins 8-byte aligned.
    io::write_u32_le(output, 0);

    io::write_i64_le(output, tile.tile_origin.x);
    io::write_i64_le(output, tile.tile_origin.y);
    io::write_i64_le(output, tile.tile_origin.z);
    io::write_i64_le(output, tile.tile_bbox_min_delta.x);
    io::write_i64_le(output, tile.tile_bbox_min_delta.y);
    io::write_i64_le(output, tile.tile_bbox_min_delta.z);
    io::write_i64_le(output, tile.tile_bbox_max_delta.x);
    io::write_i64_le(output, tile.tile_bbox_max_delta.y);
    io::write_i64_le(output, tile.tile_bbox_max_delta.z);

    write_attribute_schema(output, tile.schema);
    std::uint64_t offset =
        kPointTileHeaderSize + attribute_schema_serialized_size(tile.schema);

    if (tile.version_minor > 0) {
        for (const PreparedStream& stream : streams) {
            write_compression_descriptor(output, stream.descriptor);
            offset += kCompressionDescriptorSerializedSize;
        }
    }

    for (const PreparedStream& stream : streams) {
        write_alignment_padding(output, offset);
        if (!stream.payload.empty()) {
            io::write_bytes(output, stream.payload.data(),
                            stream.payload.size());
        }
        offset += static_cast<std::uint64_t>(stream.payload.size());
    }

    write_alignment_padding(output, offset);
}

PointTile read_point_tile_file(const std::filesystem::path& path,
                               std::uint64_t payload_offset,
                               std::uint64_t payload_size) {
    if (payload_offset > static_cast<std::uint64_t>(
                             std::numeric_limits<std::streamoff>::max())) {
        throw io::BinaryIoError(
            "PointTile payload offset is too large to seek.");
    }

    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw io::BinaryIoError("Failed to open OPX file for reading.");
    }

    input.seekg(static_cast<std::streamoff>(payload_offset));
    if (!input) {
        throw io::BinaryIoError("Failed to seek to PointTile payload.");
    }

    return read_point_tile(input, payload_size);
}

PointTile read_point_tile_file(const std::filesystem::path& path,
                               const BlockDescriptor& descriptor) {
    return read_point_tile_file(path, descriptor.payload_offset,
                                descriptor.payload_size);
}

} // namespace opx
