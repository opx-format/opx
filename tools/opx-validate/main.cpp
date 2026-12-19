#include <opx/opx.hpp>

#include <algorithm>
#include <cstdint>
#include <array>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace {

void print_validation_errors(const char* path,
                             const opx::ValidationResult& result) {
    std::cerr << (result.ok() ? "OPX validation messages: "
                              : "Invalid OPX file: ")
              << path << '\n';
    for (const opx::ValidationError& error : result.errors) {
        std::cerr << "- " << opx::to_string(error.severity) << " "
                  << opx::to_string(error.code) << ": " << error.message
                  << '\n';
    }
}

std::array<std::uint8_t, 16> uuid_to_array(
    const std::uint8_t uuid[16]) {
    std::array<std::uint8_t, 16> value{};
    std::copy(uuid, uuid + value.size(), value.begin());
    return value;
}

std::vector<std::uint8_t> read_payload(
    const std::filesystem::path& path,
    const opx::BlockDescriptor& descriptor) {
    std::vector<std::uint8_t> payload(
        static_cast<std::size_t>(descriptor.payload_size));
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw opx::io::BinaryIoError("Failed to open OPX file.");
    }
    input.seekg(static_cast<std::streamoff>(descriptor.payload_offset));
    if (!input) {
        throw opx::io::BinaryIoError("Failed to seek to block payload.");
    }
    if (!payload.empty()) {
        opx::io::read_bytes(input, payload.data(), payload.size());
    }
    return payload;
}

} // namespace

int main(int argc, char** argv) {
    if (argc == 2 &&
        (std::string(argv[1]) == "--help" || std::string(argv[1]) == "-h")) {
        std::cout << "Usage: opx-validate <file.opx>\n";
        return 0;
    }

    if (argc != 2) {
        std::cerr << "Usage: opx-validate <file.opx>\n";
        return 2;
    }

    try {
        const std::filesystem::path path(argv[1]);
        const opx::OpxSuperblock superblock = opx::read_superblock_file(path);
        std::optional<opx::RootDirectory> root_directory;
        if (superblock.root_directory_offset != 0) {
            root_directory = opx::read_root_directory_file(
                path, superblock.root_directory_offset);
        }

        const std::uint64_t actual_file_size =
            static_cast<std::uint64_t>(std::filesystem::file_size(path));
        opx::ValidationResult result;
        if (root_directory) {
            result.merge(opx::validate_superblock(superblock,
                                                  actual_file_size));
            result.merge(opx::validate_root_directory(
                *root_directory, superblock, superblock.root_directory_offset));
        } else {
            result.merge(opx::validate_opx_file(superblock,
                                                nullptr,
                                                actual_file_size,
                                                nullptr));
        }

        if (!result.ok()) {
            print_validation_errors(argv[1], result);
            return 1;
        }

        if (root_directory) {
            std::map<std::array<std::uint8_t, 16>, std::uint64_t>
                point_counts_by_uuid;
            std::map<std::array<std::uint8_t, 16>,
                     std::vector<std::uint8_t>>
                payloads_by_uuid;
            std::vector<opx::LodSummaryBlock> lod_blocks;
            std::vector<opx::IntegrityBlock> integrity_blocks;
            bool has_quality_block = false;
            bool has_geoid_metadata = false;
            bool has_vertical_grid = false;
            bool has_survey_observations = false;
            for (const opx::BlockDescriptor& descriptor :
                 root_directory->descriptors) {
                if (descriptor.block_type !=
                    opx::block_type_value(opx::BlockType::Integrity)) {
                    payloads_by_uuid.emplace(uuid_to_array(descriptor.uuid),
                                             read_payload(path, descriptor));
                }
                if (descriptor.block_type ==
                    opx::block_type_value(opx::BlockType::Crs)) {
                    const opx::CrsBlock crs_block =
                        opx::read_crs_block_file(path, descriptor);
                    result.merge(opx::validate_crs_block(crs_block));
                } else if (descriptor.block_type ==
                           opx::block_type_value(opx::BlockType::Metadata)) {
                    const opx::MetadataBlock metadata =
                        opx::read_metadata_block_file(path, descriptor);
                    result.merge(opx::validate_metadata_block(metadata));
                } else if (descriptor.block_type ==
                           opx::block_type_value(opx::BlockType::Image)) {
                    const opx::ImageBlock image =
                        opx::read_image_block_file(path, descriptor);
                    result.merge(opx::validate_image_block(
                        image, &*root_directory));
                } else if (descriptor.block_type ==
                           opx::block_type_value(
                               opx::BlockType::VectorLayer)) {
                    const opx::VectorLayerBlock layer =
                        opx::read_vector_layer_block_file(path, descriptor);
                    result.merge(opx::validate_vector_layer_block(
                        layer, &*root_directory));
                } else if (descriptor.block_type ==
                           opx::block_type_value(
                               opx::BlockType::ControlPoints)) {
                    const opx::SurveyBlock survey =
                        opx::read_survey_block_file(path, descriptor);
                    result.merge(opx::validate_survey_block(survey));
                } else if (descriptor.block_type ==
                           opx::block_type_value(opx::BlockType::Grid)) {
                    const opx::GridBlock grid =
                        opx::read_grid_block_file(path, descriptor);
                    result.merge(opx::validate_grid_block(grid));
                    has_vertical_grid = has_vertical_grid ||
                        std::any_of(grid.grids.begin(), grid.grids.end(),
                                    [](const opx::GridDefinition& item) {
                                        return item.grid_type ==
                                                   opx::GridType::GeoidHeightGrid ||
                                               item.grid_type ==
                                                   opx::GridType::VerticalShiftGrid ||
                                               item.grid_type ==
                                                   opx::GridType::CombinedTransformationGrid;
                                    });
                } else if (descriptor.block_type ==
                           opx::block_type_value(
                               opx::BlockType::LodSummary)) {
                    lod_blocks.push_back(
                        opx::read_lod_summary_block_file(path, descriptor));
                } else if (descriptor.block_type ==
                           opx::block_type_value(
                               opx::BlockType::Transform)) {
                    const opx::TransformBlock transform =
                        opx::read_transform_block_file(path, descriptor);
                    result.merge(opx::validate_transform_block(transform));
                } else if (descriptor.block_type ==
                           opx::block_type_value(
                               opx::BlockType::Integrity)) {
                    integrity_blocks.push_back(
                        opx::read_integrity_block_file(path, descriptor));
                } else if (descriptor.block_type ==
                           opx::block_type_value(
                               opx::BlockType::GeodeticMetadata)) {
                    const opx::GeodeticMetadataBlock geodetic =
                        opx::read_geodetic_metadata_block_file(path,
                                                               descriptor);
                    result.merge(
                        opx::validate_geodetic_metadata_block(geodetic));
                    has_geoid_metadata = has_geoid_metadata ||
                        std::any_of(geodetic.records.begin(),
                                    geodetic.records.end(),
                                    [](const opx::GeodeticMetadataRecord& record) {
                                        return !record.geoid_model_name.empty();
                                    });
                } else if (descriptor.block_type ==
                           opx::block_type_value(opx::BlockType::Quality)) {
                    const opx::QualityBlock quality =
                        opx::read_quality_block_file(path, descriptor);
                    result.merge(opx::validate_quality_block(
                        quality, &*root_directory));
                    has_quality_block = true;
                } else if (descriptor.block_type ==
                           opx::block_type_value(
                               opx::BlockType::SensorObservation)) {
                    const opx::SensorObservationBlock sensor =
                        opx::read_sensor_observation_block_file(path,
                                                                descriptor);
                    result.merge(opx::validate_sensor_observation_block(
                        sensor, &*root_directory));
                } else if (descriptor.block_type ==
                           opx::block_type_value(
                               opx::BlockType::SpatialIndex)) {
                    const opx::SpatialIndex spatial_index =
                        opx::read_spatial_index_file(path, descriptor);
                    result.merge(opx::validate_spatial_index(
                        spatial_index, &*root_directory, actual_file_size));
                } else if (descriptor.block_type ==
                           opx::block_type_value(opx::BlockType::PointTile)) {
                    const opx::PointTile point_tile =
                        opx::read_point_tile_file(path, descriptor);
                    result.merge(opx::validate_point_tile(point_tile));
                    point_counts_by_uuid.emplace(uuid_to_array(descriptor.uuid),
                                                 point_tile.point_count);
                }
                if (descriptor.block_type ==
                    opx::block_type_value(opx::BlockType::ControlPoints)) {
                    const opx::SurveyBlock survey =
                        opx::read_survey_block_file(path, descriptor);
                    has_survey_observations = has_survey_observations ||
                                              !survey.network.observations.empty();
                }
            }
            if (has_vertical_grid && !has_geoid_metadata) {
                result.add_warning(
                    opx::ValidationCode::validation_warning,
                    "Vertical grid/transformation data is present but no "
                    "GeodeticMetadata geoid model metadata was found.");
            }
            if (has_survey_observations && !has_quality_block) {
                result.add_warning(
                    opx::ValidationCode::validation_warning,
                    "Survey observations are present but no Quality block "
                    "was found.");
            }
            for (const opx::LodSummaryBlock& lod_block : lod_blocks) {
                result.merge(opx::validate_lod_summary_block(
                    lod_block, &*root_directory, &point_counts_by_uuid));
            }
            for (const opx::IntegrityBlock& integrity_block :
                 integrity_blocks) {
                result.merge(opx::validate_integrity_block(
                    integrity_block, &*root_directory, &payloads_by_uuid));
            }
        }

        if (!result.ok()) {
            print_validation_errors(argv[1], result);
            return 1;
        }

        std::cout << "Valid OPX file: " << path.string() << '\n';
        if (!result.errors.empty()) {
            print_validation_errors(argv[1], result);
        }
    } catch (const opx::OpxFormatError& error) {
        print_validation_errors(argv[1], error.result());
        return 1;
    } catch (const opx::io::BinaryIoError& error) {
        std::cerr << "Invalid OPX file: " << argv[1] << '\n';
        std::cerr << "- io_error: " << error.what() << '\n';
        return 1;
    } catch (const std::exception& error) {
        std::cerr << "opx-validate: " << error.what() << '\n';
        return 1;
    }

    return 0;
}
