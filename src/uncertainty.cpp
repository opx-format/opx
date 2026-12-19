#include <opx/uncertainty.hpp>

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

std::uint64_t record_serialized_size(const QualityRecord& record) noexcept {
    std::uint64_t value_bytes = 0;
    if (!detail::checked_mul(static_cast<std::uint64_t>(record.values.size()),
                             8, value_bytes)) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    std::uint64_t total = 56;
    total = detail::add_or_max(total, value_bytes);
    total = detail::add_or_max(
        total,
        detail::padded_string_size(
            static_cast<std::uint64_t>(record.unit.size())));
    return detail::add_or_max(total,
                              detail::entries_serialized_size(
                                  record.metadata));
}

QualityRecord read_record(detail::PayloadReader& reader) {
    QualityRecord record;
    const std::uint32_t target_kind = reader.read_u32();
    const std::uint32_t covariance_type = reader.read_u32();
    const std::uint8_t confidence_present = reader.read_u8();
    const std::uint8_t reserved0 = reader.read_u8();
    const std::uint16_t reserved1 = reader.read_u16();
    const std::uint32_t reserved2 = reader.read_u32();
    record.target_id = reader.read_u64();
    record.target_uuid = detail::read_uuid(reader);
    record.confidence_level = reader.read_f64();
    const std::uint64_t value_count = reader.read_u64();

    ValidationResult result;
    if (!is_known_quality_target_kind(target_kind)) {
        result.add(ValidationCode::invalid_quality_payload,
                   "Quality target kind " + hex_u32(target_kind) +
                       " is unsupported.");
    }
    if (!is_known_covariance_type(covariance_type)) {
        result.add(ValidationCode::invalid_quality_payload,
                   "Quality covariance type " + hex_u32(covariance_type) +
                       " is unsupported.");
    }
    if (confidence_present > 1U) {
        result.add(ValidationCode::invalid_quality_payload,
                   "Quality confidence_present must be 0 or 1.");
    }
    if (reserved0 != 0 || reserved1 != 0 || reserved2 != 0) {
        result.add(ValidationCode::nonzero_reserved_bytes,
                   "QualityRecord reserved bytes must be zero.");
    }
    if (value_count >
        static_cast<std::uint64_t>(
            std::numeric_limits<std::size_t>::max())) {
        result.add(ValidationCode::invalid_quality_payload,
                   "Quality covariance value count exceeds platform limits.");
    }
    detail::throw_if_invalid(std::move(result));

    record.target_kind = static_cast<QualityTargetKind>(target_kind);
    record.covariance_type = static_cast<CovarianceType>(covariance_type);
    if (!confidence_present) {
        record.confidence_level.reset();
    }
    record.values.reserve(static_cast<std::size_t>(value_count));
    for (std::uint64_t i = 0; i < value_count; ++i) {
        record.values.push_back(reader.read_f64());
    }
    record.unit = detail::read_string(reader, kMaxQualityStringBytes,
                                      "quality.unit",
                                      ValidationCode::invalid_quality_payload);
    record.metadata = detail::read_entries(
        reader, kMaxQualityMetadataEntries, kMaxQualityStringBytes,
        "quality.metadata", ValidationCode::invalid_quality_payload);
    return record;
}

void write_record(std::ostream& output, const QualityRecord& record) {
    io::write_u32_le(output, quality_target_kind_value(record.target_kind));
    io::write_u32_le(output, covariance_type_value(record.covariance_type));
    const std::uint8_t confidence_present =
        record.confidence_level.has_value() ? 1U : 0U;
    io::write_bytes(output, &confidence_present,
                    sizeof(confidence_present));
    detail::write_zero_padding(output, 7);
    io::write_u64_le(output, record.target_id);
    detail::write_uuid(output, record.target_uuid);
    io::write_f64_le(output, record.confidence_level.value_or(0.0));
    io::write_u64_le(output,
                     static_cast<std::uint64_t>(record.values.size()));
    for (const double value : record.values) {
        io::write_f64_le(output, value);
    }
    detail::write_string(output, record.unit);
    detail::write_entries(output, record.metadata);
}

} // namespace

std::uint32_t quality_target_kind_value(QualityTargetKind kind) noexcept {
    return static_cast<std::uint32_t>(kind);
}

bool is_known_quality_target_kind(std::uint32_t kind) noexcept {
    switch (static_cast<QualityTargetKind>(kind)) {
    case QualityTargetKind::ControlPoint:
    case QualityTargetKind::ScanSetup:
    case QualityTargetKind::SurveyObservation:
    case QualityTargetKind::Transform:
    case QualityTargetKind::PointTile:
    case QualityTargetKind::Dataset:
        return true;
    }
    return false;
}

std::string quality_target_kind_name(QualityTargetKind kind) {
    switch (kind) {
    case QualityTargetKind::ControlPoint:
        return "ControlPoint";
    case QualityTargetKind::ScanSetup:
        return "ScanSetup";
    case QualityTargetKind::SurveyObservation:
        return "SurveyObservation";
    case QualityTargetKind::Transform:
        return "Transform";
    case QualityTargetKind::PointTile:
        return "PointTile";
    case QualityTargetKind::Dataset:
        return "Dataset";
    }
    return "Unknown(" + hex_u32(quality_target_kind_value(kind)) + ")";
}

std::uint32_t covariance_type_value(CovarianceType type) noexcept {
    return static_cast<std::uint32_t>(type);
}

bool is_known_covariance_type(std::uint32_t type) noexcept {
    switch (static_cast<CovarianceType>(type)) {
    case CovarianceType::None:
    case CovarianceType::Matrix3x3:
    case CovarianceType::Matrix6x6:
    case CovarianceType::Diagonal3:
    case CovarianceType::Scalar:
        return true;
    }
    return false;
}

std::string covariance_type_name(CovarianceType type) {
    switch (type) {
    case CovarianceType::None:
        return "None";
    case CovarianceType::Matrix3x3:
        return "Matrix3x3";
    case CovarianceType::Matrix6x6:
        return "Matrix6x6";
    case CovarianceType::Diagonal3:
        return "Diagonal3";
    case CovarianceType::Scalar:
        return "Scalar";
    }
    return "Unknown(" + hex_u32(covariance_type_value(type)) + ")";
}

std::uint64_t covariance_value_count(CovarianceType type) noexcept {
    switch (type) {
    case CovarianceType::None:
        return 0;
    case CovarianceType::Matrix3x3:
        return 9;
    case CovarianceType::Matrix6x6:
        return 36;
    case CovarianceType::Diagonal3:
        return 3;
    case CovarianceType::Scalar:
        return 1;
    }
    return std::numeric_limits<std::uint64_t>::max();
}

std::uint64_t quality_block_serialized_size(
    const QualityBlock& block) noexcept {
    std::uint64_t total = kQualityBlockHeaderSize;
    for (const QualityRecord& record : block.records) {
        total = detail::add_or_max(total, record_serialized_size(record));
        if (total == std::numeric_limits<std::uint64_t>::max()) {
            return total;
        }
    }
    return total;
}

QualityBlock read_quality_block(std::istream& input,
                                std::uint64_t payload_size) {
    if (payload_size != 0 && payload_size < kQualityBlockHeaderSize) {
        throw io::BinaryIoError("Truncated Quality block payload.");
    }

    detail::PayloadReader reader(input, payload_size,
                                 "Truncated Quality block payload.");
    std::array<char, 4> magic{};
    reader.read(magic.data(), magic.size());

    QualityBlock block;
    block.version_major = reader.read_u16();
    block.version_minor = reader.read_u16();
    block.flags = reader.read_u64();
    const std::uint64_t record_count = reader.read_u64();

    ValidationResult result;
    if (std::memcmp(magic.data(), kQualityBlockMagic, magic.size()) != 0) {
        result.add(ValidationCode::invalid_quality_magic,
                   "Quality block magic must be \"OPXU\".");
    }
    if (block.version_major != kQualityBlockVersionMajor ||
        block.version_minor > kQualityBlockVersionMinor) {
        result.add(ValidationCode::unsupported_version,
                   "Supported Quality block version is 1.0.");
    }
    if ((block.flags & ~kKnownQualityFlags) != 0) {
        result.add(ValidationCode::unsupported_quality_flags,
                   "Unsupported Quality block flag bits are set.");
    }
    if (record_count > kMaxQualityRecords ||
        record_count >
            static_cast<std::uint64_t>(
                std::numeric_limits<std::size_t>::max())) {
        result.add(ValidationCode::invalid_quality_payload,
                   "Quality record count exceeds the reader limit.");
    }
    detail::throw_if_invalid(std::move(result));

    block.records.reserve(static_cast<std::size_t>(record_count));
    for (std::uint64_t i = 0; i < record_count; ++i) {
        block.records.push_back(read_record(reader));
    }

    result = validate_quality_block(block);
    if (payload_size != 0 && reader.remaining() != 0) {
        result.add(ValidationCode::invalid_quality_payload,
                   "Quality payload has trailing bytes.");
    }
    detail::throw_if_invalid(std::move(result));
    return block;
}

void write_quality_block(std::ostream& output, const QualityBlock& block) {
    detail::throw_if_invalid(validate_quality_block(block));

    io::write_bytes(output, kQualityBlockMagic, sizeof(kQualityBlockMagic));
    io::write_u16_le(output, block.version_major);
    io::write_u16_le(output, block.version_minor);
    io::write_u64_le(output, block.flags);
    io::write_u64_le(output,
                     static_cast<std::uint64_t>(block.records.size()));
    for (const QualityRecord& record : block.records) {
        write_record(output, record);
    }
}

QualityBlock read_quality_block_file(const std::filesystem::path& path,
                                     std::uint64_t payload_offset,
                                     std::uint64_t payload_size) {
    if (payload_offset > static_cast<std::uint64_t>(
                             std::numeric_limits<std::streamoff>::max())) {
        throw io::BinaryIoError(
            "Quality payload offset is too large to seek.");
    }
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw io::BinaryIoError("Failed to open OPX file for reading.");
    }
    input.seekg(static_cast<std::streamoff>(payload_offset));
    if (!input) {
        throw io::BinaryIoError("Failed to seek to Quality block payload.");
    }
    return read_quality_block(input, payload_size);
}

QualityBlock read_quality_block_file(const std::filesystem::path& path,
                                     const BlockDescriptor& descriptor) {
    return read_quality_block_file(path, descriptor.payload_offset,
                                   descriptor.payload_size);
}

} // namespace opx
