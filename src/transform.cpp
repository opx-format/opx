#include <opx/transform.hpp>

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

std::uint64_t padded_size(std::uint64_t byte_size) noexcept {
    const std::uint64_t padding = (8U - (byte_size % 8U)) % 8U;
    if (byte_size > std::numeric_limits<std::uint64_t>::max() - padding) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return byte_size + padding;
}

std::uint64_t padded_string_size(std::uint64_t byte_size) noexcept {
    const std::uint64_t padded = padded_size(byte_size);
    if (padded == std::numeric_limits<std::uint64_t>::max() ||
        padded > std::numeric_limits<std::uint64_t>::max() - 8U) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return 8U + padded;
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

std::uint64_t add_or_max(std::uint64_t total,
                         std::uint64_t amount) noexcept {
    std::uint64_t next = 0;
    if (!checked_add(total, amount, next)) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return next;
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
            throw io::BinaryIoError("Truncated Transform block payload.");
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

std::string hex_u8(std::uint8_t value) {
    std::ostringstream output;
    output << "0x" << std::hex << std::setw(2) << std::setfill('0')
           << static_cast<unsigned int>(value);
    return output.str();
}

void read_zero_padding(PayloadReader& reader,
                       std::uint64_t byte_count,
                       const char* field_name) {
    if (byte_count == 0) {
        return;
    }

    std::array<char, 8> padding{};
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
    if (byte_length > kMaxTransformStringBytes ||
        byte_length >
            static_cast<std::uint64_t>(
                std::numeric_limits<std::size_t>::max())) {
        throw OpxFormatError(single_error(
            ValidationCode::invalid_transform_payload,
            std::string(field_name) + " string is too large."));
    }

    std::string value(static_cast<std::size_t>(byte_length), '\0');
    if (!value.empty()) {
        reader.read(value.data(), value.size());
    }
    read_zero_padding(reader, padded_size(byte_length) - byte_length,
                      field_name);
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
    write_zero_padding(output,
                       padded_size(static_cast<std::uint64_t>(value.size())) -
                           static_cast<std::uint64_t>(value.size()));
}

std::uint64_t metadata_value_payload_size(
    const MetadataValue& value) noexcept {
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

std::uint64_t metadata_entry_serialized_size(
    const MetadataEntry& entry) noexcept {
    std::uint64_t total = padded_string_size(
        static_cast<std::uint64_t>(entry.key.size()));
    total = add_or_max(total, 8);
    return add_or_max(total, metadata_value_payload_size(entry.value));
}

std::uint64_t entries_serialized_size(
    const std::vector<MetadataEntry>& entries) noexcept {
    std::uint64_t total = 8;
    for (const MetadataEntry& entry : entries) {
        total = add_or_max(total, metadata_entry_serialized_size(entry));
        if (total == std::numeric_limits<std::uint64_t>::max()) {
            return total;
        }
    }
    return total;
}

MetadataEntry read_metadata_entry(PayloadReader& reader,
                                  const char* field_name) {
    MetadataEntry entry;
    entry.key = read_string(reader, field_name);

    const std::uint8_t type = reader.read_u8();
    read_zero_padding(reader, 7, field_name);
    if (!is_known_metadata_value_type(type)) {
        throw OpxFormatError(single_error(
            ValidationCode::invalid_transform_payload,
            std::string(field_name) + " metadata value type " +
                hex_u8(type) + " is unsupported."));
    }

    entry.value.type = static_cast<MetadataValueType>(type);
    switch (entry.value.type) {
    case MetadataValueType::Null:
        break;
    case MetadataValueType::String:
        entry.value.string_value = read_string(reader, field_name);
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
        const std::uint8_t value = reader.read_u8();
        read_zero_padding(reader, 7, field_name);
        if (value > 1U) {
            throw OpxFormatError(single_error(
                ValidationCode::invalid_transform_payload,
                std::string(field_name) +
                    " bool values must be encoded as 0 or 1."));
        }
        entry.value.bool_value = value != 0;
        break;
    }
    }

    return entry;
}

std::vector<MetadataEntry> read_entries(PayloadReader& reader,
                                        const char* field_name) {
    const std::uint64_t entry_count = reader.read_u64();
    if (entry_count > kMaxTransformMetadataEntries ||
        entry_count >
            static_cast<std::uint64_t>(
                std::numeric_limits<std::size_t>::max())) {
        throw OpxFormatError(single_error(
            ValidationCode::invalid_transform_payload,
            std::string(field_name) + " entry count exceeds the reader "
                                      "limit."));
    }

    std::vector<MetadataEntry> entries;
    entries.reserve(static_cast<std::size_t>(entry_count));
    for (std::uint64_t i = 0; i < entry_count; ++i) {
        entries.push_back(read_metadata_entry(reader, field_name));
    }
    return entries;
}

void write_metadata_value(std::ostream& output,
                          const MetadataValue& value) {
    const std::uint8_t type = metadata_value_type_value(value.type);
    io::write_bytes(output, &type, sizeof(type));
    write_zero_padding(output, 7);

    switch (value.type) {
    case MetadataValueType::Null:
        break;
    case MetadataValueType::String:
        write_string(output, value.string_value);
        break;
    case MetadataValueType::Int64:
        io::write_i64_le(output, value.int64_value);
        break;
    case MetadataValueType::UInt64:
        io::write_u64_le(output, value.uint64_value);
        break;
    case MetadataValueType::Float64:
        io::write_f64_le(output, value.float64_value);
        break;
    case MetadataValueType::Bool: {
        const std::uint8_t bool_value = value.bool_value ? 1U : 0U;
        io::write_bytes(output, &bool_value, sizeof(bool_value));
        write_zero_padding(output, 7);
        break;
    }
    }
}

void write_metadata_entry(std::ostream& output,
                          const MetadataEntry& entry) {
    write_string(output, entry.key);
    write_metadata_value(output, entry.value);
}

void write_entries(std::ostream& output,
                   const std::vector<MetadataEntry>& entries) {
    io::write_u64_le(output, static_cast<std::uint64_t>(entries.size()));
    for (const MetadataEntry& entry : entries) {
        write_metadata_entry(output, entry);
    }
}

IntVector3 read_vector3(PayloadReader& reader) {
    IntVector3 value;
    value.x = reader.read_i64();
    value.y = reader.read_i64();
    value.z = reader.read_i64();
    return value;
}

void write_vector3(std::ostream& output, const IntVector3& value) {
    io::write_i64_le(output, value.x);
    io::write_i64_le(output, value.y);
    io::write_i64_le(output, value.z);
}

std::array<double, 4> read_quaternion(PayloadReader& reader) {
    return {reader.read_f64(), reader.read_f64(), reader.read_f64(),
            reader.read_f64()};
}

void write_quaternion(std::ostream& output,
                      const std::array<double, 4>& value) {
    for (const double component : value) {
        io::write_f64_le(output, component);
    }
}

std::uint64_t type_payload_size(TransformType type) noexcept {
    switch (type) {
    case TransformType::Matrix4x4:
        return 16U * 8U;
    case TransformType::QuaternionTranslation:
    case TransformType::Helmert7Parameter:
        return 7U * 8U;
    case TransformType::LocalEngineeringTransform:
        return 24U + 32U + 8U;
    case TransformType::StationPose:
        return 8U + 24U + 32U;
    case TransformType::SensorPose:
        return 16U + 24U + 32U;
    }
    return std::numeric_limits<std::uint64_t>::max();
}

TransformRecord read_transform_record(PayloadReader& reader) {
    TransformRecord record;
    record.transform_id = reader.read_u64();
    reader.read(record.uuid.data(), record.uuid.size());
    const std::uint32_t raw_type = reader.read_u32();
    const std::uint8_t parent_present = reader.read_u8();
    const std::uint8_t reserved0 = reader.read_u8();
    const std::uint8_t reserved1 = reader.read_u8();
    const std::uint8_t reserved2 = reader.read_u8();
    const std::uint64_t parent_id = reader.read_u64();

    ValidationResult result;
    if (!is_known_transform_type(raw_type)) {
        result.add(ValidationCode::invalid_transform_payload,
                   "Transform type " + hex_u32(raw_type) +
                       " is unsupported.");
    }
    if (parent_present > 1U) {
        result.add(ValidationCode::invalid_transform_payload,
                   "Transform parent_present must be 0 or 1.");
    }
    if (reserved0 != 0 || reserved1 != 0 || reserved2 != 0) {
        result.add(ValidationCode::nonzero_reserved_bytes,
                   "TransformRecord reserved bytes must be zero.");
    }
    throw_if_invalid(std::move(result));

    record.type = static_cast<TransformType>(raw_type);
    if (parent_present != 0) {
        record.parent_transform_id = parent_id;
    }
    record.name = read_string(reader, "transform.name");
    record.source_crs = read_string(reader, "transform.source_crs");
    record.target_crs = read_string(reader, "transform.target_crs");

    switch (record.type) {
    case TransformType::Matrix4x4:
        for (double& value : record.matrix4x4) {
            value = reader.read_f64();
        }
        break;
    case TransformType::QuaternionTranslation:
        record.quaternion_translation.qx = reader.read_f64();
        record.quaternion_translation.qy = reader.read_f64();
        record.quaternion_translation.qz = reader.read_f64();
        record.quaternion_translation.qw = reader.read_f64();
        record.quaternion_translation.tx = reader.read_f64();
        record.quaternion_translation.ty = reader.read_f64();
        record.quaternion_translation.tz = reader.read_f64();
        break;
    case TransformType::Helmert7Parameter:
        record.helmert7.tx = reader.read_f64();
        record.helmert7.ty = reader.read_f64();
        record.helmert7.tz = reader.read_f64();
        record.helmert7.rx = reader.read_f64();
        record.helmert7.ry = reader.read_f64();
        record.helmert7.rz = reader.read_f64();
        record.helmert7.scale_ppm = reader.read_f64();
        break;
    case TransformType::LocalEngineeringTransform:
        record.local_engineering.origin = read_vector3(reader);
        record.local_engineering.rotation_quaternion = read_quaternion(reader);
        record.local_engineering.scale = reader.read_f64();
        break;
    case TransformType::StationPose:
        record.station_pose.station_id = reader.read_u64();
        record.station_pose.position = read_vector3(reader);
        record.station_pose.orientation_quaternion = read_quaternion(reader);
        break;
    case TransformType::SensorPose:
        record.sensor_pose.sensor_id = reader.read_u64();
        record.sensor_pose.station_id = reader.read_u64();
        record.sensor_pose.position = read_vector3(reader);
        record.sensor_pose.orientation_quaternion = read_quaternion(reader);
        break;
    }

    record.metadata = read_entries(reader, "transform.metadata");
    return record;
}

void write_transform_record(std::ostream& output,
                            const TransformRecord& record) {
    io::write_u64_le(output, record.transform_id);
    io::write_bytes(output, record.uuid.data(), record.uuid.size());
    io::write_u32_le(output, transform_type_value(record.type));
    const std::uint8_t parent_present =
        record.parent_transform_id.has_value() ? 1U : 0U;
    io::write_bytes(output, &parent_present, sizeof(parent_present));
    write_zero_padding(output, 3);
    io::write_u64_le(output, record.parent_transform_id.value_or(0));
    write_string(output, record.name);
    write_string(output, record.source_crs);
    write_string(output, record.target_crs);

    switch (record.type) {
    case TransformType::Matrix4x4:
        for (const double value : record.matrix4x4) {
            io::write_f64_le(output, value);
        }
        break;
    case TransformType::QuaternionTranslation:
        io::write_f64_le(output, record.quaternion_translation.qx);
        io::write_f64_le(output, record.quaternion_translation.qy);
        io::write_f64_le(output, record.quaternion_translation.qz);
        io::write_f64_le(output, record.quaternion_translation.qw);
        io::write_f64_le(output, record.quaternion_translation.tx);
        io::write_f64_le(output, record.quaternion_translation.ty);
        io::write_f64_le(output, record.quaternion_translation.tz);
        break;
    case TransformType::Helmert7Parameter:
        io::write_f64_le(output, record.helmert7.tx);
        io::write_f64_le(output, record.helmert7.ty);
        io::write_f64_le(output, record.helmert7.tz);
        io::write_f64_le(output, record.helmert7.rx);
        io::write_f64_le(output, record.helmert7.ry);
        io::write_f64_le(output, record.helmert7.rz);
        io::write_f64_le(output, record.helmert7.scale_ppm);
        break;
    case TransformType::LocalEngineeringTransform:
        write_vector3(output, record.local_engineering.origin);
        write_quaternion(output,
                         record.local_engineering.rotation_quaternion);
        io::write_f64_le(output, record.local_engineering.scale);
        break;
    case TransformType::StationPose:
        io::write_u64_le(output, record.station_pose.station_id);
        write_vector3(output, record.station_pose.position);
        write_quaternion(output,
                         record.station_pose.orientation_quaternion);
        break;
    case TransformType::SensorPose:
        io::write_u64_le(output, record.sensor_pose.sensor_id);
        io::write_u64_le(output, record.sensor_pose.station_id);
        write_vector3(output, record.sensor_pose.position);
        write_quaternion(output,
                         record.sensor_pose.orientation_quaternion);
        break;
    }
    write_entries(output, record.metadata);
}

std::uint64_t transform_record_serialized_size(
    const TransformRecord& record) noexcept {
    std::uint64_t total = 40;
    const std::uint64_t string_sizes[] = {
        padded_string_size(static_cast<std::uint64_t>(record.name.size())),
        padded_string_size(
            static_cast<std::uint64_t>(record.source_crs.size())),
        padded_string_size(
            static_cast<std::uint64_t>(record.target_crs.size()))};
    for (const std::uint64_t size : string_sizes) {
        total = add_or_max(total, size);
    }
    total = add_or_max(total, type_payload_size(record.type));
    return add_or_max(total, entries_serialized_size(record.metadata));
}

} // namespace

std::uint32_t transform_type_value(TransformType type) noexcept {
    return static_cast<std::uint32_t>(type);
}

bool is_known_transform_type(std::uint32_t type) noexcept {
    switch (static_cast<TransformType>(type)) {
    case TransformType::Matrix4x4:
    case TransformType::QuaternionTranslation:
    case TransformType::Helmert7Parameter:
    case TransformType::LocalEngineeringTransform:
    case TransformType::StationPose:
    case TransformType::SensorPose:
        return true;
    }
    return false;
}

std::string transform_type_name(TransformType type) {
    switch (type) {
    case TransformType::Matrix4x4:
        return "Matrix4x4";
    case TransformType::QuaternionTranslation:
        return "QuaternionTranslation";
    case TransformType::Helmert7Parameter:
        return "Helmert7Parameter";
    case TransformType::LocalEngineeringTransform:
        return "LocalEngineeringTransform";
    case TransformType::StationPose:
        return "StationPose";
    case TransformType::SensorPose:
        return "SensorPose";
    }
    return "Unknown(" + hex_u32(transform_type_value(type)) + ")";
}

std::uint64_t transform_block_serialized_size(
    const TransformBlock& block) noexcept {
    std::uint64_t total = kTransformBlockHeaderSize;
    for (const TransformRecord& record : block.transforms) {
        total = add_or_max(total, transform_record_serialized_size(record));
        if (total == std::numeric_limits<std::uint64_t>::max()) {
            return total;
        }
    }
    return total;
}

TransformBlock read_transform_block(std::istream& input,
                                    std::uint64_t payload_size) {
    if (payload_size != 0 && payload_size < kTransformBlockHeaderSize) {
        throw io::BinaryIoError("Truncated Transform block payload.");
    }

    PayloadReader reader(input, payload_size);
    std::array<char, 4> magic{};
    reader.read(magic.data(), magic.size());

    TransformBlock block;
    block.version_major = reader.read_u16();
    block.version_minor = reader.read_u16();
    block.flags = reader.read_u64();
    const std::uint64_t transform_count = reader.read_u64();

    ValidationResult result;
    if (std::memcmp(magic.data(), kTransformBlockMagic, magic.size()) != 0) {
        result.add(ValidationCode::invalid_transform_magic,
                   "Transform block magic must be \"OPXF\".");
    }
    if (block.version_major != kTransformBlockVersionMajor ||
        block.version_minor > kTransformBlockVersionMinor) {
        result.add(ValidationCode::unsupported_version,
                   "Supported Transform block version is 1.0.");
    }
    if ((block.flags & ~kKnownTransformFlags) != 0) {
        result.add(ValidationCode::unsupported_transform_flags,
                   "Unsupported Transform block flag bits are set.");
    }
    if (transform_count > kMaxTransformRecords ||
        transform_count >
            static_cast<std::uint64_t>(
                std::numeric_limits<std::size_t>::max())) {
        result.add(ValidationCode::invalid_transform_payload,
                   "Transform count exceeds the reader limit.");
    }
    throw_if_invalid(std::move(result));

    block.transforms.reserve(static_cast<std::size_t>(transform_count));
    for (std::uint64_t i = 0; i < transform_count; ++i) {
        block.transforms.push_back(read_transform_record(reader));
    }

    result = validate_transform_block(block);
    if (payload_size != 0 && reader.remaining() != 0) {
        result.add(ValidationCode::invalid_transform_payload,
                   "Transform payload has trailing bytes.");
    }
    throw_if_invalid(std::move(result));
    return block;
}

void write_transform_block(std::ostream& output, const TransformBlock& block) {
    throw_if_invalid(validate_transform_block(block));

    io::write_bytes(output, kTransformBlockMagic,
                    sizeof(kTransformBlockMagic));
    io::write_u16_le(output, block.version_major);
    io::write_u16_le(output, block.version_minor);
    io::write_u64_le(output, block.flags);
    io::write_u64_le(output,
                     static_cast<std::uint64_t>(block.transforms.size()));
    for (const TransformRecord& record : block.transforms) {
        write_transform_record(output, record);
    }
}

TransformBlock read_transform_block_file(const std::filesystem::path& path,
                                         std::uint64_t payload_offset,
                                         std::uint64_t payload_size) {
    if (payload_offset > static_cast<std::uint64_t>(
                             std::numeric_limits<std::streamoff>::max())) {
        throw io::BinaryIoError("Transform payload offset is too large to "
                                "seek.");
    }

    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw io::BinaryIoError("Failed to open OPX file for reading.");
    }
    input.seekg(static_cast<std::streamoff>(payload_offset));
    if (!input) {
        throw io::BinaryIoError("Failed to seek to Transform block payload.");
    }
    return read_transform_block(input, payload_size);
}

TransformBlock read_transform_block_file(const std::filesystem::path& path,
                                         const BlockDescriptor& descriptor) {
    return read_transform_block_file(path, descriptor.payload_offset,
                                     descriptor.payload_size);
}

} // namespace opx
