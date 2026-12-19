#include <opx/sensor_observation.hpp>

#include <opx/binary_io.hpp>
#include <opx/validation.hpp>

#include "payload_io_utils.hpp"

#include <array>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <ios>
#include <limits>
#include <sstream>
#include <utility>

namespace opx {

namespace {

std::string hex_u32(std::uint32_t value) {
    std::ostringstream output;
    output << "0x" << std::hex << std::setw(8) << std::setfill('0')
           << value;
    return output.str();
}

bool read_bool_flag(detail::PayloadReader& reader,
                    const char* field_name,
                    ValidationResult& result) {
    const std::uint8_t value = reader.read_u8();
    if (value > 1U) {
        result.add(ValidationCode::invalid_sensor_observation_payload,
                   std::string(field_name) + " must be 0 or 1.");
    }
    return value != 0;
}

SensorObservationStream read_stream(detail::PayloadReader& reader,
                                    const SensorObservationBlock& block) {
    SensorObservationStream stream;
    const std::uint32_t kind = reader.read_u32();
    const std::uint32_t type = reader.read_u32();
    const std::uint32_t codec = reader.read_u32();
    const std::uint32_t reserved = reader.read_u32();
    stream.scale.numerator = reader.read_i64();
    stream.scale.denominator = reader.read_i64();
    stream.offset = reader.read_f64();
    stream.compression.uncompressed_size = reader.read_u64();
    stream.compression.compressed_size = reader.read_u64();
    stream.compression.flags = reader.read_u64();

    ValidationResult result;
    if (!is_known_sensor_stream_kind(kind)) {
        result.add(ValidationCode::invalid_sensor_observation_payload,
                   "Sensor stream kind " + hex_u32(kind) +
                       " is unsupported.");
    }
    if (!is_known_sensor_stream_type(type)) {
        result.add(ValidationCode::invalid_sensor_observation_payload,
                   "Sensor stream type " + hex_u32(type) +
                       " is unsupported.");
    }
    if (!is_known_compression_codec(codec)) {
        result.add(ValidationCode::unsupported_compression_codec,
                   "Sensor stream compression codec " + hex_u32(codec) +
                       " is unsupported.");
    }
    if (reserved != 0) {
        result.add(ValidationCode::nonzero_reserved_bytes,
                   "SensorObservationStream reserved bytes must be zero.");
    }
    if (stream.compression.compressed_size > kMaxSensorObservationBytes ||
        stream.compression.compressed_size >
            static_cast<std::uint64_t>(
                std::numeric_limits<std::size_t>::max())) {
        result.add(ValidationCode::invalid_sensor_observation_payload,
                   "Sensor stream compressed size exceeds the reader limit.");
    }
    detail::throw_if_invalid(std::move(result));

    stream.kind = static_cast<SensorStreamKind>(kind);
    stream.type = static_cast<SensorStreamType>(type);
    stream.compression.codec = static_cast<CompressionCodec>(codec);

    std::vector<std::uint8_t> compressed(
        static_cast<std::size_t>(stream.compression.compressed_size));
    if (!compressed.empty()) {
        reader.read(compressed.data(), compressed.size());
    }
    detail::read_zero_padding(
        reader,
        detail::padded_size(stream.compression.compressed_size) -
            stream.compression.compressed_size,
        "sensor.stream.payload",
        ValidationCode::invalid_sensor_observation_payload);

    const std::uint64_t expected_uncompressed_size =
        sensor_observation_stream_uncompressed_size(block, stream);
    try {
        validate_compression_descriptor(stream.compression,
                                        stream.compression.compressed_size,
                                        expected_uncompressed_size);
        stream.data = decompress_bytes(stream.compression.codec, compressed,
                                       expected_uncompressed_size);
    } catch (const CompressionError& error) {
        throw OpxFormatError(detail::single_error(
            ValidationCode::invalid_compression_payload, error.what()));
    }
    return stream;
}

void write_stream(std::ostream& output,
                  const SensorObservationBlock& block,
                  const SensorObservationStream& stream) {
    std::vector<std::uint8_t> compressed;
    try {
        compressed = compress_bytes(stream.compression.codec, stream.data);
    } catch (const CompressionError& error) {
        throw OpxFormatError(detail::single_error(
            ValidationCode::invalid_compression_payload, error.what()));
    }

    io::write_u32_le(output, sensor_stream_kind_value(stream.kind));
    io::write_u32_le(output, sensor_stream_type_value(stream.type));
    io::write_u32_le(output, compression_codec_value(stream.compression.codec));
    io::write_u32_le(output, 0);
    io::write_i64_le(output, stream.scale.numerator);
    io::write_i64_le(output, stream.scale.denominator);
    io::write_f64_le(output, stream.offset);
    io::write_u64_le(output,
                     sensor_observation_stream_uncompressed_size(block,
                                                                 stream));
    io::write_u64_le(output,
                     static_cast<std::uint64_t>(compressed.size()));
    io::write_u64_le(output, stream.compression.flags);
    if (!compressed.empty()) {
        io::write_bytes(output, compressed.data(), compressed.size());
    }
    detail::write_zero_padding(
        output,
        detail::padded_size(static_cast<std::uint64_t>(compressed.size())) -
            static_cast<std::uint64_t>(compressed.size()));
}

std::uint64_t stream_serialized_size(
    const SensorObservationBlock& block,
    const SensorObservationStream& stream) noexcept {
    std::uint64_t compressed_size =
        static_cast<std::uint64_t>(stream.data.size());
    if (stream.compression.codec != CompressionCodec::None) {
        try {
            compressed_size =
                static_cast<std::uint64_t>(
                    compress_bytes(stream.compression.codec, stream.data)
                        .size());
        } catch (...) {
            return std::numeric_limits<std::uint64_t>::max();
        }
    }
    (void)block;
    return detail::add_or_max(kSensorObservationStreamHeaderSize,
                              detail::padded_size(compressed_size));
}

} // namespace

std::uint32_t sensor_representation_value(
    SensorRepresentation representation) noexcept {
    return static_cast<std::uint32_t>(representation);
}

bool is_known_sensor_representation(
    std::uint32_t representation) noexcept {
    switch (static_cast<SensorRepresentation>(representation)) {
    case SensorRepresentation::Spherical:
    case SensorRepresentation::SensorNative:
        return true;
    }
    return false;
}

std::string sensor_representation_name(
    SensorRepresentation representation) {
    switch (representation) {
    case SensorRepresentation::Spherical:
        return "Spherical";
    case SensorRepresentation::SensorNative:
        return "SensorNative";
    }
    return "Unknown(" + hex_u32(sensor_representation_value(representation)) +
           ")";
}

std::uint32_t sensor_stream_kind_value(SensorStreamKind kind) noexcept {
    return static_cast<std::uint32_t>(kind);
}

bool is_known_sensor_stream_kind(std::uint32_t kind) noexcept {
    switch (static_cast<SensorStreamKind>(kind)) {
    case SensorStreamKind::HorizontalAngle:
    case SensorStreamKind::VerticalAngle:
    case SensorStreamKind::SlopeDistance:
    case SensorStreamKind::CorrectedDistance:
    case SensorStreamKind::RawDistance:
    case SensorStreamKind::Intensity:
    case SensorStreamKind::Timestamp:
    case SensorStreamKind::Row:
    case SensorStreamKind::Column:
    case SensorStreamKind::ReturnNumber:
    case SensorStreamKind::AtmosphericCorrection:
    case SensorStreamKind::EdmScaleCorrection:
    case SensorStreamKind::EdmZeroPointCorrection:
        return true;
    }
    return false;
}

std::string sensor_stream_kind_name(SensorStreamKind kind) {
    switch (kind) {
    case SensorStreamKind::HorizontalAngle:
        return "HorizontalAngle";
    case SensorStreamKind::VerticalAngle:
        return "VerticalAngle";
    case SensorStreamKind::SlopeDistance:
        return "SlopeDistance";
    case SensorStreamKind::CorrectedDistance:
        return "CorrectedDistance";
    case SensorStreamKind::RawDistance:
        return "RawDistance";
    case SensorStreamKind::Intensity:
        return "Intensity";
    case SensorStreamKind::Timestamp:
        return "Timestamp";
    case SensorStreamKind::Row:
        return "Row";
    case SensorStreamKind::Column:
        return "Column";
    case SensorStreamKind::ReturnNumber:
        return "ReturnNumber";
    case SensorStreamKind::AtmosphericCorrection:
        return "AtmosphericCorrection";
    case SensorStreamKind::EdmScaleCorrection:
        return "EdmScaleCorrection";
    case SensorStreamKind::EdmZeroPointCorrection:
        return "EdmZeroPointCorrection";
    }
    return "Unknown(" + hex_u32(sensor_stream_kind_value(kind)) + ")";
}

std::uint32_t sensor_stream_type_value(SensorStreamType type) noexcept {
    return static_cast<std::uint32_t>(type);
}

bool is_known_sensor_stream_type(std::uint32_t type) noexcept {
    switch (static_cast<SensorStreamType>(type)) {
    case SensorStreamType::Float64:
    case SensorStreamType::UInt8:
    case SensorStreamType::UInt16:
    case SensorStreamType::UInt32:
    case SensorStreamType::Int32:
        return true;
    }
    return false;
}

std::string sensor_stream_type_name(SensorStreamType type) {
    switch (type) {
    case SensorStreamType::Float64:
        return "Float64";
    case SensorStreamType::UInt8:
        return "UInt8";
    case SensorStreamType::UInt16:
        return "UInt16";
    case SensorStreamType::UInt32:
        return "UInt32";
    case SensorStreamType::Int32:
        return "Int32";
    }
    return "Unknown(" + hex_u32(sensor_stream_type_value(type)) + ")";
}

std::uint64_t sensor_stream_type_size(SensorStreamType type) noexcept {
    switch (type) {
    case SensorStreamType::Float64:
        return 8;
    case SensorStreamType::UInt8:
        return 1;
    case SensorStreamType::UInt16:
        return 2;
    case SensorStreamType::UInt32:
    case SensorStreamType::Int32:
        return 4;
    }
    return std::numeric_limits<std::uint64_t>::max();
}

std::uint64_t sensor_observation_stream_uncompressed_size(
    const SensorObservationBlock& block,
    const SensorObservationStream& stream) noexcept {
    std::uint64_t size = 0;
    if (!detail::checked_mul(block.observation_count,
                             sensor_stream_type_size(stream.type), size)) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return size;
}

std::uint64_t sensor_observation_block_serialized_size(
    const SensorObservationBlock& block) noexcept {
    std::uint64_t total = kSensorObservationBlockHeaderSize;
    for (const SensorObservationStream& stream : block.streams) {
        total = detail::add_or_max(total,
                                   stream_serialized_size(block, stream));
        if (total == std::numeric_limits<std::uint64_t>::max()) {
            return total;
        }
    }
    return total;
}

SensorObservationBlock read_sensor_observation_block(
    std::istream& input,
    std::uint64_t payload_size) {
    if (payload_size != 0 &&
        payload_size < kSensorObservationBlockHeaderSize) {
        throw io::BinaryIoError(
            "Truncated SensorObservation block payload.");
    }

    detail::PayloadReader reader(
        input, payload_size, "Truncated SensorObservation block payload.");
    std::array<char, 4> magic{};
    reader.read(magic.data(), magic.size());

    SensorObservationBlock block;
    block.version_major = reader.read_u16();
    block.version_minor = reader.read_u16();
    block.flags = reader.read_u64();
    block.sensor_id = reader.read_u64();
    const std::uint32_t representation = reader.read_u32();
    ValidationResult result;
    const bool station_present =
        read_bool_flag(reader, "SensorObservation station_present", result);
    const bool linked_present =
        read_bool_flag(reader, "SensorObservation linked_present", result);
    const std::uint16_t reserved0 = reader.read_u16();
    const std::uint32_t reserved1 = reader.read_u32();
    const std::uint32_t reserved2 = reader.read_u32();
    const std::uint64_t station_id = reader.read_u64();
    const std::array<std::uint8_t, 16> uuid = detail::read_uuid(reader);
    block.observation_count = reader.read_u64();
    const std::uint64_t stream_count = reader.read_u64();

    if (std::memcmp(magic.data(), kSensorObservationBlockMagic,
                    magic.size()) != 0) {
        result.add(ValidationCode::invalid_sensor_observation_magic,
                   "SensorObservation block magic must be \"OPXR\".");
    }
    if (block.version_major != kSensorObservationBlockVersionMajor ||
        block.version_minor > kSensorObservationBlockVersionMinor) {
        result.add(ValidationCode::unsupported_version,
                   "Supported SensorObservation block version is 1.0.");
    }
    if ((block.flags & ~kKnownSensorObservationFlags) != 0) {
        result.add(ValidationCode::unsupported_sensor_observation_flags,
                   "Unsupported SensorObservation block flag bits are set.");
    }
    if (!is_known_sensor_representation(representation)) {
        result.add(ValidationCode::invalid_sensor_observation_payload,
                   "Sensor representation " + hex_u32(representation) +
                       " is unsupported.");
    }
    if (reserved0 != 0 || reserved1 != 0 || reserved2 != 0) {
        result.add(ValidationCode::nonzero_reserved_bytes,
                   "SensorObservation reserved bytes must be zero.");
    }
    if (stream_count > kMaxSensorObservationStreams ||
        stream_count >
            static_cast<std::uint64_t>(
                std::numeric_limits<std::size_t>::max())) {
        result.add(ValidationCode::invalid_sensor_observation_payload,
                   "Sensor stream count exceeds the reader limit.");
    }
    detail::throw_if_invalid(std::move(result));

    block.representation =
        static_cast<SensorRepresentation>(representation);
    if (station_present) {
        block.station_id = station_id;
    }
    if (linked_present) {
        block.linked_point_tile_uuid = uuid;
    }

    block.streams.reserve(static_cast<std::size_t>(stream_count));
    for (std::uint64_t i = 0; i < stream_count; ++i) {
        block.streams.push_back(read_stream(reader, block));
    }

    result = validate_sensor_observation_block(block);
    if (payload_size != 0 && reader.remaining() != 0) {
        result.add(ValidationCode::invalid_sensor_observation_payload,
                   "SensorObservation payload has trailing bytes.");
    }
    detail::throw_if_invalid(std::move(result));
    return block;
}

void write_sensor_observation_block(
    std::ostream& output,
    const SensorObservationBlock& block) {
    detail::throw_if_invalid(validate_sensor_observation_block(block));

    io::write_bytes(output, kSensorObservationBlockMagic,
                    sizeof(kSensorObservationBlockMagic));
    io::write_u16_le(output, block.version_major);
    io::write_u16_le(output, block.version_minor);
    io::write_u64_le(output, block.flags);
    io::write_u64_le(output, block.sensor_id);
    io::write_u32_le(output, sensor_representation_value(block.representation));
    const std::uint8_t station_present =
        block.station_id.has_value() ? 1U : 0U;
    const std::uint8_t linked_present =
        block.linked_point_tile_uuid.has_value() ? 1U : 0U;
    io::write_bytes(output, &station_present, sizeof(station_present));
    io::write_bytes(output, &linked_present, sizeof(linked_present));
    io::write_u16_le(output, 0);
    io::write_u32_le(output, 0);
    io::write_u32_le(output, 0);
    io::write_u64_le(output, block.station_id.value_or(0));
    if (block.linked_point_tile_uuid) {
        detail::write_uuid(output, *block.linked_point_tile_uuid);
    } else {
        const std::array<std::uint8_t, 16> zero_uuid{};
        detail::write_uuid(output, zero_uuid);
    }
    io::write_u64_le(output, block.observation_count);
    io::write_u64_le(output,
                     static_cast<std::uint64_t>(block.streams.size()));
    for (const SensorObservationStream& stream : block.streams) {
        write_stream(output, block, stream);
    }
}

SensorObservationBlock read_sensor_observation_block_file(
    const std::filesystem::path& path,
    std::uint64_t payload_offset,
    std::uint64_t payload_size) {
    if (payload_offset > static_cast<std::uint64_t>(
                             std::numeric_limits<std::streamoff>::max())) {
        throw io::BinaryIoError(
            "SensorObservation payload offset is too large to seek.");
    }
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw io::BinaryIoError("Failed to open OPX file for reading.");
    }
    input.seekg(static_cast<std::streamoff>(payload_offset));
    if (!input) {
        throw io::BinaryIoError(
            "Failed to seek to SensorObservation block payload.");
    }
    return read_sensor_observation_block(input, payload_size);
}

SensorObservationBlock read_sensor_observation_block_file(
    const std::filesystem::path& path,
    const BlockDescriptor& descriptor) {
    return read_sensor_observation_block_file(path, descriptor.payload_offset,
                                              descriptor.payload_size);
}

} // namespace opx
