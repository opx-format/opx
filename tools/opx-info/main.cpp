#include <opx/opx.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

namespace {

std::string uuid_to_string(const std::uint8_t uuid[16]) {
    std::ostringstream output;
    output << std::hex << std::setfill('0');
    for (int i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) {
            output << '-';
        }
        output << std::setw(2) << static_cast<unsigned int>(uuid[i]);
    }
    return output.str();
}

std::string vector3_to_string(const opx::IntVector3& value) {
    std::ostringstream output;
    output << value.x << ',' << value.y << ',' << value.z;
    return output.str();
}

std::string lod_levels_to_string(const opx::SpatialIndex& index) {
    std::vector<std::uint32_t> levels;
    for (const opx::SpatialNodeDescriptor& node : index.nodes) {
        if (std::find(levels.begin(), levels.end(), node.lod_level) ==
            levels.end()) {
            levels.push_back(node.lod_level);
        }
    }
    std::sort(levels.begin(), levels.end());

    std::ostringstream output;
    for (std::size_t i = 0; i < levels.size(); ++i) {
        if (i != 0) {
            output << ',';
        }
        output << levels[i];
    }
    return output.str();
}

std::string metadata_value_to_string(const opx::MetadataValue& value) {
    std::ostringstream output;
    switch (value.type) {
    case opx::MetadataValueType::Null:
        return "null";
    case opx::MetadataValueType::String:
        return value.string_value;
    case opx::MetadataValueType::Int64:
        output << value.int64_value;
        return output.str();
    case opx::MetadataValueType::UInt64:
        output << value.uint64_value;
        return output.str();
    case opx::MetadataValueType::Float64:
        output << std::setprecision(17) << value.float64_value;
        return output.str();
    case opx::MetadataValueType::Bool:
        return value.bool_value ? "true" : "false";
    }
    return "<unknown>";
}

const char* bool_to_string(bool value) noexcept {
    return value ? "true" : "false";
}

std::uint64_t checked_add(std::uint64_t left, std::uint64_t right) {
    if (left > std::numeric_limits<std::uint64_t>::max() - right) {
        throw std::overflow_error("opx-info summary counter overflowed.");
    }
    return left + right;
}

opx::PointTile read_point_tile_metadata_from_file(
    const std::filesystem::path& path,
    const opx::BlockDescriptor& descriptor) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw opx::io::BinaryIoError("Failed to open OPX file for reading.");
    }
    input.seekg(static_cast<std::streamoff>(descriptor.payload_offset));
    return opx::read_point_tile_metadata(input, descriptor.payload_size);
}

std::uint64_t count_blocks(const opx::RootDirectory& directory,
                           opx::BlockType type) {
    const std::uint32_t value = opx::block_type_value(type);
    return static_cast<std::uint64_t>(
        std::count_if(directory.descriptors.begin(),
                      directory.descriptors.end(),
                      [&](const opx::BlockDescriptor& descriptor) {
                          return descriptor.block_type == value;
                      }));
}

const opx::BlockDescriptor* find_block(const opx::RootDirectory& directory,
                                       opx::BlockType type) {
    const std::uint32_t value = opx::block_type_value(type);
    for (const opx::BlockDescriptor& descriptor : directory.descriptors) {
        if (descriptor.block_type == value) {
            return &descriptor;
        }
    }
    return nullptr;
}

std::vector<opx::BlockDescriptor> point_tile_blocks(
    const opx::RootDirectory& directory) {
    std::vector<opx::BlockDescriptor> tiles;
    const std::uint32_t value = opx::block_type_value(opx::BlockType::PointTile);
    for (const opx::BlockDescriptor& descriptor : directory.descriptors) {
        if (descriptor.block_type == value) {
            tiles.push_back(descriptor);
        }
    }
    return tiles;
}

void print_point_tile_summary(const std::filesystem::path& path,
                              const std::vector<opx::BlockDescriptor>& tiles) {
    std::uint64_t point_count = 0;
    std::uint64_t payload_bytes = 0;
    std::uint64_t largest_payload_bytes = 0;
    std::uint64_t largest_point_count = 0;
    for (const opx::BlockDescriptor& descriptor : tiles) {
        payload_bytes = checked_add(payload_bytes, descriptor.payload_size);
        largest_payload_bytes =
            std::max(largest_payload_bytes, descriptor.payload_size);
        const opx::PointTile tile =
            read_point_tile_metadata_from_file(path, descriptor);
        point_count = checked_add(point_count, tile.point_count);
        largest_point_count = std::max(largest_point_count, tile.point_count);
    }
    std::cout << "point_tile_count: " << tiles.size() << '\n';
    std::cout << "point_tile_point_count: " << point_count << '\n';
    std::cout << "point_tile_payload_bytes: " << payload_bytes << '\n';
    std::cout << "point_tile_average_payload_bytes: "
              << (tiles.empty() ? 0 : payload_bytes / tiles.size()) << '\n';
    std::cout << "point_tile_largest_payload_bytes: "
              << largest_payload_bytes << '\n';
    std::cout << "point_tile_average_point_count: "
              << (tiles.empty() ? 0 : point_count / tiles.size()) << '\n';
    std::cout << "point_tile_largest_point_count: "
              << largest_point_count << '\n';
}

void print_point_tile_summary(const std::filesystem::path& path,
                              const opx::Dataset& dataset) {
    print_point_tile_summary(path, dataset.point_tile_blocks());
}

} // namespace

int main(int argc, char** argv) {
    if (argc >= 2 &&
        (std::string(argv[1]) == "--help" || std::string(argv[1]) == "-h")) {
        std::cout << "Usage: opx-info [--summary] <file.opx>\n";
        return 0;
    }

    bool summary_only = false;
    std::vector<std::string> positional;
    for (int i = 1; i < argc; ++i) {
        const std::string arg(argv[i]);
        if (arg == "--summary") {
            summary_only = true;
        } else if (!arg.empty() && arg[0] == '-') {
            std::cerr << "Usage: opx-info [--summary] <file.opx>\n";
            return 2;
        } else {
            positional.push_back(arg);
        }
    }

    if (positional.size() != 1) {
        std::cerr << "Usage: opx-info [--summary] <file.opx>\n";
        return 2;
    }

    try {
        const std::filesystem::path path(positional[0]);
        if (summary_only) {
            const opx::OpxSuperblock superblock =
                opx::read_superblock_file(path);
            const opx::RootDirectory directory =
                opx::read_root_directory_file(path,
                                              superblock.root_directory_offset);

            std::cout << "OPX file: " << path.string() << '\n';
            std::cout << "version: " << superblock.major_version << '.'
                      << superblock.minor_version << '\n';
            std::cout << "header_size: " << superblock.header_size << '\n';
            std::cout << "file_size: " << superblock.file_size << '\n';
            std::cout << "root_directory_offset: "
                      << superblock.root_directory_offset << '\n';
            std::cout << "spatial_index_offset: "
                      << superblock.spatial_index_offset << '\n';
            std::cout << "metadata_offset: "
                      << superblock.metadata_offset << '\n';
            std::cout << "feature_flags: 0x" << std::hex << std::setw(16)
                      << std::setfill('0') << superblock.feature_flags
                      << std::dec << std::setfill(' ') << '\n';
            std::cout << "uuid: " << uuid_to_string(superblock.uuid) << '\n';
            std::cout << "root_directory_version: "
                      << directory.version_major << '.'
                      << directory.version_minor << '\n';
            std::cout << "block_count: " << directory.descriptors.size()
                      << '\n';
            std::cout << "image_count: "
                      << count_blocks(directory, opx::BlockType::Image)
                      << '\n';
            std::cout << "vector_layer_count: "
                      << count_blocks(directory, opx::BlockType::VectorLayer)
                      << '\n';
            std::cout << "survey_block_count: "
                      << count_blocks(directory, opx::BlockType::ControlPoints)
                      << '\n';
            std::cout << "grid_block_count: "
                      << count_blocks(directory, opx::BlockType::Grid)
                      << '\n';
            std::cout << "lod_summary_block_count: "
                      << count_blocks(directory, opx::BlockType::LodSummary)
                      << '\n';
            std::cout << "transform_block_count: "
                      << count_blocks(directory, opx::BlockType::Transform)
                      << '\n';
            std::cout << "integrity_block_count: "
                      << count_blocks(directory, opx::BlockType::Integrity)
                      << '\n';
            std::cout << "geodetic_metadata_block_count: "
                      << count_blocks(directory,
                                      opx::BlockType::GeodeticMetadata)
                      << '\n';
            std::cout << "quality_block_count: "
                      << count_blocks(directory, opx::BlockType::Quality)
                      << '\n';
            std::cout << "sensor_observation_block_count: "
                      << count_blocks(directory,
                                      opx::BlockType::SensorObservation)
                      << '\n';
            print_point_tile_summary(path, point_tile_blocks(directory));
            if (const opx::BlockDescriptor* descriptor =
                    find_block(directory, opx::BlockType::SpatialIndex);
                descriptor != nullptr) {
                const opx::SpatialIndex index =
                    opx::read_spatial_index_file(path, *descriptor);
                std::cout << "spatial_index_node_count: "
                          << index.nodes.size() << '\n';
                std::cout << "spatial_index_lod_levels: "
                          << lod_levels_to_string(index) << '\n';
            }
            return 0;
        }

        const opx::Dataset dataset = opx::open_dataset(path);
        const opx::OpxSuperblock& superblock = dataset.superblock();

        std::cout << "OPX file: " << path.string() << '\n';
        std::cout << "version: " << superblock.major_version << '.'
                  << superblock.minor_version << '\n';
        std::cout << "header_size: " << superblock.header_size << '\n';
        std::cout << "file_size: " << superblock.file_size << '\n';
        std::cout << "root_directory_offset: "
                  << superblock.root_directory_offset << '\n';
        std::cout << "spatial_index_offset: "
                  << superblock.spatial_index_offset << '\n';
        std::cout << "metadata_offset: "
                  << superblock.metadata_offset << '\n';
        std::cout << "feature_flags: 0x" << std::hex << std::setw(16)
                  << std::setfill('0') << superblock.feature_flags << std::dec
                  << std::setfill(' ') << '\n';
        std::cout << "uuid: " << uuid_to_string(superblock.uuid) << '\n';

        {
            const opx::RootDirectory& directory = dataset.root_directory();
            std::cout << "root_directory_version: "
                      << directory.version_major << '.'
                      << directory.version_minor << '\n';
            std::cout << "block_count: " << directory.descriptors.size()
                      << '\n';
            std::cout << "image_count: " << dataset.images().size() << '\n';
            std::cout << "vector_layer_count: "
                      << dataset.vector_layers().size() << '\n';
            std::cout << "survey_block_count: "
                      << dataset.survey_blocks().size() << '\n';
            std::cout << "grid_block_count: "
                      << dataset.grid_blocks().size() << '\n';
            std::cout << "lod_summary_block_count: "
                      << dataset.lod_summary_blocks().size() << '\n';
            std::cout << "transform_block_count: "
                      << dataset.transform_blocks().size() << '\n';
            std::cout << "integrity_block_count: "
                      << dataset.integrity_blocks().size() << '\n';
            std::cout << "geodetic_metadata_block_count: "
                      << dataset.geodetic_metadata_blocks().size() << '\n';
            std::cout << "quality_block_count: "
                      << dataset.quality_blocks().size() << '\n';
            std::cout << "sensor_observation_block_count: "
                      << dataset.sensor_observation_blocks().size() << '\n';
            print_point_tile_summary(path, dataset);
            if (dataset.spatial_index()) {
                std::cout << "spatial_index_node_count: "
                          << dataset.spatial_index()->nodes.size() << '\n';
                std::cout << "spatial_index_lod_levels: "
                          << lod_levels_to_string(*dataset.spatial_index())
                          << '\n';
            }

            std::size_t image_index = 0;
            std::size_t vector_layer_index = 0;
            std::size_t survey_index = 0;
            std::size_t grid_block_index = 0;
            std::size_t lod_summary_block_index = 0;
            std::size_t transform_block_index = 0;
            std::size_t integrity_block_index = 0;
            std::size_t geodetic_block_index = 0;
            std::size_t quality_block_index = 0;
            std::size_t sensor_block_index = 0;
            for (std::size_t i = 0; i < directory.descriptors.size(); ++i) {
                const opx::BlockDescriptor& descriptor =
                    directory.descriptors[i];
                std::cout << "block[" << i << "].type: "
                          << opx::block_type_name(descriptor.block_type)
                          << '\n';
                std::cout << "block[" << i << "].version: "
                          << descriptor.version_major << '.'
                          << descriptor.version_minor << '\n';
                std::cout << "block[" << i << "].payload_offset: "
                          << descriptor.payload_offset << '\n';
                std::cout << "block[" << i << "].payload_size: "
                          << descriptor.payload_size << '\n';
                std::cout << "block[" << i << "].flags: 0x" << std::hex
                          << std::setw(16) << std::setfill('0')
                          << descriptor.flags << std::dec << std::setfill(' ')
                          << '\n';
                std::cout << "block[" << i << "].uuid: "
                          << uuid_to_string(descriptor.uuid) << '\n';

                if (descriptor.block_type ==
                    opx::block_type_value(opx::BlockType::Crs)) {
                    const opx::CrsBlock& crs = dataset.crs().value();
                    std::cout << "crs.version: " << crs.version_major << '.'
                              << crs.version_minor << '\n';
                    std::cout << "crs.epsg_code: " << crs.epsg_code << '\n';
                    std::cout << "crs.flags: 0x" << std::hex << std::setw(16)
                              << std::setfill('0') << crs.flags << std::dec
                              << std::setfill(' ') << '\n';
                    std::cout << "crs.coordinate_epoch_present: "
                              << (crs.coordinate_epoch_present ? "true"
                                                               : "false")
                              << '\n';
                    if (crs.coordinate_epoch_present) {
                        std::cout << "crs.coordinate_epoch: "
                                  << crs.coordinate_epoch << '\n';
                    }
                    std::cout << "crs.origin: "
                              << crs.coordinate_model.crs_origin.x << ','
                              << crs.coordinate_model.crs_origin.y << ','
                              << crs.coordinate_model.crs_origin.z << '\n';
                    std::cout << "crs.scale_x: "
                              << crs.coordinate_model.scale_x.numerator << '/'
                              << crs.coordinate_model.scale_x.denominator
                              << '\n';
                    std::cout << "crs.scale_y: "
                              << crs.coordinate_model.scale_y.numerator << '/'
                              << crs.coordinate_model.scale_y.denominator
                              << '\n';
                    std::cout << "crs.scale_z: "
                              << crs.coordinate_model.scale_z.numerator << '/'
                              << crs.coordinate_model.scale_z.denominator
                              << '\n';
                    std::cout << "crs.unit_name: "
                              << crs.coordinate_model.unit_name << '\n';
                    if (!crs.wkt2.empty()) {
                        std::cout << "crs.wkt2: " << crs.wkt2 << '\n';
                    }
                    if (!crs.projjson.empty()) {
                        std::cout << "crs.projjson: " << crs.projjson << '\n';
                    }
                    if (!crs.vertical_crs.empty()) {
                        std::cout << "crs.vertical_crs: "
                                  << crs.vertical_crs << '\n';
                    }
                    if (!crs.local_engineering_crs_name.empty()) {
                        std::cout << "crs.local_engineering_crs_name: "
                                  << crs.local_engineering_crs_name << '\n';
                    }
                } else if (descriptor.block_type ==
                           opx::block_type_value(opx::BlockType::Metadata)) {
                    const opx::MetadataBlock& metadata =
                        dataset.metadata().value();
                    std::cout << "metadata.version: "
                              << metadata.version_major << '.'
                              << metadata.version_minor << '\n';
                    std::cout << "metadata.flags: 0x" << std::hex
                              << std::setw(16) << std::setfill('0')
                              << metadata.flags << std::dec
                              << std::setfill(' ') << '\n';
                    std::cout << "metadata.entry_count: "
                              << metadata.entries.size() << '\n';
                    for (std::size_t entry_index = 0;
                         entry_index < metadata.entries.size();
                         ++entry_index) {
                        const opx::MetadataEntry& entry =
                            metadata.entries[entry_index];
                        std::cout << "metadata.entry[" << entry_index
                                  << "].key: " << entry.key << '\n';
                        std::cout << "metadata.entry[" << entry_index
                                  << "].type: "
                                  << opx::metadata_value_type_name(
                                         entry.value.type)
                                  << '\n';
                        std::cout << "metadata." << entry.key << ": "
                                  << metadata_value_to_string(entry.value)
                                  << '\n';
                    }
                } else if (descriptor.block_type ==
                           opx::block_type_value(opx::BlockType::Image)) {
                    const std::vector<opx::ImageBlock> images =
                        dataset.images();
                    const opx::ImageBlock& image = images.at(image_index);
                    std::cout << "image[" << image_index << "].version: "
                              << image.version_major << '.'
                              << image.version_minor << '\n';
                    std::cout << "image[" << image_index << "].type: "
                              << opx::image_type_name(image.image_type)
                              << '\n';
                    std::cout << "image[" << image_index << "].encoding: "
                              << opx::image_encoding_name(image.encoding)
                              << '\n';
                    std::cout << "image[" << image_index << "].width: "
                              << image.width << '\n';
                    std::cout << "image[" << image_index << "].height: "
                              << image.height << '\n';
                    std::cout << "image[" << image_index
                              << "].pose_present: "
                              << bool_to_string(image.pose.has_value())
                              << '\n';
                    std::cout << "image[" << image_index
                              << "].intrinsics_present: "
                              << bool_to_string(image.intrinsics.has_value())
                              << '\n';
                    std::cout << "image[" << image_index
                              << "].georef_present: "
                              << bool_to_string(
                                     image.georeferencing.has_value())
                              << '\n';
                    std::cout << "image[" << image_index
                              << "].linked_tile_count: "
                              << image.linked_point_tile_uuids.size() << '\n';
                    std::cout << "image[" << image_index
                              << "].encoded_byte_count: "
                              << image.encoded_image.size() << '\n';
                    ++image_index;
                } else if (descriptor.block_type ==
                           opx::block_type_value(
                               opx::BlockType::VectorLayer)) {
                    const std::vector<opx::VectorLayerBlock> layers =
                        dataset.vector_layers();
                    const opx::VectorLayerBlock& layer =
                        layers.at(vector_layer_index);
                    std::cout << "vector_layer[" << vector_layer_index
                              << "].version: " << layer.version_major << '.'
                              << layer.version_minor << '\n';
                    std::cout << "vector_layer[" << vector_layer_index
                              << "].name: " << layer.layer_name << '\n';
                    std::cout << "vector_layer[" << vector_layer_index
                              << "].geometry_type: "
                              << opx::vector_geometry_type_name(
                                     layer.geometry_type)
                              << '\n';
                    std::cout << "vector_layer[" << vector_layer_index
                              << "].feature_count: "
                              << layer.features.size() << '\n';
                    std::cout << "vector_layer[" << vector_layer_index
                              << "].crs_override_present: "
                              << bool_to_string(layer.crs_override.has_value())
                              << '\n';
                    std::cout << "vector_layer[" << vector_layer_index
                              << "].layer_metadata_count: "
                              << layer.layer_metadata.entries.size() << '\n';
                    ++vector_layer_index;
                } else if (descriptor.block_type ==
                           opx::block_type_value(
                               opx::BlockType::ControlPoints)) {
                    const std::vector<opx::SurveyBlock> surveys =
                        dataset.survey_blocks();
                    const opx::SurveyBlock& survey =
                        surveys.at(survey_index);
                    std::cout << "survey[" << survey_index
                              << "].version: " << survey.version_major << '.'
                              << survey.version_minor << '\n';
                    std::cout << "survey[" << survey_index
                              << "].control_point_count: "
                              << survey.network.control_points.size()
                              << '\n';
                    std::cout << "survey[" << survey_index
                              << "].scan_setup_count: "
                              << survey.network.scan_setups.size() << '\n';
                    std::cout << "survey[" << survey_index
                              << "].observation_count: "
                              << survey.network.observations.size() << '\n';
                    ++survey_index;
                } else if (descriptor.block_type ==
                           opx::block_type_value(opx::BlockType::Grid)) {
                    const std::vector<opx::GridBlock> grid_blocks =
                        dataset.grid_blocks();
                    const opx::GridBlock& grid_block =
                        grid_blocks.at(grid_block_index);
                    std::cout << "grid_block[" << grid_block_index
                              << "].version: " << grid_block.version_major
                              << '.' << grid_block.version_minor << '\n';
                    std::cout << "grid_block[" << grid_block_index
                              << "].grid_count: "
                              << grid_block.grids.size() << '\n';
                    std::cout << "grid_block[" << grid_block_index
                              << "].transformation_count: "
                              << grid_block.transformations.size() << '\n';
                    for (std::size_t grid_index = 0;
                         grid_index < grid_block.grids.size();
                         ++grid_index) {
                        const opx::GridDefinition& grid =
                            grid_block.grids[grid_index];
                        std::cout << "grid_block[" << grid_block_index
                                  << "].grid[" << grid_index
                                  << "].name: " << grid.name << '\n';
                        std::cout << "grid_block[" << grid_block_index
                                  << "].grid[" << grid_index
                                  << "].type: "
                                  << opx::grid_type_name(grid.grid_type)
                                  << '\n';
                        std::cout << "grid_block[" << grid_block_index
                                  << "].grid[" << grid_index
                                  << "].size: " << grid.width << 'x'
                                  << grid.height << '\n';
                        std::cout << "grid_block[" << grid_block_index
                                  << "].grid[" << grid_index
                                  << "].component_count: "
                                  << grid.component_count << '\n';
                    }
                    ++grid_block_index;
                } else if (descriptor.block_type ==
                           opx::block_type_value(
                               opx::BlockType::LodSummary)) {
                    const std::vector<opx::LodSummaryBlock> lod_blocks =
                        dataset.lod_summary_blocks();
                    const opx::LodSummaryBlock& lod_block =
                        lod_blocks.at(lod_summary_block_index);
                    std::cout << "lod_summary_block["
                              << lod_summary_block_index << "].version: "
                              << lod_block.version_major << '.'
                              << lod_block.version_minor << '\n';
                    std::cout << "lod_summary_block["
                              << lod_summary_block_index
                              << "].summary_count: "
                              << lod_block.summaries.size() << '\n';
                    for (std::size_t summary_index = 0;
                         summary_index < lod_block.summaries.size();
                         ++summary_index) {
                        const opx::LodSummary& summary =
                            lod_block.summaries[summary_index];
                        std::cout << "lod_summary_block["
                                  << lod_summary_block_index << "].summary["
                                  << summary_index << "].lod_level: "
                                  << summary.lod_level << '\n';
                        std::cout << "lod_summary_block["
                                  << lod_summary_block_index << "].summary["
                                  << summary_index
                                  << "].represented_point_count: "
                                  << summary.represented_point_count << '\n';
                        std::cout << "lod_summary_block["
                                  << lod_summary_block_index << "].summary["
                                  << summary_index << "].sample_point_count: "
                                  << summary.sample_point_count << '\n';
                    }
                    ++lod_summary_block_index;
                } else if (descriptor.block_type ==
                           opx::block_type_value(
                               opx::BlockType::Transform)) {
                    const std::vector<opx::TransformBlock> transforms =
                        dataset.transform_blocks();
                    const opx::TransformBlock& block =
                        transforms.at(transform_block_index);
                    std::cout << "transform_block["
                              << transform_block_index << "].version: "
                              << block.version_major << '.'
                              << block.version_minor << '\n';
                    std::cout << "transform_block["
                              << transform_block_index
                              << "].transform_count: "
                              << block.transforms.size() << '\n';
                    for (std::size_t transform_index = 0;
                         transform_index < block.transforms.size();
                         ++transform_index) {
                        const opx::TransformRecord& transform =
                            block.transforms[transform_index];
                        std::cout << "transform_block["
                                  << transform_block_index
                                  << "].transform[" << transform_index
                                  << "].id: " << transform.transform_id
                                  << '\n';
                        std::cout << "transform_block["
                                  << transform_block_index
                                  << "].transform[" << transform_index
                                  << "].name: " << transform.name << '\n';
                        std::cout << "transform_block["
                                  << transform_block_index
                                  << "].transform[" << transform_index
                                  << "].type: "
                                  << opx::transform_type_name(
                                         transform.type)
                                  << '\n';
                        if (transform.parent_transform_id) {
                            std::cout << "transform_block["
                                      << transform_block_index
                                      << "].transform[" << transform_index
                                      << "].parent_transform_id: "
                                      << *transform.parent_transform_id
                                      << '\n';
                        }
                    }
                    ++transform_block_index;
                } else if (descriptor.block_type ==
                           opx::block_type_value(
                               opx::BlockType::Integrity)) {
                    const std::vector<opx::IntegrityBlock> integrity_blocks =
                        dataset.integrity_blocks();
                    const opx::IntegrityBlock& block =
                        integrity_blocks.at(integrity_block_index);
                    std::cout << "integrity_block["
                              << integrity_block_index << "].version: "
                              << block.version_major << '.'
                              << block.version_minor << '\n';
                    std::cout << "integrity_block["
                              << integrity_block_index
                              << "].entry_count: "
                              << block.entries.size() << '\n';
                    for (std::size_t entry_index = 0;
                         entry_index < block.entries.size();
                         ++entry_index) {
                        const opx::IntegrityEntry& entry =
                            block.entries[entry_index];
                        std::cout << "integrity_block["
                                  << integrity_block_index << "].entry["
                                  << entry_index << "].algorithm: "
                                  << opx::integrity_algorithm_name(
                                         entry.algorithm)
                                  << '\n';
                        std::cout << "integrity_block["
                                  << integrity_block_index << "].entry["
                                  << entry_index << "].payload_offset: "
                                  << entry.payload_offset << '\n';
                        std::cout << "integrity_block["
                                  << integrity_block_index << "].entry["
                                  << entry_index << "].payload_size: "
                                  << entry.payload_size << '\n';
                        std::cout << "integrity_block["
                                  << integrity_block_index << "].entry["
                                  << entry_index << "].checksum: 0x"
                                  << std::hex << std::setw(8)
                                  << std::setfill('0') << entry.checksum
                                  << std::dec << std::setfill(' ') << '\n';
                    }
                    ++integrity_block_index;
                } else if (descriptor.block_type ==
                           opx::block_type_value(
                               opx::BlockType::GeodeticMetadata)) {
                    const std::vector<opx::GeodeticMetadataBlock> blocks =
                        dataset.geodetic_metadata_blocks();
                    const opx::GeodeticMetadataBlock& block =
                        blocks.at(geodetic_block_index);
                    std::cout << "geodetic_metadata_block["
                              << geodetic_block_index << "].version: "
                              << block.version_major << '.'
                              << block.version_minor << '\n';
                    std::cout << "geodetic_metadata_block["
                              << geodetic_block_index
                              << "].record_count: "
                              << block.records.size() << '\n';
                    for (std::size_t record_index = 0;
                         record_index < block.records.size();
                         ++record_index) {
                        const opx::GeodeticMetadataRecord& record =
                            block.records[record_index];
                        std::cout << "geodetic_metadata_block["
                                  << geodetic_block_index << "].record["
                                  << record_index << "].id: "
                                  << record.record_id << '\n';
                        std::cout << "geodetic_metadata_block["
                                  << geodetic_block_index << "].record["
                                  << record_index << "].scope: "
                                  << opx::geodetic_metadata_scope_name(
                                         record.scope)
                                  << '\n';
                        std::cout << "geodetic_metadata_block["
                                  << geodetic_block_index << "].record["
                                  << record_index << "].name: "
                                  << record.name << '\n';
                        if (!record.vertical_datum_name.empty()) {
                            std::cout << "geodetic_metadata_block["
                                      << geodetic_block_index << "].record["
                                      << record_index
                                      << "].vertical_datum_name: "
                                      << record.vertical_datum_name << '\n';
                        }
                        if (!record.geoid_model_name.empty()) {
                            std::cout << "geodetic_metadata_block["
                                      << geodetic_block_index << "].record["
                                      << record_index
                                      << "].geoid_model_name: "
                                      << record.geoid_model_name << '\n';
                        }
                    }
                    ++geodetic_block_index;
                } else if (descriptor.block_type ==
                           opx::block_type_value(opx::BlockType::Quality)) {
                    const std::vector<opx::QualityBlock> blocks =
                        dataset.quality_blocks();
                    const opx::QualityBlock& block =
                        blocks.at(quality_block_index);
                    std::cout << "quality_block[" << quality_block_index
                              << "].version: " << block.version_major << '.'
                              << block.version_minor << '\n';
                    std::cout << "quality_block[" << quality_block_index
                              << "].record_count: "
                              << block.records.size() << '\n';
                    for (std::size_t record_index = 0;
                         record_index < block.records.size();
                         ++record_index) {
                        const opx::QualityRecord& record =
                            block.records[record_index];
                        std::cout << "quality_block[" << quality_block_index
                                  << "].record[" << record_index
                                  << "].target_kind: "
                                  << opx::quality_target_kind_name(
                                         record.target_kind)
                                  << '\n';
                        std::cout << "quality_block[" << quality_block_index
                                  << "].record[" << record_index
                                  << "].covariance_type: "
                                  << opx::covariance_type_name(
                                         record.covariance_type)
                                  << '\n';
                    }
                    ++quality_block_index;
                } else if (descriptor.block_type ==
                           opx::block_type_value(
                               opx::BlockType::SensorObservation)) {
                    const std::vector<opx::SensorObservationBlock> blocks =
                        dataset.sensor_observation_blocks();
                    const opx::SensorObservationBlock& block =
                        blocks.at(sensor_block_index);
                    std::cout << "sensor_observation_block["
                              << sensor_block_index << "].version: "
                              << block.version_major << '.'
                              << block.version_minor << '\n';
                    std::cout << "sensor_observation_block["
                              << sensor_block_index
                              << "].sensor_id: " << block.sensor_id << '\n';
                    std::cout << "sensor_observation_block["
                              << sensor_block_index
                              << "].representation: "
                              << opx::sensor_representation_name(
                                     block.representation)
                              << '\n';
                    std::cout << "sensor_observation_block["
                              << sensor_block_index
                              << "].observation_count: "
                              << block.observation_count << '\n';
                    std::cout << "sensor_observation_block["
                              << sensor_block_index
                              << "].stream_count: "
                              << block.streams.size() << '\n';
                    ++sensor_block_index;
                } else if (descriptor.block_type ==
                           opx::block_type_value(
                               opx::BlockType::SpatialIndex)) {
                    const opx::SpatialIndex& spatial_index =
                        dataset.spatial_index().value();
                    std::cout << "spatial_index.version: "
                              << spatial_index.version_major << '.'
                              << spatial_index.version_minor << '\n';
                    std::cout << "spatial_index.node_count: "
                              << spatial_index.nodes.size() << '\n';
                    std::uint32_t min_lod_level = 0;
                    std::uint32_t max_lod_level = 0;
                    std::uint64_t max_node_point_count = 0;
                    if (!spatial_index.nodes.empty()) {
                        min_lod_level = spatial_index.nodes.front().lod_level;
                        max_lod_level = spatial_index.nodes.front().lod_level;
                        max_node_point_count =
                            spatial_index.nodes.front().point_count;
                    }
                    for (const opx::SpatialNodeDescriptor& node :
                         spatial_index.nodes) {
                        min_lod_level =
                            std::min(min_lod_level, node.lod_level);
                        max_lod_level =
                            std::max(max_lod_level, node.lod_level);
                        max_node_point_count =
                            std::max(max_node_point_count, node.point_count);
                    }
                    std::cout << "spatial_index.min_lod_level: "
                              << min_lod_level << '\n';
                    std::cout << "spatial_index.max_lod_level: "
                              << max_lod_level << '\n';
                    std::cout << "spatial_index.max_node_point_count: "
                              << max_node_point_count << '\n';
                    std::cout << "spatial_index.root_bbox_min: "
                              << vector3_to_string(
                                     spatial_index.root_bbox_min)
                              << '\n';
                    std::cout << "spatial_index.root_bbox_max: "
                              << vector3_to_string(
                                     spatial_index.root_bbox_max)
                              << '\n';
                    std::cout << "spatial_index.lod_levels: "
                              << lod_levels_to_string(spatial_index) << '\n';
                    for (std::size_t node_index = 0;
                         node_index < spatial_index.nodes.size();
                         ++node_index) {
                        const opx::SpatialNodeDescriptor& node =
                            spatial_index.nodes[node_index];
                        std::cout << "spatial_index.node[" << node_index
                                  << "].node_id: " << node.node_id << '\n';
                        std::cout << "spatial_index.node[" << node_index
                                  << "].parent_node_id: "
                                  << node.parent_node_id << '\n';
                        std::cout << "spatial_index.node[" << node_index
                                  << "].lod_level: " << node.lod_level
                                  << '\n';
                        std::cout << "spatial_index.node[" << node_index
                                  << "].bbox_min: "
                                  << vector3_to_string(node.bbox_min) << '\n';
                        std::cout << "spatial_index.node[" << node_index
                                  << "].bbox_max: "
                                  << vector3_to_string(node.bbox_max) << '\n';
                        std::cout << "spatial_index.node[" << node_index
                                  << "].point_count: "
                                  << node.point_count << '\n';
                        std::cout << "spatial_index.node[" << node_index
                                  << "].point_tile_uuid: "
                                  << uuid_to_string(
                                         node.point_tile_block_uuid)
                                  << '\n';
                        std::cout << "spatial_index.node[" << node_index
                                  << "].point_tile_payload_offset: "
                                  << node.point_tile_payload_offset << '\n';
                        std::cout << "spatial_index.node[" << node_index
                                  << "].point_tile_payload_size: "
                                  << node.point_tile_payload_size << '\n';
                    }
                } else if (descriptor.block_type ==
                           opx::block_type_value(opx::BlockType::PointTile)) {
                    const opx::PointTile tile =
                        read_point_tile_metadata_from_file(path, descriptor);
                    std::cout << "point_tile.version: "
                              << tile.version_major << '.'
                              << tile.version_minor << '\n';
                    std::cout << "point_tile.point_count: "
                              << tile.point_count << '\n';
                    std::cout << "point_tile.schema_id: "
                              << tile.schema.schema_id << '\n';
                    std::cout << "point_tile.position_delta_type: "
                              << opx::position_delta_type_name(
                                     tile.position_delta_type)
                              << '\n';
                    std::cout << "point_tile.stream_count: "
                              << tile.declared_stream_count << '\n';
                    for (std::size_t stream_index = 0;
                         stream_index < tile.stream_compression.size();
                         ++stream_index) {
                        const opx::CompressionDescriptor& compression =
                            tile.stream_compression[stream_index];
                        std::cout << "point_tile.stream[" << stream_index
                                  << "].compression: "
                                  << opx::codec_name(compression.codec)
                                  << '\n';
                        std::cout << "point_tile.stream[" << stream_index
                                  << "].uncompressed_size: "
                                  << compression.uncompressed_size << '\n';
                        std::cout << "point_tile.stream[" << stream_index
                                  << "].compressed_size: "
                                  << compression.compressed_size << '\n';
                    }
                    std::cout << "point_tile.tile_origin: "
                              << vector3_to_string(tile.tile_origin) << '\n';
                    std::cout << "point_tile.bbox_min_delta: "
                              << vector3_to_string(tile.tile_bbox_min_delta)
                              << '\n';
                    std::cout << "point_tile.bbox_max_delta: "
                              << vector3_to_string(tile.tile_bbox_max_delta)
                              << '\n';
                    std::cout << "point_tile.attribute_count: "
                              << tile.schema.attributes.size() << '\n';
                    for (std::size_t attribute_index = 0;
                         attribute_index < tile.schema.attributes.size();
                         ++attribute_index) {
                        const opx::AttributeDescriptor& attribute =
                            tile.schema.attributes[attribute_index];
                        std::cout << "point_tile.attribute["
                                  << attribute_index << "].name: "
                                  << attribute.name << '\n';
                        std::cout << "point_tile.attribute["
                                  << attribute_index << "].type: "
                                  << opx::attribute_type_name(attribute.type)
                                  << '\n';
                        std::cout << "point_tile.attribute["
                                  << attribute_index
                                  << "].component_count: "
                                  << attribute.component_count << '\n';
                        if (!attribute.unit.empty()) {
                            std::cout << "point_tile.attribute["
                                      << attribute_index << "].unit: "
                                      << attribute.unit << '\n';
                        }
                        std::cout << "point_tile.attribute["
                                  << attribute_index << "].scale: "
                                  << attribute.scale.numerator << '/'
                                  << attribute.scale.denominator << '\n';
                    }
                }
            }
        }
    } catch (const std::exception& error) {
        std::cerr << "opx-info: " << error.what() << '\n';
        return 1;
    }

    return 0;
}
