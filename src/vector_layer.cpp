#include <opx/vector_layer.hpp>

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
            throw io::BinaryIoError("Truncated VectorLayer block payload.");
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
    if (byte_length > kMaxVectorLayerStringBytes ||
        byte_length >
            static_cast<std::uint64_t>(
                std::numeric_limits<std::size_t>::max())) {
        throw OpxFormatError(single_error(
            ValidationCode::invalid_vector_layer_payload,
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
    if (total == std::numeric_limits<std::uint64_t>::max()) {
        return total;
    }
    total = add_or_max(total, 8);
    if (total == std::numeric_limits<std::uint64_t>::max()) {
        return total;
    }
    return add_or_max(total, metadata_value_payload_size(entry.value));
}

MetadataEntry read_metadata_entry(PayloadReader& reader,
                                  const char* field_name) {
    MetadataEntry entry;
    entry.key = read_string(reader, field_name);

    const std::uint8_t type = reader.read_u8();
    read_zero_padding(reader, 7, field_name);
    if (!is_known_metadata_value_type(type)) {
        throw OpxFormatError(single_error(
            ValidationCode::invalid_vector_layer_payload,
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
                ValidationCode::invalid_vector_layer_payload,
                std::string(field_name) +
                    " bool values must be encoded as 0 or 1."));
        }
        entry.value.bool_value = value != 0;
        break;
    }
    }

    return entry;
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

VectorPoint read_point(PayloadReader& reader) {
    VectorPoint point;
    point.x = reader.read_i64();
    point.y = reader.read_i64();
    point.z = reader.read_i64();
    return point;
}

void write_point(std::ostream& output, const VectorPoint& point) {
    io::write_i64_le(output, point.x);
    io::write_i64_le(output, point.y);
    io::write_i64_le(output, point.z);
}

std::uint64_t feature_serialized_size(const VectorLayerBlock& layer,
                                      const VectorFeature& feature) noexcept {
    std::uint64_t total = 40;

    for (const VectorGeometryPart& part : feature.parts) {
        total = add_or_max(total, 8);
        std::uint64_t point_bytes = 0;
        if (!checked_mul(static_cast<std::uint64_t>(part.points.size()),
                         24,
                         point_bytes)) {
            return std::numeric_limits<std::uint64_t>::max();
        }
        total = add_or_max(total, point_bytes);
        if (total == std::numeric_limits<std::uint64_t>::max()) {
            return total;
        }
    }

    if (layer.geometry_type == VectorGeometryType::TextLabel) {
        total = add_or_max(
            total,
            padded_string_size(static_cast<std::uint64_t>(
                feature.text.size())));
    }
    if (total == std::numeric_limits<std::uint64_t>::max()) {
        return total;
    }

    for (const MetadataEntry& entry : feature.attributes) {
        total = add_or_max(total, metadata_entry_serialized_size(entry));
        if (total == std::numeric_limits<std::uint64_t>::max()) {
            return total;
        }
    }

    std::uint64_t linked_point_tile_bytes = 0;
    if (!checked_mul(static_cast<std::uint64_t>(
                         feature.linked_point_tile_uuids.size()),
                     16,
                     linked_point_tile_bytes)) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    total = add_or_max(total, linked_point_tile_bytes);
    if (total == std::numeric_limits<std::uint64_t>::max()) {
        return total;
    }

    std::uint64_t linked_image_bytes = 0;
    if (!checked_mul(static_cast<std::uint64_t>(
                         feature.linked_image_uuids.size()),
                     16,
                     linked_image_bytes)) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return add_or_max(total, linked_image_bytes);
}

void read_uuid_array(PayloadReader& reader,
                     std::vector<std::array<std::uint8_t, 16>>& uuids) {
    for (std::array<std::uint8_t, 16>& uuid : uuids) {
        reader.read(uuid.data(), uuid.size());
    }
}

void write_uuid_array(
    std::ostream& output,
    const std::vector<std::array<std::uint8_t, 16>>& uuids) {
    for (const std::array<std::uint8_t, 16>& uuid : uuids) {
        io::write_bytes(output, uuid.data(), uuid.size());
    }
}

} // namespace

std::uint32_t vector_geometry_type_value(
    VectorGeometryType type) noexcept {
    return static_cast<std::uint32_t>(type);
}

bool is_known_vector_geometry_type(std::uint32_t type) noexcept {
    switch (static_cast<VectorGeometryType>(type)) {
    case VectorGeometryType::LineString:
    case VectorGeometryType::Polygon:
    case VectorGeometryType::MultiLineString:
    case VectorGeometryType::MultiPolygon:
    case VectorGeometryType::TextLabel:
        return true;
    }
    return false;
}

std::string vector_geometry_type_name(VectorGeometryType type) {
    switch (type) {
    case VectorGeometryType::LineString:
        return "LineString";
    case VectorGeometryType::Polygon:
        return "Polygon";
    case VectorGeometryType::MultiLineString:
        return "MultiLineString";
    case VectorGeometryType::MultiPolygon:
        return "MultiPolygon";
    case VectorGeometryType::TextLabel:
        return "TextLabel";
    }
    return "Unknown(" + hex_u32(vector_geometry_type_value(type)) + ")";
}

std::uint64_t vector_layer_block_serialized_size(
    const VectorLayerBlock& layer) noexcept {
    std::uint64_t total = kVectorLayerHeaderSize;

    total = add_or_max(
        total,
        padded_string_size(
            static_cast<std::uint64_t>(layer.layer_name.size())));
    if (layer.crs_override) {
        total = add_or_max(
            total,
            padded_string_size(
                static_cast<std::uint64_t>(layer.crs_override->size())));
    }
    if (total == std::numeric_limits<std::uint64_t>::max()) {
        return total;
    }

    total = add_or_max(total, 8);
    for (const MetadataEntry& entry : layer.layer_metadata.entries) {
        total = add_or_max(total, metadata_entry_serialized_size(entry));
        if (total == std::numeric_limits<std::uint64_t>::max()) {
            return total;
        }
    }

    for (const VectorFeature& feature : layer.features) {
        total = add_or_max(total, feature_serialized_size(layer, feature));
        if (total == std::numeric_limits<std::uint64_t>::max()) {
            return total;
        }
    }

    return total;
}

VectorLayerBlock read_vector_layer_block(std::istream& input,
                                         std::uint64_t payload_size) {
    if (payload_size != 0 && payload_size < kVectorLayerHeaderSize) {
        throw io::BinaryIoError("Truncated VectorLayer block payload.");
    }

    PayloadReader reader(input, payload_size);
    std::array<char, 4> magic{};
    reader.read(magic.data(), magic.size());

    VectorLayerBlock layer;
    layer.version_major = reader.read_u16();
    layer.version_minor = reader.read_u16();
    layer.flags = reader.read_u64();
    const std::uint32_t geometry_type = reader.read_u32();
    const std::uint8_t crs_override_present = reader.read_u8();
    std::array<char, 3> reserved{};
    reader.read(reserved.data(), reserved.size());
    const std::uint64_t feature_count = reader.read_u64();

    ValidationResult result;
    if (std::memcmp(magic.data(), kVectorLayerBlockMagic, magic.size()) != 0) {
        result.add(ValidationCode::invalid_vector_layer_magic,
                   "VectorLayer block magic must be \"OPXV\".");
    }
    if (layer.version_major != kVectorLayerVersionMajor ||
        layer.version_minor > kVectorLayerVersionMinor) {
        result.add(ValidationCode::unsupported_version,
                   "Supported VectorLayer block version is 1.0.");
    }
    if ((layer.flags & ~kKnownVectorLayerFlags) != 0) {
        result.add(ValidationCode::unsupported_vector_layer_flags,
                   "Unsupported VectorLayer block flag bits are set.");
    }
    if (!is_known_vector_geometry_type(geometry_type)) {
        result.add(ValidationCode::invalid_vector_layer_payload,
                   "VectorLayer geometry type " + hex_u32(geometry_type) +
                       " is unsupported.");
    }
    if (crs_override_present > 1U) {
        result.add(ValidationCode::invalid_vector_layer_payload,
                   "VectorLayer CRS override flag must be 0 or 1.");
    }
    if (!std::all_of(reserved.begin(), reserved.end(),
                     [](char value) { return value == '\0'; })) {
        result.add(ValidationCode::nonzero_reserved_bytes,
                   "VectorLayer header reserved bytes must be zero.");
    }
    if (feature_count > kMaxVectorFeatures ||
        feature_count >
            static_cast<std::uint64_t>(
                std::numeric_limits<std::size_t>::max())) {
        result.add(ValidationCode::invalid_vector_layer_payload,
                   "VectorLayer feature_count exceeds the reader limit.");
    }
    throw_if_invalid(std::move(result));

    layer.geometry_type = static_cast<VectorGeometryType>(geometry_type);
    layer.layer_name = read_string(reader, "vector.layer_name");
    if (crs_override_present != 0) {
        layer.crs_override = read_string(reader, "vector.crs_override");
    }

    const std::uint64_t layer_metadata_entry_count = reader.read_u64();
    if (layer_metadata_entry_count > kMaxMetadataEntries ||
        layer_metadata_entry_count >
            static_cast<std::uint64_t>(
                std::numeric_limits<std::size_t>::max())) {
        throw OpxFormatError(single_error(
            ValidationCode::invalid_vector_layer_payload,
            "VectorLayer layer metadata entry count exceeds the reader "
            "limit."));
    }
    layer.layer_metadata.entries.reserve(
        static_cast<std::size_t>(layer_metadata_entry_count));
    for (std::uint64_t i = 0; i < layer_metadata_entry_count; ++i) {
        layer.layer_metadata.entries.push_back(
            read_metadata_entry(reader, "vector.layer_metadata"));
    }

    layer.features.reserve(static_cast<std::size_t>(feature_count));
    for (std::uint64_t i = 0; i < feature_count; ++i) {
        VectorFeature feature;
        feature.feature_id = reader.read_u64();
        const std::uint64_t part_count = reader.read_u64();
        const std::uint64_t attribute_count = reader.read_u64();
        const std::uint64_t linked_point_tile_count = reader.read_u64();
        const std::uint64_t linked_image_count = reader.read_u64();

        if (part_count > kMaxVectorGeometryParts ||
            part_count >
                static_cast<std::uint64_t>(
                    std::numeric_limits<std::size_t>::max())) {
            throw OpxFormatError(single_error(
                ValidationCode::invalid_vector_layer_payload,
                "VectorLayer feature part_count exceeds the reader limit."));
        }
        if (attribute_count > kMaxVectorFeatureAttributes ||
            attribute_count >
                static_cast<std::uint64_t>(
                    std::numeric_limits<std::size_t>::max())) {
            throw OpxFormatError(single_error(
                ValidationCode::invalid_vector_layer_payload,
                "VectorLayer feature attribute count exceeds the reader "
                "limit."));
        }
        if (linked_point_tile_count > kMaxVectorLinkedBlocks ||
            linked_image_count > kMaxVectorLinkedBlocks ||
            linked_point_tile_count >
                static_cast<std::uint64_t>(
                    std::numeric_limits<std::size_t>::max()) ||
            linked_image_count >
                static_cast<std::uint64_t>(
                    std::numeric_limits<std::size_t>::max())) {
            throw OpxFormatError(single_error(
                ValidationCode::invalid_vector_layer_payload,
                "VectorLayer feature linked block count exceeds the reader "
                "limit."));
        }

        feature.parts.reserve(static_cast<std::size_t>(part_count));
        for (std::uint64_t part_index = 0; part_index < part_count;
             ++part_index) {
            const std::uint64_t point_count = reader.read_u64();
            if (point_count > kMaxVectorPoints ||
                point_count >
                    static_cast<std::uint64_t>(
                        std::numeric_limits<std::size_t>::max())) {
                throw OpxFormatError(single_error(
                    ValidationCode::invalid_vector_layer_payload,
                    "VectorLayer geometry point count exceeds the reader "
                    "limit."));
            }

            VectorGeometryPart part;
            part.points.reserve(static_cast<std::size_t>(point_count));
            for (std::uint64_t point_index = 0; point_index < point_count;
                 ++point_index) {
                part.points.push_back(read_point(reader));
            }
            feature.parts.push_back(std::move(part));
        }

        if (layer.geometry_type == VectorGeometryType::TextLabel) {
            feature.text = read_string(reader, "vector.text");
        }

        feature.attributes.reserve(static_cast<std::size_t>(attribute_count));
        for (std::uint64_t attribute_index = 0;
             attribute_index < attribute_count;
             ++attribute_index) {
            feature.attributes.push_back(
                read_metadata_entry(reader, "vector.feature_attribute"));
        }

        feature.linked_point_tile_uuids.resize(
            static_cast<std::size_t>(linked_point_tile_count));
        read_uuid_array(reader, feature.linked_point_tile_uuids);

        feature.linked_image_uuids.resize(
            static_cast<std::size_t>(linked_image_count));
        read_uuid_array(reader, feature.linked_image_uuids);

        layer.features.push_back(std::move(feature));
    }

    result = validate_vector_layer_block(layer);
    if (payload_size != 0 && reader.remaining() != 0) {
        result.add(ValidationCode::invalid_vector_layer_payload,
                   "VectorLayer payload has trailing bytes.");
    }
    throw_if_invalid(std::move(result));

    return layer;
}

void write_vector_layer_block(std::ostream& output,
                              const VectorLayerBlock& layer) {
    throw_if_invalid(validate_vector_layer_block(layer));

    io::write_bytes(output, kVectorLayerBlockMagic,
                    sizeof(kVectorLayerBlockMagic));
    io::write_u16_le(output, layer.version_major);
    io::write_u16_le(output, layer.version_minor);
    io::write_u64_le(output, layer.flags);
    io::write_u32_le(output, vector_geometry_type_value(layer.geometry_type));

    const std::uint8_t crs_override_present =
        layer.crs_override ? 1U : 0U;
    io::write_bytes(output,
                    &crs_override_present,
                    sizeof(crs_override_present));
    const std::array<char, 3> reserved{};
    io::write_bytes(output, reserved.data(), reserved.size());
    io::write_u64_le(output,
                     static_cast<std::uint64_t>(layer.features.size()));

    write_string(output, layer.layer_name);
    if (layer.crs_override) {
        write_string(output, *layer.crs_override);
    }

    io::write_u64_le(
        output,
        static_cast<std::uint64_t>(layer.layer_metadata.entries.size()));
    for (const MetadataEntry& entry : layer.layer_metadata.entries) {
        write_metadata_entry(output, entry);
    }

    for (const VectorFeature& feature : layer.features) {
        io::write_u64_le(output, feature.feature_id);
        io::write_u64_le(output,
                         static_cast<std::uint64_t>(feature.parts.size()));
        io::write_u64_le(
            output,
            static_cast<std::uint64_t>(feature.attributes.size()));
        io::write_u64_le(output,
                         static_cast<std::uint64_t>(
                             feature.linked_point_tile_uuids.size()));
        io::write_u64_le(output,
                         static_cast<std::uint64_t>(
                             feature.linked_image_uuids.size()));

        for (const VectorGeometryPart& part : feature.parts) {
            io::write_u64_le(output,
                             static_cast<std::uint64_t>(
                                 part.points.size()));
            for (const VectorPoint& point : part.points) {
                write_point(output, point);
            }
        }

        if (layer.geometry_type == VectorGeometryType::TextLabel) {
            write_string(output, feature.text);
        }

        for (const MetadataEntry& entry : feature.attributes) {
            write_metadata_entry(output, entry);
        }
        write_uuid_array(output, feature.linked_point_tile_uuids);
        write_uuid_array(output, feature.linked_image_uuids);
    }
}

VectorLayerBlock read_vector_layer_block_file(
    const std::filesystem::path& path,
    std::uint64_t payload_offset,
    std::uint64_t payload_size) {
    if (payload_offset > static_cast<std::uint64_t>(
                             std::numeric_limits<std::streamoff>::max())) {
        throw io::BinaryIoError(
            "VectorLayer payload offset is too large to seek.");
    }

    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw io::BinaryIoError("Failed to open OPX file for reading.");
    }

    input.seekg(static_cast<std::streamoff>(payload_offset));
    if (!input) {
        throw io::BinaryIoError("Failed to seek to VectorLayer block payload.");
    }

    return read_vector_layer_block(input, payload_size);
}

VectorLayerBlock read_vector_layer_block_file(
    const std::filesystem::path& path,
    const BlockDescriptor& descriptor) {
    return read_vector_layer_block_file(path, descriptor.payload_offset,
                                        descriptor.payload_size);
}

} // namespace opx
