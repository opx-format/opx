#pragma once

#include <cstdint>
#include <array>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace opx {

struct CrsBlock;
struct MetadataBlock;
struct ImageBlock;
struct VectorLayerBlock;
struct SurveyBlock;
struct GridBlock;
struct LodSummaryBlock;
struct TransformBlock;
struct IntegrityBlock;
struct GeodeticMetadataBlock;
struct QualityBlock;
struct SensorObservationBlock;
struct AttributeSchema;
struct PointTile;
struct SpatialIndex;
struct RootDirectory;
struct OpxSuperblock;

enum class ValidationCode {
    invalid_magic,
    invalid_directory_magic,
    invalid_crs_magic,
    invalid_metadata_magic,
    invalid_image_magic,
    invalid_vector_layer_magic,
    invalid_survey_magic,
    invalid_grid_magic,
    invalid_lod_magic,
    invalid_transform_magic,
    invalid_integrity_magic,
    invalid_geodetic_metadata_magic,
    invalid_quality_magic,
    invalid_sensor_observation_magic,
    invalid_attribute_schema_magic,
    invalid_point_tile_magic,
    invalid_spatial_index_magic,
    unsupported_version,
    invalid_header_size,
    invalid_directory_size,
    invalid_crs_payload,
    invalid_metadata_payload,
    invalid_image_payload,
    invalid_vector_layer_payload,
    invalid_survey_payload,
    invalid_grid_payload,
    invalid_lod_payload,
    invalid_transform_payload,
    invalid_integrity_payload,
    invalid_geodetic_metadata_payload,
    invalid_quality_payload,
    invalid_sensor_observation_payload,
    invalid_attribute_schema,
    invalid_attribute_descriptor,
    invalid_compression_payload,
    invalid_point_tile_payload,
    invalid_spatial_index_payload,
    invalid_descriptor_count,
    invalid_file_size,
    invalid_offset,
    invalid_block_range,
    block_range_overlap,
    invalid_coordinate_model,
    unsupported_feature_flags,
    unsupported_block_flags,
    unsupported_crs_flags,
    unsupported_metadata_flags,
    unsupported_image_flags,
    unsupported_vector_layer_flags,
    unsupported_survey_flags,
    unsupported_grid_flags,
    unsupported_lod_flags,
    unsupported_transform_flags,
    unsupported_integrity_flags,
    unsupported_geodetic_metadata_flags,
    unsupported_quality_flags,
    unsupported_sensor_observation_flags,
    unsupported_attribute_flags,
    unsupported_compression_codec,
    unsupported_integrity_algorithm,
    unsupported_point_tile_flags,
    unsupported_spatial_index_flags,
    unsupported_required_block,
    missing_required_block,
    checksum_mismatch,
    validation_warning,
    validation_info,
    nonzero_reserved_bytes,
    nonzero_alignment_padding
};

enum class ValidationSeverity {
    Error,
    Warning,
    Info
};

struct ValidationError {
    ValidationCode code;
    std::string message;
    ValidationSeverity severity = ValidationSeverity::Error;
};

struct ValidationResult {
    std::vector<ValidationError> errors;

    [[nodiscard]] bool ok() const noexcept;
    void add(ValidationCode code, std::string message);
    void add_warning(ValidationCode code, std::string message);
    void add_info(ValidationCode code, std::string message);
    void merge(const ValidationResult& other);
};

class OpxFormatError final : public std::runtime_error {
public:
    explicit OpxFormatError(ValidationResult result);

    [[nodiscard]] const ValidationResult& result() const noexcept;

private:
    ValidationResult result_;
};

std::string to_string(ValidationCode code);
std::string to_string(ValidationSeverity severity);

ValidationResult validate_superblock(const OpxSuperblock& superblock,
                                     std::uint64_t actual_file_size = 0);

ValidationResult validate_root_directory(
    const RootDirectory& directory,
    const OpxSuperblock& superblock,
    std::uint64_t directory_offset);

ValidationResult validate_crs_block(const CrsBlock& crs);

ValidationResult validate_metadata_block(const MetadataBlock& metadata);

ValidationResult validate_image_block(
    const ImageBlock& image,
    const RootDirectory* root_directory = nullptr);

ValidationResult validate_vector_layer_block(
    const VectorLayerBlock& layer,
    const RootDirectory* root_directory = nullptr);

ValidationResult validate_survey_block(const SurveyBlock& survey);

ValidationResult validate_grid_block(const GridBlock& block);

ValidationResult validate_lod_summary_block(
    const LodSummaryBlock& block,
    const RootDirectory* root_directory = nullptr,
    const std::map<std::array<std::uint8_t, 16>, std::uint64_t>*
        point_counts_by_uuid = nullptr);

ValidationResult validate_transform_block(const TransformBlock& block);

ValidationResult validate_integrity_block(
    const IntegrityBlock& block,
    const RootDirectory* root_directory = nullptr,
    const std::map<std::array<std::uint8_t, 16>,
                   std::vector<std::uint8_t>>* payloads_by_uuid = nullptr);

ValidationResult validate_geodetic_metadata_block(
    const GeodeticMetadataBlock& block);

ValidationResult validate_quality_block(
    const QualityBlock& block,
    const RootDirectory* root_directory = nullptr);

ValidationResult validate_sensor_observation_block(
    const SensorObservationBlock& block,
    const RootDirectory* root_directory = nullptr);

ValidationResult validate_attribute_schema(const AttributeSchema& schema);

ValidationResult validate_point_tile(const PointTile& tile);

ValidationResult validate_spatial_index(
    const SpatialIndex& index,
    const RootDirectory* root_directory = nullptr,
    std::uint64_t actual_file_size = 0);

ValidationResult validate_opx_file(const OpxSuperblock& superblock,
                                   const RootDirectory* root_directory,
                                   std::uint64_t actual_file_size = 0,
                                   const CrsBlock* crs_block = nullptr);

} // namespace opx
