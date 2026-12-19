#include <opx/geodetic_metadata.hpp>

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

std::uint64_t record_serialized_size(
    const GeodeticMetadataRecord& record) noexcept {
    std::uint64_t total = 56;
    const std::string* strings[] = {
        &record.name,
        &record.vertical_datum_name,
        &record.vertical_datum_authority,
        &record.vertical_datum_code,
        &record.geoid_model_name,
        &record.geoid_model_version,
        &record.geoid_model_authority,
        &record.geoid_model_uri};
    for (const std::string* value : strings) {
        total = detail::add_or_max(
            total,
            detail::padded_string_size(
                static_cast<std::uint64_t>(value->size())));
        if (total == std::numeric_limits<std::uint64_t>::max()) {
            return total;
        }
    }
    return detail::add_or_max(total,
                              detail::entries_serialized_size(
                                  record.metadata));
}

GeodeticMetadataRecord read_record(detail::PayloadReader& reader) {
    GeodeticMetadataRecord record;
    record.record_id = reader.read_u64();
    const std::uint32_t scope = reader.read_u32();
    const std::uint8_t coordinate_epoch_present = reader.read_u8();
    const std::uint8_t vertical_deflection_present = reader.read_u8();
    const std::uint16_t reserved = reader.read_u16();
    record.target_id = reader.read_u64();
    record.coordinate_epoch = reader.read_f64();
    record.deflection_xi_arcsec = reader.read_f64();
    record.deflection_eta_arcsec = reader.read_f64();
    reader.read_u64(); // reserved for future geodetic metadata payload size.

    ValidationResult result;
    if (!is_known_geodetic_metadata_scope(scope)) {
        result.add(ValidationCode::invalid_geodetic_metadata_payload,
                   "Geodetic metadata scope " + hex_u32(scope) +
                       " is unsupported.");
    }
    if (coordinate_epoch_present > 1U ||
        vertical_deflection_present > 1U) {
        result.add(ValidationCode::invalid_geodetic_metadata_payload,
                   "Geodetic metadata presence flags must be 0 or 1.");
    }
    if (reserved != 0) {
        result.add(ValidationCode::nonzero_reserved_bytes,
                   "GeodeticMetadataRecord reserved bytes must be zero.");
    }
    detail::throw_if_invalid(std::move(result));

    record.scope = static_cast<GeodeticMetadataScope>(scope);
    if (!coordinate_epoch_present) {
        record.coordinate_epoch.reset();
    }
    record.vertical_deflection_present = vertical_deflection_present != 0;
    record.name = detail::read_string(
        reader, kMaxGeodeticMetadataStringBytes, "geodetic.name",
        ValidationCode::invalid_geodetic_metadata_payload);
    record.vertical_datum_name = detail::read_string(
        reader, kMaxGeodeticMetadataStringBytes,
        "geodetic.vertical_datum_name",
        ValidationCode::invalid_geodetic_metadata_payload);
    record.vertical_datum_authority = detail::read_string(
        reader, kMaxGeodeticMetadataStringBytes,
        "geodetic.vertical_datum_authority",
        ValidationCode::invalid_geodetic_metadata_payload);
    record.vertical_datum_code = detail::read_string(
        reader, kMaxGeodeticMetadataStringBytes,
        "geodetic.vertical_datum_code",
        ValidationCode::invalid_geodetic_metadata_payload);
    record.geoid_model_name = detail::read_string(
        reader, kMaxGeodeticMetadataStringBytes,
        "geodetic.geoid_model_name",
        ValidationCode::invalid_geodetic_metadata_payload);
    record.geoid_model_version = detail::read_string(
        reader, kMaxGeodeticMetadataStringBytes,
        "geodetic.geoid_model_version",
        ValidationCode::invalid_geodetic_metadata_payload);
    record.geoid_model_authority = detail::read_string(
        reader, kMaxGeodeticMetadataStringBytes,
        "geodetic.geoid_model_authority",
        ValidationCode::invalid_geodetic_metadata_payload);
    record.geoid_model_uri = detail::read_string(
        reader, kMaxGeodeticMetadataStringBytes,
        "geodetic.geoid_model_uri",
        ValidationCode::invalid_geodetic_metadata_payload);
    record.metadata = detail::read_entries(
        reader, kMaxGeodeticMetadataEntries,
        kMaxGeodeticMetadataStringBytes, "geodetic.metadata",
        ValidationCode::invalid_geodetic_metadata_payload);
    return record;
}

void write_record(std::ostream& output,
                  const GeodeticMetadataRecord& record) {
    io::write_u64_le(output, record.record_id);
    io::write_u32_le(output, geodetic_metadata_scope_value(record.scope));
    const std::uint8_t epoch_present =
        record.coordinate_epoch.has_value() ? 1U : 0U;
    const std::uint8_t deflection_present =
        record.vertical_deflection_present ? 1U : 0U;
    io::write_bytes(output, &epoch_present, sizeof(epoch_present));
    io::write_bytes(output, &deflection_present,
                    sizeof(deflection_present));
    io::write_u16_le(output, 0);
    io::write_u64_le(output, record.target_id);
    io::write_f64_le(output, record.coordinate_epoch.value_or(0.0));
    io::write_f64_le(output, record.deflection_xi_arcsec);
    io::write_f64_le(output, record.deflection_eta_arcsec);
    io::write_u64_le(output, 0);
    detail::write_string(output, record.name);
    detail::write_string(output, record.vertical_datum_name);
    detail::write_string(output, record.vertical_datum_authority);
    detail::write_string(output, record.vertical_datum_code);
    detail::write_string(output, record.geoid_model_name);
    detail::write_string(output, record.geoid_model_version);
    detail::write_string(output, record.geoid_model_authority);
    detail::write_string(output, record.geoid_model_uri);
    detail::write_entries(output, record.metadata);
}

} // namespace

std::uint32_t geodetic_metadata_scope_value(
    GeodeticMetadataScope scope) noexcept {
    return static_cast<std::uint32_t>(scope);
}

bool is_known_geodetic_metadata_scope(std::uint32_t scope) noexcept {
    switch (static_cast<GeodeticMetadataScope>(scope)) {
    case GeodeticMetadataScope::Dataset:
    case GeodeticMetadataScope::Station:
    case GeodeticMetadataScope::Transform:
        return true;
    }
    return false;
}

std::string geodetic_metadata_scope_name(GeodeticMetadataScope scope) {
    switch (scope) {
    case GeodeticMetadataScope::Dataset:
        return "Dataset";
    case GeodeticMetadataScope::Station:
        return "Station";
    case GeodeticMetadataScope::Transform:
        return "Transform";
    }
    return "Unknown(" + hex_u32(geodetic_metadata_scope_value(scope)) + ")";
}

std::uint64_t geodetic_metadata_block_serialized_size(
    const GeodeticMetadataBlock& block) noexcept {
    std::uint64_t total = kGeodeticMetadataBlockHeaderSize;
    for (const GeodeticMetadataRecord& record : block.records) {
        total = detail::add_or_max(total, record_serialized_size(record));
        if (total == std::numeric_limits<std::uint64_t>::max()) {
            return total;
        }
    }
    return total;
}

GeodeticMetadataBlock read_geodetic_metadata_block(
    std::istream& input,
    std::uint64_t payload_size) {
    if (payload_size != 0 &&
        payload_size < kGeodeticMetadataBlockHeaderSize) {
        throw io::BinaryIoError(
            "Truncated GeodeticMetadata block payload.");
    }

    detail::PayloadReader reader(
        input, payload_size, "Truncated GeodeticMetadata block payload.");
    std::array<char, 4> magic{};
    reader.read(magic.data(), magic.size());

    GeodeticMetadataBlock block;
    block.version_major = reader.read_u16();
    block.version_minor = reader.read_u16();
    block.flags = reader.read_u64();
    const std::uint64_t record_count = reader.read_u64();

    ValidationResult result;
    if (std::memcmp(magic.data(), kGeodeticMetadataBlockMagic,
                    magic.size()) != 0) {
        result.add(ValidationCode::invalid_geodetic_metadata_magic,
                   "GeodeticMetadata block magic must be \"OPXQ\".");
    }
    if (block.version_major != kGeodeticMetadataBlockVersionMajor ||
        block.version_minor > kGeodeticMetadataBlockVersionMinor) {
        result.add(ValidationCode::unsupported_version,
                   "Supported GeodeticMetadata block version is 1.0.");
    }
    if ((block.flags & ~kKnownGeodeticMetadataFlags) != 0) {
        result.add(ValidationCode::unsupported_geodetic_metadata_flags,
                   "Unsupported GeodeticMetadata block flag bits are set.");
    }
    if (record_count > kMaxGeodeticMetadataRecords ||
        record_count >
            static_cast<std::uint64_t>(
                std::numeric_limits<std::size_t>::max())) {
        result.add(ValidationCode::invalid_geodetic_metadata_payload,
                   "GeodeticMetadata record count exceeds the reader limit.");
    }
    detail::throw_if_invalid(std::move(result));

    block.records.reserve(static_cast<std::size_t>(record_count));
    for (std::uint64_t i = 0; i < record_count; ++i) {
        block.records.push_back(read_record(reader));
    }

    result = validate_geodetic_metadata_block(block);
    if (payload_size != 0 && reader.remaining() != 0) {
        result.add(ValidationCode::invalid_geodetic_metadata_payload,
                   "GeodeticMetadata payload has trailing bytes.");
    }
    detail::throw_if_invalid(std::move(result));
    return block;
}

void write_geodetic_metadata_block(
    std::ostream& output,
    const GeodeticMetadataBlock& block) {
    detail::throw_if_invalid(validate_geodetic_metadata_block(block));

    io::write_bytes(output, kGeodeticMetadataBlockMagic,
                    sizeof(kGeodeticMetadataBlockMagic));
    io::write_u16_le(output, block.version_major);
    io::write_u16_le(output, block.version_minor);
    io::write_u64_le(output, block.flags);
    io::write_u64_le(output,
                     static_cast<std::uint64_t>(block.records.size()));
    for (const GeodeticMetadataRecord& record : block.records) {
        write_record(output, record);
    }
}

GeodeticMetadataBlock read_geodetic_metadata_block_file(
    const std::filesystem::path& path,
    std::uint64_t payload_offset,
    std::uint64_t payload_size) {
    if (payload_offset > static_cast<std::uint64_t>(
                             std::numeric_limits<std::streamoff>::max())) {
        throw io::BinaryIoError(
            "GeodeticMetadata payload offset is too large to seek.");
    }
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw io::BinaryIoError("Failed to open OPX file for reading.");
    }
    input.seekg(static_cast<std::streamoff>(payload_offset));
    if (!input) {
        throw io::BinaryIoError(
            "Failed to seek to GeodeticMetadata block payload.");
    }
    return read_geodetic_metadata_block(input, payload_size);
}

GeodeticMetadataBlock read_geodetic_metadata_block_file(
    const std::filesystem::path& path,
    const BlockDescriptor& descriptor) {
    return read_geodetic_metadata_block_file(path, descriptor.payload_offset,
                                             descriptor.payload_size);
}

} // namespace opx
