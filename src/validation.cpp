#include <opx/validation.hpp>

#include <opx/attribute_schema.hpp>
#include <opx/block_directory.hpp>
#include <opx/compression.hpp>
#include <opx/crs.hpp>
#include <opx/geodetic_metadata.hpp>
#include <opx/grid.hpp>
#include <opx/image.hpp>
#include <opx/integrity.hpp>
#include <opx/lod.hpp>
#include <opx/metadata.hpp>
#include <opx/point_tile.hpp>
#include <opx/sensor_observation.hpp>
#include <opx/spatial_index.hpp>
#include <opx/superblock.hpp>
#include <opx/survey.hpp>
#include <opx/transform.hpp>
#include <opx/uncertainty.hpp>
#include <opx/vector_layer.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <iterator>
#include <limits>
#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace opx {

namespace {

struct ByteRange {
    std::uint64_t begin;
    std::uint64_t end;
    std::string name;
};

std::string format_validation_errors(const ValidationResult& result) {
    std::ostringstream message;
    message << "OPX validation failed";
    for (const ValidationError& error : result.errors) {
        message << "\n- " << to_string(error.severity) << " "
                << to_string(error.code) << ": " << error.message;
    }
    return message.str();
}

bool checked_end(std::uint64_t offset,
                 std::uint64_t size,
                 std::uint64_t& end) noexcept {
    if (size > std::numeric_limits<std::uint64_t>::max() - offset) {
        return false;
    }
    end = offset + size;
    return true;
}

bool ranges_overlap(const ByteRange& left, const ByteRange& right) noexcept {
    return left.begin < right.end && right.begin < left.end;
}

void add_range(ByteRange range,
               std::vector<ByteRange>& ranges,
               ValidationResult& result) {
    for (const ByteRange& existing : ranges) {
        if (ranges_overlap(range, existing)) {
            result.add(ValidationCode::block_range_overlap,
                       range.name + " overlaps " + existing.name + ".");
        }
    }
    ranges.push_back(std::move(range));
}

void validate_offset(const char* name,
                     std::uint64_t offset,
                     const OpxSuperblock& superblock,
                     ValidationResult& result) {
    if (offset == 0) {
        return;
    }

    if ((offset % kSuperblockAlignment) != 0) {
        result.add(ValidationCode::invalid_offset,
                   std::string(name) + " must be 8-byte aligned.");
    }
    if (offset < superblock.header_size) {
        result.add(ValidationCode::invalid_offset,
                   std::string(name) +
                       " must be zero or point beyond the Superblock.");
    }
    if (offset >= superblock.file_size) {
        result.add(ValidationCode::invalid_offset,
                   std::string(name) + " must point inside file_size.");
    }
}

std::uint64_t value_count_for_stream(
    const AttributeValueStream& stream) noexcept {
    if (attribute_type_is_float(stream.type)) {
        return static_cast<std::uint64_t>(stream.float_values.size());
    }
    if (attribute_type_is_signed_integer(stream.type)) {
        return static_cast<std::uint64_t>(stream.signed_values.size());
    }
    return static_cast<std::uint64_t>(stream.unsigned_values.size());
}

bool stream_byte_size(std::uint64_t value_count,
                      std::uint64_t element_size,
                      std::uint64_t& byte_size) noexcept {
    if (value_count != 0 &&
        element_size > std::numeric_limits<std::uint64_t>::max() /
                           value_count) {
        return false;
    }
    byte_size = value_count * element_size;
    return true;
}

bool has_only_active_value_vector(const AttributeValueStream& stream) noexcept {
    if (attribute_type_is_float(stream.type)) {
        return stream.signed_values.empty() && stream.unsigned_values.empty();
    }
    if (attribute_type_is_signed_integer(stream.type)) {
        return stream.unsigned_values.empty() && stream.float_values.empty();
    }
    return stream.signed_values.empty() && stream.float_values.empty();
}

bool signed_values_fit(const std::vector<std::int64_t>& values,
                       std::int64_t minimum,
                       std::int64_t maximum) {
    return std::all_of(values.begin(), values.end(),
                       [minimum, maximum](std::int64_t value) {
                           return value >= minimum && value <= maximum;
                       });
}

bool unsigned_values_fit(const std::vector<std::uint64_t>& values,
                         std::uint64_t maximum) {
    return std::all_of(values.begin(), values.end(),
                       [maximum](std::uint64_t value) {
                           return value <= maximum;
                       });
}

bool values_fit_attribute_type(const AttributeValueStream& stream) {
    switch (stream.type) {
    case AttributeType::Int8:
        return signed_values_fit(
            stream.signed_values,
            static_cast<std::int64_t>(std::numeric_limits<std::int8_t>::min()),
            static_cast<std::int64_t>(std::numeric_limits<std::int8_t>::max()));
    case AttributeType::UInt8:
        return unsigned_values_fit(
            stream.unsigned_values,
            static_cast<std::uint64_t>(
                std::numeric_limits<std::uint8_t>::max()));
    case AttributeType::Int16:
        return signed_values_fit(
            stream.signed_values,
            static_cast<std::int64_t>(
                std::numeric_limits<std::int16_t>::min()),
            static_cast<std::int64_t>(
                std::numeric_limits<std::int16_t>::max()));
    case AttributeType::UInt16:
        return unsigned_values_fit(
            stream.unsigned_values,
            static_cast<std::uint64_t>(
                std::numeric_limits<std::uint16_t>::max()));
    case AttributeType::Int32:
        return signed_values_fit(
            stream.signed_values,
            static_cast<std::int64_t>(
                std::numeric_limits<std::int32_t>::min()),
            static_cast<std::int64_t>(
                std::numeric_limits<std::int32_t>::max()));
    case AttributeType::UInt32:
        return unsigned_values_fit(
            stream.unsigned_values,
            static_cast<std::uint64_t>(
                std::numeric_limits<std::uint32_t>::max()));
    case AttributeType::Int64:
    case AttributeType::UInt64:
    case AttributeType::Float32:
    case AttributeType::Float64:
        return true;
    }
    return false;
}

bool uuid_is_zero(const std::uint8_t uuid[16]) noexcept {
    return std::all_of(uuid, uuid + 16, [](std::uint8_t value) {
        return value == 0;
    });
}

bool uuid_is_zero(const std::array<std::uint8_t, 16>& uuid) noexcept {
    return std::all_of(uuid.begin(), uuid.end(), [](std::uint8_t value) {
        return value == 0;
    });
}

bool uuid_equal(const std::uint8_t left[16],
                const std::uint8_t right[16]) noexcept {
    return std::equal(left, left + 16, right);
}

bool uuid_equal(const std::array<std::uint8_t, 16>& left,
                const std::uint8_t right[16]) noexcept {
    return std::equal(left.begin(), left.end(), right);
}

bool node_references_point_tile(const SpatialNodeDescriptor& node,
                                const BlockDescriptor& descriptor) noexcept {
    if (descriptor.block_type != block_type_value(BlockType::PointTile)) {
        return false;
    }

    const bool uuid_match =
        !uuid_is_zero(node.point_tile_block_uuid) &&
        uuid_equal(node.point_tile_block_uuid, descriptor.uuid);
    const bool offset_match =
        node.point_tile_payload_size != 0 &&
        node.point_tile_payload_offset == descriptor.payload_offset &&
        node.point_tile_payload_size == descriptor.payload_size;
    return uuid_match || offset_match;
}

bool descriptor_uuid_exists(const RootDirectory& directory,
                            BlockType block_type,
                            const std::array<std::uint8_t, 16>& uuid) {
    return std::any_of(
        directory.descriptors.begin(),
        directory.descriptors.end(),
        [block_type, &uuid](const BlockDescriptor& descriptor) {
            return descriptor.block_type == block_type_value(block_type) &&
                   uuid_equal(uuid, descriptor.uuid);
        });
}

bool points_equal(const VectorPoint& left,
                  const VectorPoint& right) noexcept {
    return left.x == right.x && left.y == right.y && left.z == right.z;
}

bool same_no_data(double value, double no_data_value) noexcept {
    if (std::isnan(value) && std::isnan(no_data_value)) {
        return true;
    }
    return value == no_data_value;
}

bool bbox_contains(const IntVector3& outer_min,
                   const IntVector3& outer_max,
                   const IntVector3& inner_min,
                   const IntVector3& inner_max) noexcept {
    return outer_min.x <= inner_min.x && outer_min.y <= inner_min.y &&
           outer_min.z <= inner_min.z && outer_max.x >= inner_max.x &&
           outer_max.y >= inner_max.y && outer_max.z >= inner_max.z;
}

bool quaternion_is_finite_and_nonzero(const std::array<double, 4>& value) {
    double sum = 0.0;
    for (const double component : value) {
        if (!std::isfinite(component)) {
            return false;
        }
        sum += component * component;
    }
    return sum > 0.0;
}

} // namespace

bool ValidationResult::ok() const noexcept {
    return std::none_of(errors.begin(), errors.end(),
                        [](const ValidationError& error) {
                            return error.severity ==
                                   ValidationSeverity::Error;
                        });
}

void ValidationResult::add(ValidationCode code, std::string message) {
    errors.push_back(ValidationError{code,
                                     std::move(message),
                                     ValidationSeverity::Error});
}

void ValidationResult::add_warning(ValidationCode code, std::string message) {
    errors.push_back(ValidationError{code,
                                     std::move(message),
                                     ValidationSeverity::Warning});
}

void ValidationResult::add_info(ValidationCode code, std::string message) {
    errors.push_back(ValidationError{code,
                                     std::move(message),
                                     ValidationSeverity::Info});
}

void ValidationResult::merge(const ValidationResult& other) {
    errors.insert(errors.end(), other.errors.begin(), other.errors.end());
}

OpxFormatError::OpxFormatError(ValidationResult result)
    : std::runtime_error(format_validation_errors(result)),
      result_(std::move(result)) {}

const ValidationResult& OpxFormatError::result() const noexcept {
    return result_;
}

std::string to_string(ValidationCode code) {
    switch (code) {
    case ValidationCode::invalid_magic:
        return "invalid_magic";
    case ValidationCode::invalid_directory_magic:
        return "invalid_directory_magic";
    case ValidationCode::invalid_crs_magic:
        return "invalid_crs_magic";
    case ValidationCode::invalid_metadata_magic:
        return "invalid_metadata_magic";
    case ValidationCode::invalid_image_magic:
        return "invalid_image_magic";
    case ValidationCode::invalid_vector_layer_magic:
        return "invalid_vector_layer_magic";
    case ValidationCode::invalid_survey_magic:
        return "invalid_survey_magic";
    case ValidationCode::invalid_grid_magic:
        return "invalid_grid_magic";
    case ValidationCode::invalid_lod_magic:
        return "invalid_lod_magic";
    case ValidationCode::invalid_transform_magic:
        return "invalid_transform_magic";
    case ValidationCode::invalid_integrity_magic:
        return "invalid_integrity_magic";
    case ValidationCode::invalid_geodetic_metadata_magic:
        return "invalid_geodetic_metadata_magic";
    case ValidationCode::invalid_quality_magic:
        return "invalid_quality_magic";
    case ValidationCode::invalid_sensor_observation_magic:
        return "invalid_sensor_observation_magic";
    case ValidationCode::invalid_attribute_schema_magic:
        return "invalid_attribute_schema_magic";
    case ValidationCode::invalid_point_tile_magic:
        return "invalid_point_tile_magic";
    case ValidationCode::invalid_spatial_index_magic:
        return "invalid_spatial_index_magic";
    case ValidationCode::unsupported_version:
        return "unsupported_version";
    case ValidationCode::invalid_header_size:
        return "invalid_header_size";
    case ValidationCode::invalid_directory_size:
        return "invalid_directory_size";
    case ValidationCode::invalid_crs_payload:
        return "invalid_crs_payload";
    case ValidationCode::invalid_metadata_payload:
        return "invalid_metadata_payload";
    case ValidationCode::invalid_image_payload:
        return "invalid_image_payload";
    case ValidationCode::invalid_vector_layer_payload:
        return "invalid_vector_layer_payload";
    case ValidationCode::invalid_survey_payload:
        return "invalid_survey_payload";
    case ValidationCode::invalid_grid_payload:
        return "invalid_grid_payload";
    case ValidationCode::invalid_lod_payload:
        return "invalid_lod_payload";
    case ValidationCode::invalid_transform_payload:
        return "invalid_transform_payload";
    case ValidationCode::invalid_integrity_payload:
        return "invalid_integrity_payload";
    case ValidationCode::invalid_geodetic_metadata_payload:
        return "invalid_geodetic_metadata_payload";
    case ValidationCode::invalid_quality_payload:
        return "invalid_quality_payload";
    case ValidationCode::invalid_sensor_observation_payload:
        return "invalid_sensor_observation_payload";
    case ValidationCode::invalid_attribute_schema:
        return "invalid_attribute_schema";
    case ValidationCode::invalid_attribute_descriptor:
        return "invalid_attribute_descriptor";
    case ValidationCode::invalid_compression_payload:
        return "invalid_compression_payload";
    case ValidationCode::invalid_point_tile_payload:
        return "invalid_point_tile_payload";
    case ValidationCode::invalid_spatial_index_payload:
        return "invalid_spatial_index_payload";
    case ValidationCode::invalid_descriptor_count:
        return "invalid_descriptor_count";
    case ValidationCode::invalid_file_size:
        return "invalid_file_size";
    case ValidationCode::invalid_offset:
        return "invalid_offset";
    case ValidationCode::invalid_block_range:
        return "invalid_block_range";
    case ValidationCode::block_range_overlap:
        return "block_range_overlap";
    case ValidationCode::invalid_coordinate_model:
        return "invalid_coordinate_model";
    case ValidationCode::unsupported_feature_flags:
        return "unsupported_feature_flags";
    case ValidationCode::unsupported_block_flags:
        return "unsupported_block_flags";
    case ValidationCode::unsupported_crs_flags:
        return "unsupported_crs_flags";
    case ValidationCode::unsupported_metadata_flags:
        return "unsupported_metadata_flags";
    case ValidationCode::unsupported_image_flags:
        return "unsupported_image_flags";
    case ValidationCode::unsupported_vector_layer_flags:
        return "unsupported_vector_layer_flags";
    case ValidationCode::unsupported_survey_flags:
        return "unsupported_survey_flags";
    case ValidationCode::unsupported_grid_flags:
        return "unsupported_grid_flags";
    case ValidationCode::unsupported_lod_flags:
        return "unsupported_lod_flags";
    case ValidationCode::unsupported_transform_flags:
        return "unsupported_transform_flags";
    case ValidationCode::unsupported_integrity_flags:
        return "unsupported_integrity_flags";
    case ValidationCode::unsupported_geodetic_metadata_flags:
        return "unsupported_geodetic_metadata_flags";
    case ValidationCode::unsupported_quality_flags:
        return "unsupported_quality_flags";
    case ValidationCode::unsupported_sensor_observation_flags:
        return "unsupported_sensor_observation_flags";
    case ValidationCode::unsupported_attribute_flags:
        return "unsupported_attribute_flags";
    case ValidationCode::unsupported_compression_codec:
        return "unsupported_compression_codec";
    case ValidationCode::unsupported_integrity_algorithm:
        return "unsupported_integrity_algorithm";
    case ValidationCode::unsupported_point_tile_flags:
        return "unsupported_point_tile_flags";
    case ValidationCode::unsupported_spatial_index_flags:
        return "unsupported_spatial_index_flags";
    case ValidationCode::unsupported_required_block:
        return "unsupported_required_block";
    case ValidationCode::missing_required_block:
        return "missing_required_block";
    case ValidationCode::checksum_mismatch:
        return "checksum_mismatch";
    case ValidationCode::validation_warning:
        return "validation_warning";
    case ValidationCode::validation_info:
        return "validation_info";
    case ValidationCode::nonzero_reserved_bytes:
        return "nonzero_reserved_bytes";
    case ValidationCode::nonzero_alignment_padding:
        return "nonzero_alignment_padding";
    }
    return "unknown";
}

std::string to_string(ValidationSeverity severity) {
    switch (severity) {
    case ValidationSeverity::Error:
        return "error";
    case ValidationSeverity::Warning:
        return "warning";
    case ValidationSeverity::Info:
        return "info";
    }
    return "unknown";
}

ValidationResult validate_superblock(const OpxSuperblock& superblock,
                                     std::uint64_t actual_file_size) {
    ValidationResult result;

    if (!has_valid_magic(superblock)) {
        result.add(ValidationCode::invalid_magic,
                   "Magic number must be \"OPX\\0\".");
    }

    if (superblock.major_version != kSupportedMajorVersion ||
        superblock.minor_version > kSupportedMinorVersion) {
        result.add(ValidationCode::unsupported_version,
                   "Supported OPX version is 1.0.");
    }

    if (superblock.header_size != kSuperblockSerializedSize) {
        result.add(ValidationCode::invalid_header_size,
                   "Superblock header_size must be " +
                       std::to_string(kSuperblockSerializedSize) + " bytes.");
    }

    if (superblock.file_size < superblock.header_size) {
        result.add(ValidationCode::invalid_file_size,
                   "file_size must be greater than or equal to header_size.");
    }

    if (actual_file_size != 0 && superblock.file_size != actual_file_size) {
        result.add(ValidationCode::invalid_file_size,
                   "file_size does not match the actual file length.");
    }

    validate_offset("root_directory_offset", superblock.root_directory_offset,
                    superblock, result);
    validate_offset("spatial_index_offset", superblock.spatial_index_offset,
                    superblock, result);
    validate_offset("metadata_offset", superblock.metadata_offset, superblock,
                    result);

    if ((superblock.feature_flags & ~kKnownFeatureFlags) != 0) {
        result.add(ValidationCode::unsupported_feature_flags,
                   "Unsupported Superblock feature flag bits are set.");
    }

    const bool reserved_is_zero =
        std::all_of(std::begin(superblock.reserved),
                    std::end(superblock.reserved),
                    [](std::uint8_t value) { return value == 0; });
    if (!reserved_is_zero) {
        result.add(ValidationCode::nonzero_reserved_bytes,
                   "Reserved Superblock bytes must be zero.");
    }

    return result;
}

ValidationResult validate_root_directory(const RootDirectory& directory,
                                         const OpxSuperblock& superblock,
                                         std::uint64_t directory_offset) {
    ValidationResult result;

    if (directory.version_major != kRootDirectoryVersionMajor ||
        directory.version_minor > kRootDirectoryVersionMinor) {
        result.add(ValidationCode::unsupported_version,
                   "Supported RootDirectory version is 1.0.");
    }

    if (directory.descriptors.size() > kMaxRootDirectoryDescriptors) {
        result.add(ValidationCode::invalid_descriptor_count,
                   "RootDirectory descriptor_count exceeds the reader limit.");
    }

    if (directory_offset != superblock.root_directory_offset) {
        result.add(ValidationCode::invalid_offset,
                   "Validated RootDirectory offset does not match the "
                   "Superblock root_directory_offset.");
    }

    if (directory_offset == 0) {
        result.add(ValidationCode::invalid_offset,
                   "RootDirectory offset must be nonzero when a directory is "
                   "present.");
    }
    if ((directory_offset % kSuperblockAlignment) != 0) {
        result.add(ValidationCode::invalid_offset,
                   "RootDirectory offset must be 8-byte aligned.");
    }
    if (directory_offset < superblock.header_size) {
        result.add(ValidationCode::invalid_offset,
                   "RootDirectory offset must point beyond the Superblock.");
    }
    if (directory_offset >= superblock.file_size) {
        result.add(ValidationCode::invalid_offset,
                   "RootDirectory offset must point inside file_size.");
    }

    std::uint64_t directory_end = 0;
    const std::uint64_t directory_size =
        root_directory_serialized_size(directory);
    const bool directory_end_ok =
        checked_end(directory_offset, directory_size, directory_end);
    if (!directory_end_ok || directory_end > superblock.file_size) {
        result.add(ValidationCode::invalid_directory_size,
                   "RootDirectory range exceeds file_size.");
    }

    std::vector<ByteRange> ranges;
    add_range(ByteRange{0, superblock.header_size, "Superblock"}, ranges,
              result);
    if (directory_end_ok) {
        add_range(ByteRange{directory_offset, directory_end, "RootDirectory"},
                  ranges, result);
    }

    bool has_metadata_block = false;
    bool has_crs_block = false;
    bool has_spatial_index_block = false;
    for (std::size_t i = 0; i < directory.descriptors.size(); ++i) {
        const BlockDescriptor& descriptor = directory.descriptors[i];
        const std::string descriptor_name =
            "BlockDescriptor[" + std::to_string(i) + "]";
        const std::string block_name =
            "Block[" + std::to_string(i) + "] " +
            block_type_name(descriptor.block_type);

        std::uint64_t descriptor_offset = 0;
        if (!checked_end(directory_offset, kRootDirectoryHeaderSize,
                         descriptor_offset) ||
            !checked_end(descriptor_offset,
                         static_cast<std::uint64_t>(i) *
                             kBlockDescriptorSerializedSize,
                         descriptor_offset)) {
            result.add(ValidationCode::invalid_block_range,
                       descriptor_name + " offset overflows uint64.");
        } else if ((descriptor_offset % kSuperblockAlignment) != 0) {
            result.add(ValidationCode::invalid_offset,
                       descriptor_name + " must be 8-byte aligned.");
        }

        if (descriptor.block_type == block_type_value(BlockType::Metadata)) {
            has_metadata_block = true;
            if (descriptor.version_major != kMetadataBlockVersionMajor ||
                descriptor.version_minor > kMetadataBlockVersionMinor) {
                result.add(ValidationCode::unsupported_version,
                           block_name +
                               " descriptor version must be supported "
                               "Metadata version 1.0.");
            }
            if (superblock.metadata_offset != 0 &&
                descriptor.payload_offset != superblock.metadata_offset) {
                result.add(ValidationCode::invalid_offset,
                           block_name +
                               " payload_offset must match Superblock "
                               "metadata_offset when present.");
            }
        }
        if (descriptor.block_type == block_type_value(BlockType::Image) &&
            (descriptor.version_major != kImageBlockVersionMajor ||
             descriptor.version_minor > kImageBlockVersionMinor)) {
            result.add(ValidationCode::unsupported_version,
                       block_name +
                           " descriptor version must be supported Image "
                           "version 1.0.");
        }
        if (descriptor.block_type ==
                block_type_value(BlockType::VectorLayer) &&
            (descriptor.version_major != kVectorLayerVersionMajor ||
             descriptor.version_minor > kVectorLayerVersionMinor)) {
            result.add(ValidationCode::unsupported_version,
                       block_name +
                           " descriptor version must be supported "
                           "VectorLayer version 1.0.");
        }
        if (descriptor.block_type ==
                block_type_value(BlockType::ControlPoints) &&
            (descriptor.version_major != kSurveyBlockVersionMajor ||
             descriptor.version_minor > kSurveyBlockVersionMinor)) {
            result.add(ValidationCode::unsupported_version,
                       block_name +
                           " descriptor version must be supported Survey "
                           "version 1.0.");
        }
        if (descriptor.block_type == block_type_value(BlockType::Grid) &&
            (descriptor.version_major != kGridBlockVersionMajor ||
             descriptor.version_minor > kGridBlockVersionMinor)) {
            result.add(ValidationCode::unsupported_version,
                       block_name +
                           " descriptor version must be supported Grid "
                           "version 1.0.");
        }
        if (descriptor.block_type == block_type_value(BlockType::LodSummary) &&
            (descriptor.version_major != kLodSummaryVersionMajor ||
             descriptor.version_minor > kLodSummaryVersionMinor)) {
            result.add(ValidationCode::unsupported_version,
                       block_name +
                           " descriptor version must be supported LodSummary "
                           "version 1.0.");
        }
        if (descriptor.block_type == block_type_value(BlockType::Transform) &&
            (descriptor.version_major != kTransformBlockVersionMajor ||
             descriptor.version_minor > kTransformBlockVersionMinor)) {
            result.add(ValidationCode::unsupported_version,
                       block_name +
                           " descriptor version must be supported Transform "
                           "version 1.0.");
        }
        if (descriptor.block_type == block_type_value(BlockType::Integrity) &&
            (descriptor.version_major != kIntegrityBlockVersionMajor ||
             descriptor.version_minor > kIntegrityBlockVersionMinor)) {
            result.add(ValidationCode::unsupported_version,
                       block_name +
                           " descriptor version must be supported Integrity "
                           "version 1.0.");
        }
        if (descriptor.block_type ==
                block_type_value(BlockType::GeodeticMetadata) &&
            (descriptor.version_major != kGeodeticMetadataBlockVersionMajor ||
             descriptor.version_minor > kGeodeticMetadataBlockVersionMinor)) {
            result.add(ValidationCode::unsupported_version,
                       block_name +
                           " descriptor version must be supported "
                           "GeodeticMetadata version 1.0.");
        }
        if (descriptor.block_type == block_type_value(BlockType::Quality) &&
            (descriptor.version_major != kQualityBlockVersionMajor ||
             descriptor.version_minor > kQualityBlockVersionMinor)) {
            result.add(ValidationCode::unsupported_version,
                       block_name +
                           " descriptor version must be supported Quality "
                           "version 1.0.");
        }
        if (descriptor.block_type ==
                block_type_value(BlockType::SensorObservation) &&
            (descriptor.version_major !=
                 kSensorObservationBlockVersionMajor ||
             descriptor.version_minor >
                 kSensorObservationBlockVersionMinor)) {
            result.add(ValidationCode::unsupported_version,
                       block_name +
                           " descriptor version must be supported "
                           "SensorObservation version 1.0.");
        }
        if (descriptor.block_type == block_type_value(BlockType::Crs)) {
            has_crs_block = true;
            if (descriptor.version_major != kCrsBlockVersionMajor ||
                descriptor.version_minor > kCrsBlockVersionMinor) {
                result.add(ValidationCode::unsupported_version,
                           block_name +
                               " descriptor version must be supported CRS "
                           "version 1.0.");
            }
        }
        if (descriptor.block_type ==
            block_type_value(BlockType::SpatialIndex)) {
            has_spatial_index_block = true;
            if (descriptor.version_major != kSpatialIndexVersionMajor ||
                descriptor.version_minor > kSpatialIndexVersionMinor) {
                result.add(ValidationCode::unsupported_version,
                           block_name +
                               " descriptor version must be supported "
                               "SpatialIndex version 1.0.");
            }
            if (superblock.spatial_index_offset != 0 &&
                descriptor.payload_offset != superblock.spatial_index_offset) {
                result.add(ValidationCode::invalid_offset,
                           block_name +
                               " payload_offset must match Superblock "
                               "spatial_index_offset when present.");
            }
        }
        if (descriptor.block_type == block_type_value(BlockType::PointTile) &&
            (descriptor.version_major != kPointTileVersionMajor ||
             descriptor.version_minor > kPointTileVersionMinor)) {
            result.add(ValidationCode::unsupported_version,
                       block_name +
                           " descriptor version must be supported PointTile "
                           "version 1.0 or 1.1.");
        }

        const std::uint64_t unknown_flags =
            descriptor.flags & ~kKnownBlockDescriptorFlags;
        if (unknown_flags != 0) {
            result.add(ValidationCode::unsupported_block_flags,
                       block_name + " has unknown flag bits set.");
        }
        if ((descriptor.flags & kBlockFlagEncryptedReserved) != 0) {
            result.add(ValidationCode::unsupported_block_flags,
                       block_name +
                           " uses the encrypted/reserved flag, which is not "
                           "supported in this draft.");
        }
        if (!is_known_block_type(descriptor.block_type) &&
            block_descriptor_has_flag(descriptor, kBlockFlagRequired)) {
            result.add(ValidationCode::unsupported_required_block,
                       block_name +
                           " is marked required but the block type is "
                           "unknown.");
        }

        if (descriptor.payload_size == 0) {
            if (descriptor.payload_offset != 0 &&
                (descriptor.payload_offset % kSuperblockAlignment) != 0) {
                result.add(ValidationCode::invalid_offset,
                           block_name +
                               " zero-length payload offset must be 8-byte "
                               "aligned when present.");
            }
            if (descriptor.payload_offset > superblock.file_size) {
                result.add(ValidationCode::invalid_block_range,
                           block_name +
                               " zero-length payload offset exceeds "
                               "file_size.");
            }
            continue;
        }

        if ((descriptor.payload_offset % kSuperblockAlignment) != 0) {
            result.add(ValidationCode::invalid_offset,
                       block_name + " payload_offset must be 8-byte aligned.");
        }
        if (descriptor.payload_offset < superblock.header_size) {
            result.add(ValidationCode::invalid_block_range,
                       block_name +
                           " payload_offset must point beyond the Superblock.");
        }

        std::uint64_t payload_end = 0;
        const bool payload_end_ok = checked_end(
            descriptor.payload_offset, descriptor.payload_size, payload_end);
        if (!payload_end_ok || payload_end > superblock.file_size) {
            result.add(ValidationCode::invalid_block_range,
                       block_name + " payload range exceeds file_size.");
        } else {
            add_range(ByteRange{descriptor.payload_offset, payload_end,
                                block_name + " payload"},
                      ranges, result);
        }
    }

    if ((superblock.feature_flags & kFeatureRequiresMetadataBlock) != 0 &&
        !has_metadata_block) {
        result.add(ValidationCode::missing_required_block,
                   "Superblock feature flags require a Metadata block.");
    }
    if ((superblock.feature_flags & kFeatureRequiresCrsBlock) != 0 &&
        !has_crs_block) {
        result.add(ValidationCode::missing_required_block,
                   "Superblock feature flags require a CRS block.");
    }
    if ((superblock.feature_flags & kFeatureRequiresSpatialIndexBlock) != 0 &&
        !has_spatial_index_block) {
        result.add(ValidationCode::missing_required_block,
                   "Superblock feature flags require a SpatialIndex block.");
    }

    return result;
}

ValidationResult validate_crs_block(const CrsBlock& crs) {
    ValidationResult result;

    if (crs.version_major != kCrsBlockVersionMajor ||
        crs.version_minor > kCrsBlockVersionMinor) {
        result.add(ValidationCode::unsupported_version,
                   "Supported CRS block version is 1.0.");
    }

    if ((crs.flags & ~kKnownCrsFlags) != 0) {
        result.add(ValidationCode::unsupported_crs_flags,
                   "Unsupported CRS block flag bits are set.");
    }

    if (!std::isfinite(crs.coordinate_epoch)) {
        result.add(ValidationCode::invalid_crs_payload,
                   "CRS coordinate_epoch must be finite.");
    }

    const std::uint64_t string_sizes[] = {
        static_cast<std::uint64_t>(crs.wkt2.size()),
        static_cast<std::uint64_t>(crs.projjson.size()),
        static_cast<std::uint64_t>(crs.vertical_crs.size()),
        static_cast<std::uint64_t>(crs.local_engineering_crs_name.size()),
        static_cast<std::uint64_t>(crs.coordinate_model.unit_name.size())};
    if (std::any_of(std::begin(string_sizes),
                    std::end(string_sizes),
                    [](std::uint64_t size) {
                        return size > kMaxCrsStringBytes;
                    })) {
        result.add(ValidationCode::invalid_crs_payload,
                   "CRS strings exceed the supported size limit.");
    }

    if (!crs.coordinate_model.scale_x.is_valid()) {
        result.add(ValidationCode::invalid_coordinate_model,
                   "CRS scale_x must have positive numerator and "
                   "denominator.");
    }
    if (!crs.coordinate_model.scale_y.is_valid()) {
        result.add(ValidationCode::invalid_coordinate_model,
                   "CRS scale_y must have positive numerator and "
                   "denominator.");
    }
    if (!crs.coordinate_model.scale_z.is_valid()) {
        result.add(ValidationCode::invalid_coordinate_model,
                   "CRS scale_z must have positive numerator and "
                   "denominator.");
    }

    const bool has_meaningful_definition =
        crs.epsg_code != 0 || !crs.wkt2.empty() || !crs.projjson.empty() ||
        !crs.vertical_crs.empty() ||
        !crs.local_engineering_crs_name.empty();
    if (!has_meaningful_definition) {
        result.add_warning(
            ValidationCode::validation_warning,
            "CRS block has no EPSG, WKT2, PROJJSON, vertical CRS, or local "
            "engineering CRS definition.");
    }
    if (crs.epsg_code != 0 && !crs.wkt2.empty()) {
        const std::string epsg_text = std::to_string(crs.epsg_code);
        if (crs.wkt2.find("EPSG") != std::string::npos &&
            crs.wkt2.find(epsg_text) == std::string::npos) {
            result.add_warning(
                ValidationCode::validation_warning,
                "CRS WKT text mentions EPSG but does not include the stored "
                "EPSG code " +
                    epsg_text + ".");
        }
    }

    return result;
}

ValidationResult validate_metadata_block(const MetadataBlock& metadata) {
    ValidationResult result;

    if (metadata.version_major != kMetadataBlockVersionMajor ||
        metadata.version_minor > kMetadataBlockVersionMinor) {
        result.add(ValidationCode::unsupported_version,
                   "Supported Metadata block version is 1.0.");
    }

    if ((metadata.flags & ~kKnownMetadataFlags) != 0) {
        result.add(ValidationCode::unsupported_metadata_flags,
                   "Unsupported Metadata block flag bits are set.");
    }

    if (metadata.entries.size() > kMaxMetadataEntries) {
        result.add(ValidationCode::invalid_metadata_payload,
                   "Metadata entry_count exceeds the supported limit.");
    }

    std::vector<std::string> keys;
    keys.reserve(metadata.entries.size());
    for (const MetadataEntry& entry : metadata.entries) {
        if (entry.key.empty()) {
            result.add(ValidationCode::invalid_metadata_payload,
                       "Metadata keys must be non-empty.");
        } else if (std::find(keys.begin(), keys.end(), entry.key) !=
                   keys.end()) {
            result.add(ValidationCode::invalid_metadata_payload,
                       "Metadata key \"" + entry.key + "\" is duplicated.");
        } else {
            keys.push_back(entry.key);
        }

        if (entry.key.size() > kMaxMetadataStringBytes) {
            result.add(ValidationCode::invalid_metadata_payload,
                       "Metadata key \"" + entry.key +
                           "\" exceeds the supported size limit.");
        }
        if (!is_known_metadata_value_type(
                metadata_value_type_value(entry.value.type))) {
            result.add(ValidationCode::invalid_metadata_payload,
                       "Metadata key \"" + entry.key +
                           "\" has an unknown value type.");
        }
        if (entry.value.type == MetadataValueType::String &&
            entry.value.string_value.size() > kMaxMetadataStringBytes) {
            result.add(ValidationCode::invalid_metadata_payload,
                       "Metadata string value for key \"" + entry.key +
                           "\" exceeds the supported size limit.");
        }
    }

    const char* recommended_keys[] = {"format.name",
                                      "generator.name",
                                      "project.name"};
    for (const char* key : recommended_keys) {
        if (std::find(keys.begin(), keys.end(), key) == keys.end()) {
            result.add_warning(
                ValidationCode::validation_warning,
                std::string("Recommended Metadata key \"") + key +
                    "\" is missing.");
        }
    }

    return result;
}

ValidationResult validate_image_block(const ImageBlock& image,
                                      const RootDirectory* root_directory) {
    ValidationResult result;

    if (image.version_major != kImageBlockVersionMajor ||
        image.version_minor > kImageBlockVersionMinor) {
        result.add(ValidationCode::unsupported_version,
                   "Supported Image block version is 1.0.");
    }

    if ((image.flags & ~kKnownImageFlags) != 0) {
        result.add(ValidationCode::unsupported_image_flags,
                   "Unsupported Image block flag bits are set.");
    }

    if (!is_known_image_type(image_type_value(image.image_type))) {
        result.add(ValidationCode::invalid_image_payload,
                   "Image type is unsupported.");
    }
    if (!is_known_image_encoding(image_encoding_value(image.encoding))) {
        result.add(ValidationCode::invalid_image_payload,
                   "Image encoding is unsupported.");
    }

    if (image.width == 0 || image.height == 0) {
        result.add(ValidationCode::invalid_image_payload,
                   "Image width and height must be positive.");
    }

    if (image.linked_point_tile_uuids.size() > kMaxImageLinkedTiles) {
        result.add(ValidationCode::invalid_image_payload,
                   "Image linked_tile_count exceeds the supported limit.");
    }
    if (image.encoded_image.size() > kMaxEncodedImageBytes) {
        result.add(ValidationCode::invalid_image_payload,
                   "Encoded image byte count exceeds the supported limit.");
    }

    if (image.image_type == ImageType::Perspective && !image.intrinsics) {
        result.add(ValidationCode::invalid_image_payload,
                   "Perspective images must include camera intrinsics.");
    }
    if ((image.image_type == ImageType::Perspective ||
         image.image_type == ImageType::Panorama) &&
        !image.pose) {
        result.add(ValidationCode::invalid_image_payload,
                   "Perspective and panorama images must include a pose.");
    }
    if (image.image_type == ImageType::Ortho && !image.georeferencing) {
        result.add(ValidationCode::invalid_image_payload,
                   "Ortho images must include georeferencing.");
    }

    if (image.pose) {
        for (const double component : image.pose->orientation_quaternion) {
            if (!std::isfinite(component)) {
                result.add(ValidationCode::invalid_image_payload,
                           "Image pose quaternion values must be finite.");
                break;
            }
        }
    }

    if (image.intrinsics) {
        const PerspectiveCameraIntrinsics& intrinsics = *image.intrinsics;
        if (intrinsics.width == 0 || intrinsics.height == 0) {
            result.add(ValidationCode::invalid_image_payload,
                       "Perspective intrinsics width and height must be "
                       "positive.");
        }
        if (intrinsics.width != image.width ||
            intrinsics.height != image.height) {
            result.add(ValidationCode::invalid_image_payload,
                       "Perspective intrinsics dimensions must match image "
                       "dimensions.");
        }
        if (!std::isfinite(intrinsics.focal_x) ||
            !std::isfinite(intrinsics.focal_y) ||
            !std::isfinite(intrinsics.principal_x) ||
            !std::isfinite(intrinsics.principal_y)) {
            result.add(ValidationCode::invalid_image_payload,
                       "Perspective intrinsics numeric fields must be "
                       "finite.");
        }
        if (intrinsics.focal_x <= 0.0 || intrinsics.focal_y <= 0.0) {
            result.add(ValidationCode::invalid_image_payload,
                       "Perspective focal lengths must be positive.");
        }
        if (intrinsics.distortion_model.size() > kMaxImageStringBytes) {
            result.add(ValidationCode::invalid_image_payload,
                       "Image distortion model string exceeds the supported "
                       "size limit.");
        }
        if (intrinsics.distortion_parameters.size() >
            kMaxImageDistortionParameters) {
            result.add(ValidationCode::invalid_image_payload,
                       "Image distortion parameter count exceeds the "
                       "supported limit.");
        }
        for (const double parameter : intrinsics.distortion_parameters) {
            if (!std::isfinite(parameter)) {
                result.add(ValidationCode::invalid_image_payload,
                           "Image distortion parameters must be finite.");
                break;
            }
        }
    }

    if (image.georeferencing) {
        const OrthoGeoreferencing& georef = *image.georeferencing;
        if (georef.crs_reference.size() > kMaxImageStringBytes) {
            result.add(ValidationCode::invalid_image_payload,
                       "Image CRS reference string exceeds the supported "
                       "size limit.");
        }
        if (!georef.pixel_size_x.is_valid()) {
            result.add(ValidationCode::invalid_image_payload,
                       "Image georeferencing pixel_size_x must have positive "
                       "numerator and denominator.");
        }
        if (!georef.pixel_size_y.is_valid()) {
            result.add(ValidationCode::invalid_image_payload,
                       "Image georeferencing pixel_size_y must have positive "
                       "numerator and denominator.");
        }
        if (!std::isfinite(georef.rotation)) {
            result.add(ValidationCode::invalid_image_payload,
                       "Image georeferencing rotation must be finite.");
        }
    }

    if (root_directory != nullptr) {
        for (const std::array<std::uint8_t, 16>& uuid :
             image.linked_point_tile_uuids) {
            if (uuid_is_zero(uuid)) {
                result.add(ValidationCode::invalid_image_payload,
                           "Image linked PointTile UUIDs must be nonzero.");
                continue;
            }

            const bool found = std::any_of(
                root_directory->descriptors.begin(),
                root_directory->descriptors.end(),
                [&uuid](const BlockDescriptor& descriptor) {
                    return descriptor.block_type ==
                               block_type_value(BlockType::PointTile) &&
                           uuid_equal(uuid, descriptor.uuid);
                });
            if (!found) {
                result.add(ValidationCode::invalid_image_payload,
                           "Image linked PointTile UUID does not exist in "
                           "the RootDirectory.");
            }
        }
    }

    return result;
}

ValidationResult validate_vector_layer_block(
    const VectorLayerBlock& layer,
    const RootDirectory* root_directory) {
    ValidationResult result;

    if (layer.version_major != kVectorLayerVersionMajor ||
        layer.version_minor > kVectorLayerVersionMinor) {
        result.add(ValidationCode::unsupported_version,
                   "Supported VectorLayer block version is 1.0.");
    }

    if ((layer.flags & ~kKnownVectorLayerFlags) != 0) {
        result.add(ValidationCode::unsupported_vector_layer_flags,
                   "Unsupported VectorLayer block flag bits are set.");
    }

    if (!is_known_vector_geometry_type(
            vector_geometry_type_value(layer.geometry_type))) {
        result.add(ValidationCode::invalid_vector_layer_payload,
                   "VectorLayer geometry type is unsupported.");
    }

    if (layer.layer_name.empty()) {
        result.add(ValidationCode::invalid_vector_layer_payload,
                   "VectorLayer layer_name must be non-empty.");
    }
    if (layer.layer_name.size() > kMaxVectorLayerStringBytes) {
        result.add(ValidationCode::invalid_vector_layer_payload,
                   "VectorLayer layer_name exceeds the supported size "
                   "limit.");
    }
    if (layer.crs_override &&
        layer.crs_override->size() > kMaxVectorLayerStringBytes) {
        result.add(ValidationCode::invalid_vector_layer_payload,
                   "VectorLayer CRS override string exceeds the supported "
                   "size limit.");
    }
    if (layer.features.size() > kMaxVectorFeatures) {
        result.add(ValidationCode::invalid_vector_layer_payload,
                   "VectorLayer feature_count exceeds the supported limit.");
    }

    result.merge(validate_metadata_block(layer.layer_metadata));

    std::vector<std::uint64_t> feature_ids;
    feature_ids.reserve(layer.features.size());
    for (std::size_t feature_index = 0;
         feature_index < layer.features.size();
         ++feature_index) {
        const VectorFeature& feature = layer.features[feature_index];
        const std::string feature_name =
            "VectorFeature[" + std::to_string(feature_index) + "]";

        if (std::find(feature_ids.begin(),
                      feature_ids.end(),
                      feature.feature_id) != feature_ids.end()) {
            result.add(ValidationCode::invalid_vector_layer_payload,
                       feature_name + " feature_id is duplicated.");
        } else {
            feature_ids.push_back(feature.feature_id);
        }

        if (feature.parts.empty()) {
            result.add(ValidationCode::invalid_vector_layer_payload,
                       feature_name +
                           " geometry must contain at least one part.");
        }
        if (feature.parts.size() > kMaxVectorGeometryParts) {
            result.add(ValidationCode::invalid_vector_layer_payload,
                       feature_name +
                           " part_count exceeds the supported limit.");
        }
        if (feature.attributes.size() > kMaxVectorFeatureAttributes) {
            result.add(ValidationCode::invalid_vector_layer_payload,
                       feature_name +
                           " attribute count exceeds the supported limit.");
        }
        if (feature.linked_point_tile_uuids.size() >
                kMaxVectorLinkedBlocks ||
            feature.linked_image_uuids.size() > kMaxVectorLinkedBlocks) {
            result.add(ValidationCode::invalid_vector_layer_payload,
                       feature_name +
                           " linked block count exceeds the supported "
                           "limit.");
        }
        if (feature.text.size() > kMaxVectorLayerStringBytes) {
            result.add(ValidationCode::invalid_vector_layer_payload,
                       feature_name +
                           " text string exceeds the supported size limit.");
        }

        MetadataBlock attributes;
        attributes.entries = feature.attributes;
        result.merge(validate_metadata_block(attributes));

        const auto require_line_part =
            [&result, &feature_name](const VectorGeometryPart& part,
                                     std::size_t part_index) {
            if (part.points.size() < 2) {
                result.add(ValidationCode::invalid_vector_layer_payload,
                           feature_name + " part " +
                               std::to_string(part_index) +
                               " LineString requires at least two points.");
            }
        };
        const auto require_polygon_ring =
            [&result, &feature_name](const VectorGeometryPart& part,
                                     std::size_t part_index) {
            if (part.points.size() < 4) {
                result.add(ValidationCode::invalid_vector_layer_payload,
                           feature_name + " part " +
                               std::to_string(part_index) +
                               " Polygon ring requires at least four "
                               "points.");
                return;
            }
            if (!points_equal(part.points.front(), part.points.back())) {
                result.add(ValidationCode::invalid_vector_layer_payload,
                           feature_name + " part " +
                               std::to_string(part_index) +
                               " Polygon ring must be closed.");
            }
        };

        switch (layer.geometry_type) {
        case VectorGeometryType::LineString:
            if (feature.parts.size() != 1) {
                result.add(ValidationCode::invalid_vector_layer_payload,
                           feature_name +
                               " LineString must contain exactly one part.");
            }
            if (!feature.parts.empty()) {
                require_line_part(feature.parts.front(), 0);
            }
            break;
        case VectorGeometryType::Polygon:
            for (std::size_t part_index = 0;
                 part_index < feature.parts.size();
                 ++part_index) {
                require_polygon_ring(feature.parts[part_index], part_index);
            }
            break;
        case VectorGeometryType::MultiLineString:
            for (std::size_t part_index = 0;
                 part_index < feature.parts.size();
                 ++part_index) {
                require_line_part(feature.parts[part_index], part_index);
            }
            break;
        case VectorGeometryType::MultiPolygon:
            for (std::size_t part_index = 0;
                 part_index < feature.parts.size();
                 ++part_index) {
                require_polygon_ring(feature.parts[part_index], part_index);
            }
            break;
        case VectorGeometryType::TextLabel:
            if (feature.text.empty()) {
                result.add(ValidationCode::invalid_vector_layer_payload,
                           feature_name + " TextLabel requires text.");
            }
            if (feature.parts.size() != 1 ||
                feature.parts.front().points.size() != 1) {
                result.add(ValidationCode::invalid_vector_layer_payload,
                           feature_name +
                               " TextLabel requires exactly one anchor "
                               "point.");
            }
            break;
        }

        if (root_directory != nullptr) {
            for (const std::array<std::uint8_t, 16>& uuid :
                 feature.linked_point_tile_uuids) {
                if (uuid_is_zero(uuid)) {
                    result.add(ValidationCode::invalid_vector_layer_payload,
                               feature_name +
                                   " linked PointTile UUIDs must be "
                                   "nonzero.");
                    continue;
                }
                if (!descriptor_uuid_exists(
                        *root_directory, BlockType::PointTile, uuid)) {
                    result.add(ValidationCode::invalid_vector_layer_payload,
                               feature_name +
                                   " linked PointTile UUID does not exist "
                                   "in the RootDirectory.");
                }
            }

            for (const std::array<std::uint8_t, 16>& uuid :
                 feature.linked_image_uuids) {
                if (uuid_is_zero(uuid)) {
                    result.add(ValidationCode::invalid_vector_layer_payload,
                               feature_name +
                                   " linked Image UUIDs must be nonzero.");
                    continue;
                }
                if (!descriptor_uuid_exists(
                        *root_directory, BlockType::Image, uuid)) {
                    result.add(ValidationCode::invalid_vector_layer_payload,
                               feature_name +
                                   " linked Image UUID does not exist in "
                                   "the RootDirectory.");
                }
            }
        }
    }

    return result;
}

ValidationResult validate_survey_block(const SurveyBlock& survey) {
    ValidationResult result;

    if (survey.version_major != kSurveyBlockVersionMajor ||
        survey.version_minor > kSurveyBlockVersionMinor) {
        result.add(ValidationCode::unsupported_version,
                   "Supported Survey block version is 1.0.");
    }

    if ((survey.flags & ~kKnownSurveyFlags) != 0) {
        result.add(ValidationCode::unsupported_survey_flags,
                   "Unsupported Survey block flag bits are set.");
    }

    if (survey.network.control_points.size() > kMaxSurveyControlPoints) {
        result.add(ValidationCode::invalid_survey_payload,
                   "Survey control_point_count exceeds the supported limit.");
    }
    if (survey.network.scan_setups.size() > kMaxSurveyScanSetups) {
        result.add(ValidationCode::invalid_survey_payload,
                   "Survey scan_setup_count exceeds the supported limit.");
    }
    if (survey.network.observations.size() > kMaxSurveyObservations) {
        result.add(ValidationCode::invalid_survey_payload,
                   "Survey observation_count exceeds the supported limit.");
    }

    std::vector<std::uint64_t> control_point_ids;
    control_point_ids.reserve(survey.network.control_points.size());
    for (std::size_t i = 0; i < survey.network.control_points.size(); ++i) {
        const ControlPoint& point = survey.network.control_points[i];
        const std::string point_name =
            "ControlPoint[" + std::to_string(i) + "]";

        if (std::find(control_point_ids.begin(),
                      control_point_ids.end(),
                      point.id) != control_point_ids.end()) {
            result.add(ValidationCode::invalid_survey_payload,
                       point_name + " id is duplicated.");
        } else {
            control_point_ids.push_back(point.id);
        }

        if (point.name.empty()) {
            result.add(ValidationCode::invalid_survey_payload,
                       point_name + " name must be non-empty.");
        }
        if (point.name.size() > kMaxSurveyStringBytes) {
            result.add(ValidationCode::invalid_survey_payload,
                       point_name +
                           " name exceeds the supported size limit.");
        }
        if (!std::isfinite(point.accuracy_x) ||
            !std::isfinite(point.accuracy_y) ||
            !std::isfinite(point.accuracy_z) || point.accuracy_x < 0.0 ||
            point.accuracy_y < 0.0 || point.accuracy_z < 0.0) {
            result.add(ValidationCode::invalid_survey_payload,
                       point_name +
                           " accuracy values must be finite and "
                           "non-negative.");
        }
        if (!is_known_control_point_type(
                control_point_type_value(point.point_type))) {
            result.add(ValidationCode::invalid_survey_payload,
                       point_name + " point_type is unsupported.");
        }
        if (point.attributes.size() > kMaxSurveyAttributes) {
            result.add(ValidationCode::invalid_survey_payload,
                       point_name +
                           " attribute count exceeds the supported limit.");
        }

        MetadataBlock attributes;
        attributes.entries = point.attributes;
        result.merge(validate_metadata_block(attributes));
    }

    std::vector<std::uint64_t> scan_setup_ids;
    scan_setup_ids.reserve(survey.network.scan_setups.size());
    for (std::size_t i = 0; i < survey.network.scan_setups.size(); ++i) {
        const ScanSetup& setup = survey.network.scan_setups[i];
        const std::string setup_name =
            "ScanSetup[" + std::to_string(i) + "]";

        if (std::find(scan_setup_ids.begin(),
                      scan_setup_ids.end(),
                      setup.id) != scan_setup_ids.end()) {
            result.add(ValidationCode::invalid_survey_payload,
                       setup_name + " id is duplicated.");
        } else {
            scan_setup_ids.push_back(setup.id);
        }

        const std::uint64_t string_sizes[] = {
            static_cast<std::uint64_t>(setup.name.size()),
            static_cast<std::uint64_t>(setup.timestamp.size()),
            static_cast<std::uint64_t>(setup.instrument_name.size()),
            static_cast<std::uint64_t>(setup.serial_number.size())};
        if (std::any_of(std::begin(string_sizes),
                        std::end(string_sizes),
                        [](std::uint64_t size) {
                            return size > kMaxSurveyStringBytes;
                        })) {
            result.add(ValidationCode::invalid_survey_payload,
                       setup_name +
                           " strings exceed the supported size limit.");
        }

        for (const double component : setup.orientation_quaternion) {
            if (!std::isfinite(component)) {
                result.add(ValidationCode::invalid_survey_payload,
                           setup_name +
                               " orientation quaternion values must be "
                               "finite.");
                break;
            }
        }
        if (setup.attributes.size() > kMaxSurveyAttributes) {
            result.add(ValidationCode::invalid_survey_payload,
                       setup_name +
                           " attribute count exceeds the supported limit.");
        }

        MetadataBlock attributes;
        attributes.entries = setup.attributes;
        result.merge(validate_metadata_block(attributes));
    }

    std::vector<std::uint64_t> observation_ids;
    observation_ids.reserve(survey.network.observations.size());
    for (std::size_t i = 0; i < survey.network.observations.size(); ++i) {
        const SurveyObservation& observation =
            survey.network.observations[i];
        const std::string observation_name =
            "SurveyObservation[" + std::to_string(i) + "]";

        if (std::find(observation_ids.begin(),
                      observation_ids.end(),
                      observation.id) != observation_ids.end()) {
            result.add(ValidationCode::invalid_survey_payload,
                       observation_name + " id is duplicated.");
        } else {
            observation_ids.push_back(observation.id);
        }

        if (std::find(scan_setup_ids.begin(),
                      scan_setup_ids.end(),
                      observation.setup_id) == scan_setup_ids.end()) {
            result.add(ValidationCode::invalid_survey_payload,
                       observation_name +
                           " references a missing ScanSetup id.");
        }
        if (std::find(control_point_ids.begin(),
                      control_point_ids.end(),
                      observation.target_control_point_id) ==
            control_point_ids.end()) {
            result.add(ValidationCode::invalid_survey_payload,
                       observation_name +
                           " references a missing ControlPoint id.");
        }

        if (!std::isfinite(observation.residual_x) ||
            !std::isfinite(observation.residual_y) ||
            !std::isfinite(observation.residual_z)) {
            result.add(ValidationCode::invalid_survey_payload,
                       observation_name +
                           " residual values must be finite.");
        }
        if (!std::isfinite(observation.sigma_x) ||
            !std::isfinite(observation.sigma_y) ||
            !std::isfinite(observation.sigma_z) ||
            observation.sigma_x < 0.0 || observation.sigma_y < 0.0 ||
            observation.sigma_z < 0.0) {
            result.add(ValidationCode::invalid_survey_payload,
                       observation_name +
                           " sigma values must be finite and non-negative.");
        }
        if (observation.attributes.size() > kMaxSurveyAttributes) {
            result.add(ValidationCode::invalid_survey_payload,
                       observation_name +
                           " attribute count exceeds the supported limit.");
        }

        MetadataBlock attributes;
        attributes.entries = observation.attributes;
        result.merge(validate_metadata_block(attributes));
    }

    return result;
}

ValidationResult validate_grid_block(const GridBlock& block) {
    ValidationResult result;

    if (block.version_major != kGridBlockVersionMajor ||
        block.version_minor > kGridBlockVersionMinor) {
        result.add(ValidationCode::unsupported_version,
                   "Supported Grid block version is 1.0.");
    }

    if ((block.flags & ~kKnownGridFlags) != 0) {
        result.add(ValidationCode::unsupported_grid_flags,
                   "Unsupported Grid block flag bits are set.");
    }

    if (block.grids.size() > kMaxGridDefinitions) {
        result.add(ValidationCode::invalid_grid_payload,
                   "Grid count exceeds the supported limit.");
    }
    if (block.transformations.size() > kMaxTransformationDefinitions) {
        result.add(ValidationCode::invalid_grid_payload,
                   "Transformation count exceeds the supported limit.");
    }

    std::vector<std::uint64_t> grid_ids;
    grid_ids.reserve(block.grids.size());
    for (std::size_t i = 0; i < block.grids.size(); ++i) {
        const GridDefinition& grid = block.grids[i];
        const std::string grid_name = "Grid[" + std::to_string(i) + "]";

        if (std::find(grid_ids.begin(), grid_ids.end(), grid.grid_id) !=
            grid_ids.end()) {
            result.add(ValidationCode::invalid_grid_payload,
                       grid_name + " grid_id is duplicated.");
        } else {
            grid_ids.push_back(grid.grid_id);
        }

        if (grid.name.empty()) {
            result.add(ValidationCode::invalid_grid_payload,
                       grid_name + " name must be non-empty.");
        }
        const std::uint64_t string_sizes[] = {
            static_cast<std::uint64_t>(grid.name.size()),
            static_cast<std::uint64_t>(grid.source_crs.size()),
            static_cast<std::uint64_t>(grid.target_crs.size()),
            static_cast<std::uint64_t>(grid.unit_name.size())};
        if (std::any_of(std::begin(string_sizes),
                        std::end(string_sizes),
                        [](std::uint64_t size) {
                            return size > kMaxGridStringBytes;
                        })) {
            result.add(ValidationCode::invalid_grid_payload,
                       grid_name +
                           " strings exceed the supported size limit.");
        }

        if (!is_known_grid_type(grid_type_value(grid.grid_type))) {
            result.add(ValidationCode::invalid_grid_payload,
                       grid_name + " grid_type is unsupported.");
        }
        if (grid.spacing_x.denominator == 0 ||
            grid.spacing_y.denominator == 0) {
            result.add(ValidationCode::invalid_grid_payload,
                       grid_name +
                           " spacing denominators must be non-zero.");
        }
        if (grid.width == 0 || grid.height == 0) {
            result.add(ValidationCode::invalid_grid_payload,
                       grid_name + " width and height must be positive.");
        }
        if (grid.component_count == 0) {
            result.add(ValidationCode::invalid_grid_payload,
                       grid_name + " component_count must be positive.");
        }
        if (grid.metadata.size() > kMaxGridMetadataEntries) {
            result.add(ValidationCode::invalid_grid_payload,
                       grid_name +
                           " metadata entry count exceeds the supported "
                           "limit.");
        }
        if (grid.grid_type == GridType::GeoidHeightGrid) {
            const auto has_key = [&grid](const char* key) {
                return std::any_of(
                    grid.metadata.begin(),
                    grid.metadata.end(),
                    [key](const MetadataEntry& entry) {
                        return entry.key == key;
                    });
            };
            if (!has_key("geoid.name") && !has_key("grid.kind")) {
                result.add_warning(
                    ValidationCode::validation_warning,
                    grid_name +
                        " is a geoid grid without geoid.name/grid.kind "
                        "metadata.");
            }
        }

        MetadataBlock metadata;
        metadata.entries = grid.metadata;
        result.merge(validate_metadata_block(metadata));

        const std::uint64_t expected_count =
            grid_expected_value_count(grid);
        if (expected_count == std::numeric_limits<std::uint64_t>::max() ||
            expected_count > kMaxGridValues) {
            result.add(ValidationCode::invalid_grid_payload,
                       grid_name + " value count overflows or exceeds the "
                                   "supported limit.");
        } else if (static_cast<std::uint64_t>(grid.values.size()) !=
                   expected_count) {
            result.add(ValidationCode::invalid_grid_payload,
                       grid_name + " value count must equal width * height "
                                   "* component_count.");
        }

        if (!grid.no_data_present && !std::isfinite(grid.no_data_value)) {
            result.add(ValidationCode::invalid_grid_payload,
                       grid_name +
                           " no_data_value must be finite when no-data is "
                           "not present.");
        }
        for (const double value : grid.values) {
            if (!std::isfinite(value) &&
                !(grid.no_data_present &&
                  same_no_data(value, grid.no_data_value))) {
                result.add(ValidationCode::invalid_grid_payload,
                           grid_name +
                               " values must be finite unless they match "
                               "the no_data_value.");
                break;
            }
        }
    }

    std::vector<std::uint64_t> transformation_ids;
    transformation_ids.reserve(block.transformations.size());
    for (std::size_t i = 0; i < block.transformations.size(); ++i) {
        const TransformationDefinition& transformation =
            block.transformations[i];
        const std::string transformation_name =
            "Transformation[" + std::to_string(i) + "]";

        if (std::find(transformation_ids.begin(),
                      transformation_ids.end(),
                      transformation.id) != transformation_ids.end()) {
            result.add(ValidationCode::invalid_grid_payload,
                       transformation_name + " id is duplicated.");
        } else {
            transformation_ids.push_back(transformation.id);
        }

        const std::uint64_t string_sizes[] = {
            static_cast<std::uint64_t>(transformation.name.size()),
            static_cast<std::uint64_t>(transformation.source_crs.size()),
            static_cast<std::uint64_t>(transformation.target_crs.size()),
            static_cast<std::uint64_t>(transformation.method.size())};
        if (std::any_of(std::begin(string_sizes),
                        std::end(string_sizes),
                        [](std::uint64_t size) {
                            return size > kMaxGridStringBytes;
                        })) {
            result.add(ValidationCode::invalid_grid_payload,
                       transformation_name +
                           " strings exceed the supported size limit.");
        }
        if (transformation.grid_ids.size() > kMaxTransformationGridRefs) {
            result.add(ValidationCode::invalid_grid_payload,
                       transformation_name +
                           " grid reference count exceeds the supported "
                           "limit.");
        }
        for (const std::uint64_t grid_id : transformation.grid_ids) {
            if (std::find(grid_ids.begin(), grid_ids.end(), grid_id) ==
                grid_ids.end()) {
                result.add(ValidationCode::invalid_grid_payload,
                           transformation_name +
                               " references a missing Grid id.");
            }
        }
        if (transformation.parameters.size() > kMaxGridMetadataEntries) {
            result.add(ValidationCode::invalid_grid_payload,
                       transformation_name +
                           " parameter count exceeds the supported limit.");
        }

        MetadataBlock parameters;
        parameters.entries = transformation.parameters;
        result.merge(validate_metadata_block(parameters));
    }

    return result;
}

ValidationResult validate_lod_summary_block(
    const LodSummaryBlock& block,
    const RootDirectory* root_directory,
    const std::map<std::array<std::uint8_t, 16>, std::uint64_t>*
        point_counts_by_uuid) {
    ValidationResult result;

    if (block.version_major != kLodSummaryVersionMajor ||
        block.version_minor > kLodSummaryVersionMinor) {
        result.add(ValidationCode::unsupported_version,
                   "Supported LodSummary block version is 1.0.");
    }
    if ((block.flags & ~kKnownLodSummaryFlags) != 0) {
        result.add(ValidationCode::unsupported_lod_flags,
                   "Unsupported LodSummary block flag bits are set.");
    }
    if (block.summaries.size() > kMaxLodSummaries) {
        result.add(ValidationCode::invalid_lod_payload,
                   "LodSummary count exceeds the supported limit.");
    }

    std::vector<std::pair<std::array<std::uint8_t, 16>, std::uint32_t>>
        tile_levels;
    tile_levels.reserve(block.summaries.size());
    for (std::size_t i = 0; i < block.summaries.size(); ++i) {
        const LodSummary& summary = block.summaries[i];
        const std::string name = "LodSummary[" + std::to_string(i) + "]";

        if (uuid_is_zero(summary.point_tile_uuid)) {
            result.add(ValidationCode::invalid_lod_payload,
                       name + " PointTile UUID must be nonzero.");
        }
        if (summary.lod_level == 0) {
            result.add(ValidationCode::invalid_lod_payload,
                       name + " must not store LOD 0; full resolution is "
                              "the PointTile payload.");
        }
        if (summary.sample_point_count !=
            static_cast<std::uint64_t>(summary.sample_indices.size())) {
            result.add(ValidationCode::invalid_lod_payload,
                       name + " sample_point_count must match the number "
                              "of serialized indices.");
        }
        if (summary.sample_indices.size() > kMaxLodSampleIndices) {
            result.add(ValidationCode::invalid_lod_payload,
                       name + " sample index count exceeds the supported "
                              "limit.");
        }
        if (summary.represented_point_count == 0 &&
            !summary.sample_indices.empty()) {
            result.add(ValidationCode::invalid_lod_payload,
                       name + " cannot sample an empty represented tile.");
        }
        if (summary.sample_indices.empty() &&
            summary.represented_point_count != 0) {
            result.add(ValidationCode::invalid_lod_payload,
                       name + " must contain at least one index for a "
                              "non-empty represented tile.");
        }

        const auto key =
            std::make_pair(summary.point_tile_uuid, summary.lod_level);
        if (std::find(tile_levels.begin(), tile_levels.end(), key) !=
            tile_levels.end()) {
            result.add(ValidationCode::invalid_lod_payload,
                       name + " duplicates a LOD level for the same tile.");
        } else {
            tile_levels.push_back(key);
        }

        if (root_directory != nullptr &&
            !descriptor_uuid_exists(*root_directory,
                                    BlockType::PointTile,
                                    summary.point_tile_uuid)) {
            result.add(ValidationCode::invalid_lod_payload,
                       name + " references a missing PointTile UUID.");
        }

        if (point_counts_by_uuid != nullptr) {
            const auto point_count_found =
                point_counts_by_uuid->find(summary.point_tile_uuid);
            if (point_count_found != point_counts_by_uuid->end()) {
                const std::uint64_t point_count = point_count_found->second;
                if (summary.represented_point_count != point_count) {
                    result.add(ValidationCode::invalid_lod_payload,
                               name + " represented_point_count must match "
                                      "the referenced PointTile point_count.");
                }
                for (const std::uint32_t index : summary.sample_indices) {
                    if (static_cast<std::uint64_t>(index) >= point_count) {
                        result.add(ValidationCode::invalid_lod_payload,
                                   name + " sample index is outside the "
                                          "referenced PointTile point_count.");
                        break;
                    }
                }
            }
        }

        if (!std::is_sorted(summary.sample_indices.begin(),
                            summary.sample_indices.end())) {
            result.add(ValidationCode::invalid_lod_payload,
                       name + " sample indices must be sorted.");
        }
        if (std::adjacent_find(summary.sample_indices.begin(),
                               summary.sample_indices.end()) !=
            summary.sample_indices.end()) {
            result.add(ValidationCode::invalid_lod_payload,
                       name + " sample indices must be unique.");
        }
    }

    return result;
}

ValidationResult validate_transform_block(const TransformBlock& block) {
    ValidationResult result;

    if (block.version_major != kTransformBlockVersionMajor ||
        block.version_minor > kTransformBlockVersionMinor) {
        result.add(ValidationCode::unsupported_version,
                   "Supported Transform block version is 1.0.");
    }

    if ((block.flags & ~kKnownTransformFlags) != 0) {
        result.add(ValidationCode::unsupported_transform_flags,
                   "Unsupported Transform block flag bits are set.");
    }

    if (block.transforms.size() > kMaxTransformRecords) {
        result.add(ValidationCode::invalid_transform_payload,
                   "Transform count exceeds the supported limit.");
    }

    std::vector<std::uint64_t> ids;
    ids.reserve(block.transforms.size());
    for (std::size_t i = 0; i < block.transforms.size(); ++i) {
        const TransformRecord& record = block.transforms[i];
        const std::string name =
            "TransformRecord[" + std::to_string(i) + "]";

        if (record.transform_id == 0) {
            result.add(ValidationCode::invalid_transform_payload,
                       name + " transform_id must be nonzero.");
        } else if (std::find(ids.begin(), ids.end(), record.transform_id) !=
                   ids.end()) {
            result.add(ValidationCode::invalid_transform_payload,
                       name + " transform_id is duplicated.");
        } else {
            ids.push_back(record.transform_id);
        }

        if (record.name.empty()) {
            result.add(ValidationCode::invalid_transform_payload,
                       name + " name must be non-empty.");
        }
        const std::uint64_t string_sizes[] = {
            static_cast<std::uint64_t>(record.name.size()),
            static_cast<std::uint64_t>(record.source_crs.size()),
            static_cast<std::uint64_t>(record.target_crs.size())};
        if (std::any_of(std::begin(string_sizes),
                        std::end(string_sizes),
                        [](std::uint64_t size) {
                            return size > kMaxTransformStringBytes;
                        })) {
            result.add(ValidationCode::invalid_transform_payload,
                       name + " strings exceed the supported size limit.");
        }

        if (!is_known_transform_type(transform_type_value(record.type))) {
            result.add(ValidationCode::invalid_transform_payload,
                       name + " transform type is unsupported.");
        }

        const auto require_finite =
            [&result, &name](double value, const char* field) {
            if (!std::isfinite(value)) {
                result.add(ValidationCode::invalid_transform_payload,
                           name + " " + field + " must be finite.");
            }
        };
        const auto require_quaternion =
            [&result, &name](const std::array<double, 4>& value,
                             const char* field) {
            if (!quaternion_is_finite_and_nonzero(value)) {
                result.add(
                    ValidationCode::invalid_transform_payload,
                    name + " " + field +
                        " quaternion values must be finite and non-zero.");
            }
        };

        switch (record.type) {
        case TransformType::Matrix4x4:
            for (const double value : record.matrix4x4) {
                require_finite(value, "matrix4x4");
            }
            break;
        case TransformType::QuaternionTranslation:
            require_quaternion({record.quaternion_translation.qx,
                                record.quaternion_translation.qy,
                                record.quaternion_translation.qz,
                                record.quaternion_translation.qw},
                               "QuaternionTranslation");
            require_finite(record.quaternion_translation.tx, "tx");
            require_finite(record.quaternion_translation.ty, "ty");
            require_finite(record.quaternion_translation.tz, "tz");
            break;
        case TransformType::Helmert7Parameter:
            require_finite(record.helmert7.tx, "tx");
            require_finite(record.helmert7.ty, "ty");
            require_finite(record.helmert7.tz, "tz");
            require_finite(record.helmert7.rx, "rx");
            require_finite(record.helmert7.ry, "ry");
            require_finite(record.helmert7.rz, "rz");
            require_finite(record.helmert7.scale_ppm, "scale_ppm");
            break;
        case TransformType::LocalEngineeringTransform:
            require_quaternion(
                record.local_engineering.rotation_quaternion,
                "LocalEngineeringTransform");
            require_finite(record.local_engineering.scale, "scale");
            if (record.local_engineering.scale == 0.0) {
                result.add(ValidationCode::invalid_transform_payload,
                           name + " scale must be nonzero.");
            }
            break;
        case TransformType::StationPose:
            require_quaternion(
                record.station_pose.orientation_quaternion,
                "StationPose");
            break;
        case TransformType::SensorPose:
            require_quaternion(record.sensor_pose.orientation_quaternion,
                               "SensorPose");
            break;
        }

        if (record.metadata.size() > kMaxTransformMetadataEntries) {
            result.add(ValidationCode::invalid_transform_payload,
                       name + " metadata entry count exceeds the supported "
                              "limit.");
        }
        MetadataBlock metadata;
        metadata.entries = record.metadata;
        result.merge(validate_metadata_block(metadata));
    }

    for (const TransformRecord& record : block.transforms) {
        if (!record.parent_transform_id) {
            continue;
        }
        if (*record.parent_transform_id == record.transform_id) {
            result.add(ValidationCode::invalid_transform_payload,
                       "TransformRecord \"" + record.name +
                           "\" references itself as parent.");
        } else if (std::find(ids.begin(),
                             ids.end(),
                             *record.parent_transform_id) == ids.end()) {
            result.add(ValidationCode::invalid_transform_payload,
                       "TransformRecord \"" + record.name +
                           "\" references a missing parent_transform_id.");
        }
    }

    return result;
}

ValidationResult validate_integrity_block(
    const IntegrityBlock& block,
    const RootDirectory* root_directory,
    const std::map<std::array<std::uint8_t, 16>,
                   std::vector<std::uint8_t>>* payloads_by_uuid) {
    ValidationResult result;

    if (block.version_major != kIntegrityBlockVersionMajor ||
        block.version_minor > kIntegrityBlockVersionMinor) {
        result.add(ValidationCode::unsupported_version,
                   "Supported Integrity block version is 1.0.");
    }
    if ((block.flags & ~kKnownIntegrityFlags) != 0) {
        result.add(ValidationCode::unsupported_integrity_flags,
                   "Unsupported Integrity block flag bits are set.");
    }
    if (block.entries.size() > kMaxIntegrityEntries) {
        result.add(ValidationCode::invalid_integrity_payload,
                   "Integrity entry count exceeds the supported limit.");
    }

    std::vector<std::array<std::uint8_t, 16>> uuids;
    uuids.reserve(block.entries.size());
    for (std::size_t i = 0; i < block.entries.size(); ++i) {
        const IntegrityEntry& entry = block.entries[i];
        const std::string name =
            "IntegrityEntry[" + std::to_string(i) + "]";

        if (uuid_is_zero(entry.block_uuid)) {
            result.add(ValidationCode::invalid_integrity_payload,
                       name + " block_uuid must be nonzero.");
        } else if (std::find(uuids.begin(), uuids.end(), entry.block_uuid) !=
                   uuids.end()) {
            result.add(ValidationCode::invalid_integrity_payload,
                       name + " duplicates a block UUID.");
        } else {
            uuids.push_back(entry.block_uuid);
        }

        if (!is_known_integrity_algorithm(
                integrity_algorithm_value(entry.algorithm))) {
            result.add(ValidationCode::unsupported_integrity_algorithm,
                       name + " algorithm is unsupported.");
        }
        if ((entry.flags & ~kKnownIntegrityEntryFlags) != 0) {
            result.add(ValidationCode::unsupported_integrity_flags,
                       name + " flags contain unsupported bits.");
        }
        if (entry.algorithm == IntegrityAlgorithm::None &&
            entry.checksum != 0) {
            result.add(ValidationCode::invalid_integrity_payload,
                       name + " None algorithm must use checksum 0.");
        }

        if (root_directory != nullptr && !uuid_is_zero(entry.block_uuid)) {
            const auto found = std::find_if(
                root_directory->descriptors.begin(),
                root_directory->descriptors.end(),
                [&entry](const BlockDescriptor& descriptor) {
                    return uuid_equal(entry.block_uuid, descriptor.uuid);
                });
            if (found == root_directory->descriptors.end()) {
                result.add(ValidationCode::invalid_integrity_payload,
                           name +
                               " references a block UUID missing from the "
                               "RootDirectory.");
            } else {
                if (found->payload_offset != entry.payload_offset ||
                    found->payload_size != entry.payload_size) {
                    result.add(
                        ValidationCode::invalid_integrity_payload,
                        name +
                            " offset/size do not match the referenced block "
                            "descriptor.");
                }
            }
        }

        if (payloads_by_uuid != nullptr &&
            entry.algorithm == IntegrityAlgorithm::CRC32) {
            const auto found = payloads_by_uuid->find(entry.block_uuid);
            if (found == payloads_by_uuid->end()) {
                result.add(ValidationCode::invalid_integrity_payload,
                           name + " payload bytes were not provided for "
                                  "checksum validation.");
            } else if (found->second.size() != entry.payload_size) {
                result.add(ValidationCode::invalid_integrity_payload,
                           name +
                               " payload byte count does not match "
                               "payload_size.");
            } else {
                const std::uint32_t checksum = crc32_bytes(found->second);
                if (checksum != entry.checksum) {
                    result.add(ValidationCode::checksum_mismatch,
                               name + " CRC32 checksum mismatch.");
                }
            }
        }
    }

    return result;
}

ValidationResult validate_geodetic_metadata_block(
    const GeodeticMetadataBlock& block) {
    ValidationResult result;

    if (block.version_major != kGeodeticMetadataBlockVersionMajor ||
        block.version_minor > kGeodeticMetadataBlockVersionMinor) {
        result.add(ValidationCode::unsupported_version,
                   "Supported GeodeticMetadata block version is 1.0.");
    }
    if ((block.flags & ~kKnownGeodeticMetadataFlags) != 0) {
        result.add(ValidationCode::unsupported_geodetic_metadata_flags,
                   "Unsupported GeodeticMetadata block flag bits are set.");
    }
    if (block.records.size() > kMaxGeodeticMetadataRecords) {
        result.add(ValidationCode::invalid_geodetic_metadata_payload,
                   "GeodeticMetadata record count exceeds the supported "
                   "limit.");
    }

    std::vector<std::uint64_t> ids;
    ids.reserve(block.records.size());
    for (std::size_t i = 0; i < block.records.size(); ++i) {
        const GeodeticMetadataRecord& record = block.records[i];
        const std::string name =
            "GeodeticMetadataRecord[" + std::to_string(i) + "]";

        if (record.record_id == 0) {
            result.add(ValidationCode::invalid_geodetic_metadata_payload,
                       name + " record_id must be nonzero.");
        } else if (std::find(ids.begin(), ids.end(), record.record_id) !=
                   ids.end()) {
            result.add(ValidationCode::invalid_geodetic_metadata_payload,
                       name + " duplicates a record_id.");
        } else {
            ids.push_back(record.record_id);
        }

        if (!is_known_geodetic_metadata_scope(
                geodetic_metadata_scope_value(record.scope))) {
            result.add(ValidationCode::invalid_geodetic_metadata_payload,
                       name + " scope is unsupported.");
        }
        if (record.name.empty()) {
            result.add(ValidationCode::invalid_geodetic_metadata_payload,
                       name + " name must be non-empty.");
        }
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
            if (value->size() > kMaxGeodeticMetadataStringBytes) {
                result.add(ValidationCode::invalid_geodetic_metadata_payload,
                           name + " contains an oversized string.");
            }
        }
        if (record.coordinate_epoch &&
            !std::isfinite(*record.coordinate_epoch)) {
            result.add(ValidationCode::invalid_geodetic_metadata_payload,
                       name + " coordinate_epoch must be finite.");
        }
        if (record.vertical_deflection_present &&
            (!std::isfinite(record.deflection_xi_arcsec) ||
             !std::isfinite(record.deflection_eta_arcsec))) {
            result.add(ValidationCode::invalid_geodetic_metadata_payload,
                       name + " vertical deflection values must be finite.");
        }
        if (record.metadata.size() > kMaxGeodeticMetadataEntries) {
            result.add(ValidationCode::invalid_geodetic_metadata_payload,
                       name + " metadata entry count exceeds the supported "
                              "limit.");
        }
        MetadataBlock metadata;
        metadata.entries = record.metadata;
        result.merge(validate_metadata_block(metadata));
    }

    return result;
}

ValidationResult validate_quality_block(
    const QualityBlock& block,
    const RootDirectory* root_directory) {
    ValidationResult result;

    if (block.version_major != kQualityBlockVersionMajor ||
        block.version_minor > kQualityBlockVersionMinor) {
        result.add(ValidationCode::unsupported_version,
                   "Supported Quality block version is 1.0.");
    }
    if ((block.flags & ~kKnownQualityFlags) != 0) {
        result.add(ValidationCode::unsupported_quality_flags,
                   "Unsupported Quality block flag bits are set.");
    }
    if (block.records.size() > kMaxQualityRecords) {
        result.add(ValidationCode::invalid_quality_payload,
                   "Quality record count exceeds the supported limit.");
    }

    std::vector<std::string> record_keys;
    record_keys.reserve(block.records.size());
    for (std::size_t i = 0; i < block.records.size(); ++i) {
        const QualityRecord& record = block.records[i];
        const std::string name =
            "QualityRecord[" + std::to_string(i) + "]";

        if (!is_known_quality_target_kind(
                quality_target_kind_value(record.target_kind))) {
            result.add(ValidationCode::invalid_quality_payload,
                       name + " target_kind is unsupported.");
        }
        if (!is_known_covariance_type(
                covariance_type_value(record.covariance_type))) {
            result.add(ValidationCode::invalid_quality_payload,
                       name + " covariance_type is unsupported.");
        }
        const std::uint64_t expected_count =
            covariance_value_count(record.covariance_type);
        if (record.values.size() != expected_count) {
            result.add(ValidationCode::invalid_quality_payload,
                       name + " covariance value count does not match the "
                              "covariance type.");
        }
        for (const double value : record.values) {
            if (!std::isfinite(value)) {
                result.add(ValidationCode::invalid_quality_payload,
                           name + " covariance values must be finite.");
                break;
            }
        }
        const bool diagonal_negative =
            (record.covariance_type == CovarianceType::Scalar &&
             !record.values.empty() && record.values[0] < 0.0) ||
            (record.covariance_type == CovarianceType::Diagonal3 &&
             std::any_of(record.values.begin(), record.values.end(),
                         [](double value) { return value < 0.0; })) ||
            (record.covariance_type == CovarianceType::Matrix3x3 &&
             record.values.size() == 9 &&
             (record.values[0] < 0.0 || record.values[4] < 0.0 ||
              record.values[8] < 0.0)) ||
            (record.covariance_type == CovarianceType::Matrix6x6 &&
             record.values.size() == 36 &&
             (record.values[0] < 0.0 || record.values[7] < 0.0 ||
              record.values[14] < 0.0 || record.values[21] < 0.0 ||
              record.values[28] < 0.0 || record.values[35] < 0.0));
        if (diagonal_negative) {
            result.add(ValidationCode::invalid_quality_payload,
                       name + " covariance diagonal values must be "
                              "non-negative.");
        }
        if (record.unit.size() > kMaxQualityStringBytes) {
            result.add(ValidationCode::invalid_quality_payload,
                       name + " unit string exceeds the supported size "
                              "limit.");
        }
        if (record.confidence_level &&
            (!std::isfinite(*record.confidence_level) ||
             *record.confidence_level <= 0.0)) {
            result.add(ValidationCode::invalid_quality_payload,
                       name + " confidence_level must be finite and "
                              "positive.");
        }
        if (root_directory != nullptr &&
            record.target_kind == QualityTargetKind::PointTile &&
            !uuid_is_zero(record.target_uuid) &&
            !descriptor_uuid_exists(*root_directory, BlockType::PointTile,
                                    record.target_uuid)) {
            result.add(ValidationCode::invalid_quality_payload,
                       name + " target PointTile UUID does not exist in the "
                              "RootDirectory.");
        }
        if (record.metadata.size() > kMaxQualityMetadataEntries) {
            result.add(ValidationCode::invalid_quality_payload,
                       name + " metadata entry count exceeds the supported "
                              "limit.");
        }
        MetadataBlock metadata;
        metadata.entries = record.metadata;
        result.merge(validate_metadata_block(metadata));

        const std::string duplicate_key =
            std::to_string(quality_target_kind_value(record.target_kind)) +
            ":" + std::to_string(record.target_id) + ":" +
            std::to_string(covariance_type_value(record.covariance_type));
        if (std::find(record_keys.begin(), record_keys.end(),
                      duplicate_key) != record_keys.end()) {
            result.add_warning(ValidationCode::validation_warning,
                               name + " duplicates an existing target/type "
                                      "quality record.");
        } else {
            record_keys.push_back(duplicate_key);
        }
    }

    return result;
}

ValidationResult validate_sensor_observation_block(
    const SensorObservationBlock& block,
    const RootDirectory* root_directory) {
    ValidationResult result;

    if (block.version_major != kSensorObservationBlockVersionMajor ||
        block.version_minor > kSensorObservationBlockVersionMinor) {
        result.add(ValidationCode::unsupported_version,
                   "Supported SensorObservation block version is 1.0.");
    }
    if ((block.flags & ~kKnownSensorObservationFlags) != 0) {
        result.add(ValidationCode::unsupported_sensor_observation_flags,
                   "Unsupported SensorObservation block flag bits are set.");
    }
    if (block.sensor_id == 0) {
        result.add(ValidationCode::invalid_sensor_observation_payload,
                   "SensorObservation sensor_id must be nonzero.");
    }
    if (!is_known_sensor_representation(
            sensor_representation_value(block.representation))) {
        result.add(ValidationCode::invalid_sensor_observation_payload,
                   "SensorObservation representation is unsupported.");
    }
    if (block.streams.size() > kMaxSensorObservationStreams) {
        result.add(ValidationCode::invalid_sensor_observation_payload,
                   "SensorObservation stream count exceeds the supported "
                   "limit.");
    }
    if (block.linked_point_tile_uuid && root_directory != nullptr &&
        !descriptor_uuid_exists(*root_directory, BlockType::PointTile,
                                *block.linked_point_tile_uuid)) {
        result.add(ValidationCode::invalid_sensor_observation_payload,
                   "SensorObservation linked PointTile UUID does not exist "
                   "in the RootDirectory.");
    }

    bool has_horizontal_angle = false;
    bool has_vertical_angle = false;
    bool has_slope_distance = false;
    bool has_corrected_distance = false;
    for (std::size_t i = 0; i < block.streams.size(); ++i) {
        const SensorObservationStream& stream = block.streams[i];
        const std::string name =
            "SensorObservationStream[" + std::to_string(i) + "]";

        if (!is_known_sensor_stream_kind(
                sensor_stream_kind_value(stream.kind))) {
            result.add(ValidationCode::invalid_sensor_observation_payload,
                       name + " kind is unsupported.");
        }
        if (!is_known_sensor_stream_type(
                sensor_stream_type_value(stream.type))) {
            result.add(ValidationCode::invalid_sensor_observation_payload,
                       name + " type is unsupported.");
        }
        if (stream.scale.denominator == 0) {
            result.add(ValidationCode::invalid_sensor_observation_payload,
                       name + " scale denominator must be nonzero.");
        }
        if (!std::isfinite(stream.offset)) {
            result.add(ValidationCode::invalid_sensor_observation_payload,
                       name + " offset must be finite.");
        }
        if ((stream.compression.flags & ~kKnownCompressionDescriptorFlags) !=
            0) {
            result.add(ValidationCode::invalid_compression_payload,
                       name + " compression flags must be zero.");
        }
        if (!is_codec_supported(stream.compression.codec)) {
            result.add(ValidationCode::unsupported_compression_codec,
                       name + " compression codec " +
                           codec_name(stream.compression.codec) +
                           " is not supported by this build.");
        }

        const std::uint64_t expected_size =
            sensor_observation_stream_uncompressed_size(block, stream);
        if (expected_size == std::numeric_limits<std::uint64_t>::max() ||
            expected_size > kMaxSensorObservationBytes) {
            result.add(ValidationCode::invalid_sensor_observation_payload,
                       name + " stream byte size exceeds the supported "
                              "limit.");
        } else if (stream.data.size() != expected_size) {
            result.add(ValidationCode::invalid_sensor_observation_payload,
                       name + " data byte count does not match "
                              "observation_count.");
        }
        if (stream.compression.uncompressed_size != 0 &&
            stream.compression.uncompressed_size !=
                static_cast<std::uint64_t>(stream.data.size())) {
            result.add(ValidationCode::invalid_compression_payload,
                       name + " compression uncompressed_size does not match "
                              "stream data.");
        }

        has_horizontal_angle =
            has_horizontal_angle ||
            stream.kind == SensorStreamKind::HorizontalAngle;
        has_vertical_angle =
            has_vertical_angle ||
            stream.kind == SensorStreamKind::VerticalAngle;
        has_slope_distance =
            has_slope_distance ||
            stream.kind == SensorStreamKind::SlopeDistance;
        has_corrected_distance =
            has_corrected_distance ||
            stream.kind == SensorStreamKind::CorrectedDistance;

        if ((stream.kind == SensorStreamKind::SlopeDistance ||
             stream.kind == SensorStreamKind::CorrectedDistance ||
             stream.kind == SensorStreamKind::RawDistance) &&
            stream.type == SensorStreamType::Float64 &&
            stream.data.size() % sizeof(double) == 0) {
            for (std::size_t offset = 0; offset < stream.data.size();
                 offset += sizeof(double)) {
                double value = 0.0;
                std::memcpy(&value, stream.data.data() + offset,
                            sizeof(double));
                if (!std::isfinite(value) || value < 0.0) {
                    result.add(ValidationCode::invalid_sensor_observation_payload,
                               name + " distance values must be finite and "
                                      "non-negative.");
                    break;
                }
            }
        }
    }

    if (block.representation == SensorRepresentation::Spherical &&
        (!has_horizontal_angle || !has_vertical_angle ||
         (!has_slope_distance && !has_corrected_distance))) {
        result.add(ValidationCode::invalid_sensor_observation_payload,
                   "Spherical SensorObservation blocks require horizontal "
                   "angle, vertical angle, and slope or corrected distance "
                   "streams.");
    }

    if (!block.streams.empty()) {
        result.add_info(ValidationCode::validation_info,
                        "Sensor-native observation streams are present.");
    }
    return result;
}

ValidationResult validate_attribute_schema(const AttributeSchema& schema) {
    ValidationResult result;

    if (schema.version_major != kAttributeSchemaVersionMajor ||
        schema.version_minor > kAttributeSchemaVersionMinor) {
        result.add(ValidationCode::unsupported_version,
                   "Supported AttributeSchema version is 1.0.");
    }

    if (schema.attributes.size() > kMaxAttributeDescriptors) {
        result.add(ValidationCode::invalid_attribute_schema,
                   "AttributeSchema descriptor count exceeds the supported "
                   "limit.");
    }

    std::vector<std::string> names;
    names.reserve(schema.attributes.size());
    for (const AttributeDescriptor& descriptor : schema.attributes) {
        if (descriptor.name.empty()) {
            result.add(ValidationCode::invalid_attribute_descriptor,
                       "Attribute names must be non-empty.");
        } else if (std::find(names.begin(), names.end(), descriptor.name) !=
                   names.end()) {
            result.add(ValidationCode::invalid_attribute_descriptor,
                       "Attribute name \"" + descriptor.name +
                           "\" is duplicated.");
        } else {
            names.push_back(descriptor.name);
        }

        if (!is_known_attribute_type(attribute_type_value(descriptor.type))) {
            result.add(ValidationCode::invalid_attribute_descriptor,
                       "Attribute \"" + descriptor.name +
                           "\" has an unknown type.");
        }
        if (descriptor.component_count == 0) {
            result.add(ValidationCode::invalid_attribute_descriptor,
                       "Attribute \"" + descriptor.name +
                           "\" component_count must be greater than zero.");
        }
        if ((descriptor.flags & ~kKnownAttributeFlags) != 0) {
            result.add(ValidationCode::unsupported_attribute_flags,
                       "Attribute \"" + descriptor.name +
                           "\" has unsupported flag bits set.");
        }
        if (descriptor.scale.denominator == 0) {
            result.add(ValidationCode::invalid_attribute_descriptor,
                       "Attribute \"" + descriptor.name +
                           "\" scale denominator must be nonzero.");
        }
        if (descriptor.name.size() > kMaxAttributeStringBytes ||
            descriptor.unit.size() > kMaxAttributeStringBytes) {
            result.add(ValidationCode::invalid_attribute_descriptor,
                       "Attribute \"" + descriptor.name +
                           "\" strings exceed the supported size limit.");
        }
    }

    return result;
}

ValidationResult validate_point_tile(const PointTile& tile) {
    ValidationResult result;

    if (tile.version_major != kPointTileVersionMajor ||
        tile.version_minor > kPointTileVersionMinor) {
        result.add(ValidationCode::unsupported_version,
                   "Supported PointTile versions are 1.0 and 1.1.");
    }

    if ((tile.flags & ~kKnownPointTileFlags) != 0) {
        result.add(ValidationCode::unsupported_point_tile_flags,
                   "Unsupported PointTile flag bits are set.");
    }

    if (!is_known_position_delta_type(
            position_delta_type_value(tile.position_delta_type))) {
        result.add(ValidationCode::invalid_point_tile_payload,
                   "PointTile position_delta_type is unsupported.");
    }

    result.merge(validate_attribute_schema(tile.schema));

    const std::uint32_t expected_stream_count = point_tile_stream_count(tile);
    if (tile.declared_stream_count != 0 &&
        tile.declared_stream_count != expected_stream_count) {
        result.add(ValidationCode::invalid_point_tile_payload,
                   "PointTile stream_count does not match its schema.");
    }

    const std::uint64_t point_count = tile.point_count;
    const auto vector_size =
        [](const auto& values) -> std::uint64_t {
        return static_cast<std::uint64_t>(values.size());
    };

    if (tile.position_delta_type == PositionDeltaType::Int32) {
        if (vector_size(tile.positions.x_i32) != point_count ||
            vector_size(tile.positions.y_i32) != point_count ||
            vector_size(tile.positions.z_i32) != point_count) {
            result.add(ValidationCode::invalid_point_tile_payload,
                       "PointTile int32 position streams must match "
                       "point_count.");
        }
        if (!tile.positions.x_i64.empty() || !tile.positions.y_i64.empty() ||
            !tile.positions.z_i64.empty()) {
            result.add(ValidationCode::invalid_point_tile_payload,
                       "PointTile int64 position streams must be empty when "
                       "position_delta_type is Int32.");
        }
    } else if (tile.position_delta_type == PositionDeltaType::Int64) {
        if (vector_size(tile.positions.x_i64) != point_count ||
            vector_size(tile.positions.y_i64) != point_count ||
            vector_size(tile.positions.z_i64) != point_count) {
            result.add(ValidationCode::invalid_point_tile_payload,
                       "PointTile int64 position streams must match "
                       "point_count.");
        }
        if (!tile.positions.x_i32.empty() || !tile.positions.y_i32.empty() ||
            !tile.positions.z_i32.empty()) {
            result.add(ValidationCode::invalid_point_tile_payload,
                       "PointTile int32 position streams must be empty when "
                       "position_delta_type is Int64.");
        }
    }

    std::vector<std::string> stream_keys;
    stream_keys.reserve(tile.attribute_streams.size());
    for (const AttributeValueStream& stream : tile.attribute_streams) {
        const AttributeDescriptor* descriptor =
            tile.schema.find(stream.attribute_name);
        if (descriptor == nullptr) {
            result.add(ValidationCode::invalid_point_tile_payload,
                       "PointTile has a stream for unknown attribute \"" +
                           stream.attribute_name + "\".");
            continue;
        }
        if (stream.component_index >= descriptor->component_count) {
            result.add(ValidationCode::invalid_point_tile_payload,
                       "PointTile stream component_index exceeds attribute "
                       "component_count for \"" +
                           stream.attribute_name + "\".");
        }
        if (stream.type != descriptor->type) {
            result.add(ValidationCode::invalid_point_tile_payload,
                       "PointTile stream type does not match schema for \"" +
                           stream.attribute_name + "\".");
        }

        const std::string stream_key =
            stream.attribute_name + "#" +
            std::to_string(stream.component_index);
        if (std::find(stream_keys.begin(), stream_keys.end(), stream_key) !=
            stream_keys.end()) {
            result.add(ValidationCode::invalid_point_tile_payload,
                       "PointTile has duplicate streams for \"" +
                           stream.attribute_name + "\".");
        } else {
            stream_keys.push_back(stream_key);
        }

        if (!has_only_active_value_vector(stream)) {
            result.add(ValidationCode::invalid_point_tile_payload,
                       "PointTile stream \"" + stream.attribute_name +
                           "\" stores values in the wrong typed vector.");
        }
        if (value_count_for_stream(stream) != point_count) {
            result.add(ValidationCode::invalid_point_tile_payload,
                       "PointTile stream \"" + stream.attribute_name +
                           "\" value count must match point_count.");
        }
        if (!values_fit_attribute_type(stream)) {
            result.add(ValidationCode::invalid_point_tile_payload,
                       "PointTile stream \"" + stream.attribute_name +
                           "\" contains values outside its attribute type.");
        }
    }

    for (const AttributeDescriptor& descriptor : tile.schema.attributes) {
        for (std::uint16_t component = 0;
             component < descriptor.component_count;
             ++component) {
            const std::string stream_key =
                descriptor.name + "#" + std::to_string(component);
            if (std::find(stream_keys.begin(), stream_keys.end(),
                          stream_key) == stream_keys.end()) {
                result.add(ValidationCode::invalid_point_tile_payload,
                           "PointTile is missing stream " + stream_key + ".");
            }
        }
    }

    if (!tile.stream_compression.empty()) {
        const std::uint32_t expected_count = point_tile_stream_count(tile);
        if (tile.stream_compression.size() != expected_count) {
            result.add(ValidationCode::invalid_compression_payload,
                       "PointTile stream_compression size must match "
                       "stream_count.");
        } else {
            std::vector<std::uint64_t> expected_sizes;
            std::vector<bool> one_byte_attribute;
            expected_sizes.reserve(expected_count);
            one_byte_attribute.reserve(expected_count);

            const std::uint64_t position_element_size =
                tile.position_delta_type == PositionDeltaType::Int64 ? 8U : 4U;
            std::uint64_t position_size = 0;
            if (!stream_byte_size(point_count,
                                  position_element_size,
                                  position_size)) {
                result.add(ValidationCode::invalid_point_tile_payload,
                           "PointTile position stream size overflows uint64.");
            }
            for (int i = 0; i < 3; ++i) {
                expected_sizes.push_back(position_size);
                one_byte_attribute.push_back(false);
            }

            for (const AttributeDescriptor& descriptor :
                 tile.schema.attributes) {
                std::uint64_t attribute_size = 0;
                if (!stream_byte_size(
                        point_count,
                        attribute_type_size(descriptor.type),
                        attribute_size)) {
                    result.add(ValidationCode::invalid_point_tile_payload,
                               "PointTile attribute stream size overflows "
                               "uint64.");
                }
                for (std::uint16_t component = 0;
                     component < descriptor.component_count;
                     ++component) {
                    expected_sizes.push_back(attribute_size);
                    one_byte_attribute.push_back(
                        attribute_type_size(descriptor.type) == 1U);
                }
            }

            for (std::size_t i = 0; i < tile.stream_compression.size(); ++i) {
                const CompressionDescriptor& descriptor =
                    tile.stream_compression[i];
                if (descriptor.flags != 0) {
                    result.add(ValidationCode::invalid_compression_payload,
                               "CompressionDescriptor flags must be zero.");
                }
                if (!is_codec_supported(descriptor.codec)) {
                    result.add(ValidationCode::unsupported_compression_codec,
                               "Unsupported compression codec " +
                                   codec_name(descriptor.codec) + ".");
                }
                if (descriptor.codec == CompressionCodec::RleUInt8 &&
                    !one_byte_attribute[i]) {
                    result.add(ValidationCode::unsupported_compression_codec,
                               "RleUInt8 compression is supported only for "
                               "one-byte attribute streams.");
                }

                const bool materialized =
                    descriptor.uncompressed_size != 0 ||
                    descriptor.compressed_size != 0;
                if (materialized &&
                    descriptor.uncompressed_size != expected_sizes[i]) {
                    result.add(ValidationCode::invalid_compression_payload,
                               "CompressionDescriptor uncompressed_size does "
                               "not match stream size.");
                }
                if (materialized &&
                    descriptor.codec == CompressionCodec::None &&
                    descriptor.compressed_size !=
                        descriptor.uncompressed_size) {
                    result.add(ValidationCode::invalid_compression_payload,
                               "None compression must use equal compressed "
                               "and uncompressed sizes.");
                }
            }
        }
    }

    return result;
}

ValidationResult validate_spatial_index(
    const SpatialIndex& index,
    const RootDirectory* root_directory,
    std::uint64_t actual_file_size) {
    ValidationResult result;

    if (index.version_major != kSpatialIndexVersionMajor ||
        index.version_minor > kSpatialIndexVersionMinor) {
        result.add(ValidationCode::unsupported_version,
                   "Supported SpatialIndex version is 1.0.");
    }

    if ((index.flags & ~kKnownSpatialIndexFlags) != 0) {
        result.add(ValidationCode::unsupported_spatial_index_flags,
                   "Unsupported SpatialIndex flag bits are set.");
    }

    if (index.nodes.size() > kMaxSpatialIndexNodes) {
        result.add(ValidationCode::invalid_spatial_index_payload,
                   "SpatialIndex node_count exceeds the supported limit.");
    }

    if (!bbox_is_valid(index.root_bbox_min, index.root_bbox_max)) {
        result.add(ValidationCode::invalid_spatial_index_payload,
                   "SpatialIndex root bounding box min values must be less "
                   "than or equal to max values.");
    }

    std::vector<std::uint64_t> node_ids;
    node_ids.reserve(index.nodes.size());

    for (std::size_t i = 0; i < index.nodes.size(); ++i) {
        const SpatialNodeDescriptor& node = index.nodes[i];
        const std::string node_name =
            "SpatialNodeDescriptor[" + std::to_string(i) + "]";

        if (node.node_id == 0) {
            result.add(ValidationCode::invalid_spatial_index_payload,
                       node_name + " node_id must be nonzero.");
        } else if (std::find(node_ids.begin(), node_ids.end(),
                             node.node_id) != node_ids.end()) {
            result.add(ValidationCode::invalid_spatial_index_payload,
                       node_name + " duplicates a node_id.");
        } else {
            node_ids.push_back(node.node_id);
        }

        if (!bbox_is_valid(node.bbox_min, node.bbox_max)) {
            result.add(ValidationCode::invalid_spatial_index_payload,
                       node_name +
                           " bounding box min values must be less than or "
                           "equal to max values.");
        } else if (bbox_is_valid(index.root_bbox_min,
                                 index.root_bbox_max) &&
                   !bbox_contains(index.root_bbox_min,
                                  index.root_bbox_max,
                                  node.bbox_min,
                                  node.bbox_max)) {
            result.add(ValidationCode::invalid_spatial_index_payload,
                       node_name +
                           " bounding box is outside the SpatialIndex root "
                           "bounding box.");
        }
        if ((node.flags & ~kKnownSpatialNodeFlags) != 0) {
            result.add(ValidationCode::unsupported_spatial_index_flags,
                       node_name + " has unsupported flag bits set.");
        }

        if (node.point_tile_payload_size == 0) {
            if (node.point_count != 0) {
                result.add(ValidationCode::invalid_spatial_index_payload,
                           node_name +
                               " has points but no PointTile payload "
                               "reference.");
            }
            continue;
        }

        if ((node.point_tile_payload_offset % kSuperblockAlignment) != 0) {
            result.add(ValidationCode::invalid_offset,
                       node_name +
                           " PointTile payload offset must be 8-byte "
                           "aligned.");
        }

        std::uint64_t payload_end = 0;
        const bool payload_end_ok = checked_end(
            node.point_tile_payload_offset, node.point_tile_payload_size,
            payload_end);
        if (!payload_end_ok ||
            (actual_file_size != 0 && payload_end > actual_file_size)) {
            result.add(ValidationCode::invalid_spatial_index_payload,
                       node_name +
                           " PointTile payload reference is outside the "
                           "file.");
        }

        if (root_directory != nullptr) {
            const bool references_existing_point_tile = std::any_of(
                root_directory->descriptors.begin(),
                root_directory->descriptors.end(),
                [&node](const BlockDescriptor& descriptor) {
                    return node_references_point_tile(node, descriptor);
                });
            if (!references_existing_point_tile) {
                result.add(ValidationCode::invalid_spatial_index_payload,
                           node_name +
                               " does not reference an existing PointTile "
                               "block.");
            }
        }
    }

    return result;
}

ValidationResult validate_opx_file(const OpxSuperblock& superblock,
                                   const RootDirectory* root_directory,
                                   std::uint64_t actual_file_size,
                                   const CrsBlock* crs_block) {
    ValidationResult result =
        validate_superblock(superblock, actual_file_size);

    if (root_directory != nullptr) {
        result.merge(validate_root_directory(
            *root_directory, superblock, superblock.root_directory_offset));

        const bool has_crs_descriptor = std::any_of(
            root_directory->descriptors.begin(),
            root_directory->descriptors.end(),
            [](const BlockDescriptor& descriptor) {
                return descriptor.block_type == block_type_value(BlockType::Crs);
            });
        if ((superblock.feature_flags & kFeatureRequiresCrsBlock) != 0 &&
            has_crs_descriptor && crs_block == nullptr) {
            result.add(ValidationCode::invalid_crs_payload,
                       "CRS block payload was not provided for validation.");
        }
        if (crs_block != nullptr && !has_crs_descriptor) {
            result.add(ValidationCode::invalid_crs_payload,
                       "CRS block payload was provided without a CRS "
                       "descriptor.");
        }
    } else {
        if (superblock.root_directory_offset != 0) {
            result.add(ValidationCode::invalid_directory_size,
                       "Superblock points to a RootDirectory that was not "
                       "provided for validation.");
        }
        if ((superblock.feature_flags & kFeatureRequiresMetadataBlock) != 0) {
            result.add(ValidationCode::missing_required_block,
                       "Superblock feature flags require a Metadata block.");
        }
        if ((superblock.feature_flags & kFeatureRequiresCrsBlock) != 0) {
            result.add(ValidationCode::missing_required_block,
                       "Superblock feature flags require a CRS block.");
        }
        if ((superblock.feature_flags & kFeatureRequiresSpatialIndexBlock) !=
            0) {
            result.add(ValidationCode::missing_required_block,
                       "Superblock feature flags require a SpatialIndex "
                       "block.");
        }
    }

    if (crs_block != nullptr) {
        result.merge(validate_crs_block(*crs_block));
    }

    return result;
}

} // namespace opx
