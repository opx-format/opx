#include <opx/opx.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

struct TestContext {
    int failures = 0;

    void expect(bool condition, const char* message) {
        if (!condition) {
            std::cerr << "FAIL: " << message << '\n';
            ++failures;
        }
    }
};

std::filesystem::path test_path(const std::string& name) {
    return std::filesystem::current_path() / name;
}

std::uint64_t align_up_to_8(std::uint64_t value) {
    return ((value + 7U) / 8U) * static_cast<std::uint64_t>(8U);
}

void write_zero_padding_to(std::ostream& output,
                           std::uint64_t current_offset,
                           std::uint64_t target_offset) {
    if (target_offset < current_offset) {
        throw std::runtime_error("test fixture offsets are inconsistent");
    }

    const std::array<char, 8> padding{};
    std::uint64_t remaining = target_offset - current_offset;
    while (remaining != 0) {
        const std::size_t chunk = static_cast<std::size_t>(
            std::min<std::uint64_t>(remaining, padding.size()));
        opx::io::write_bytes(output, padding.data(), chunk);
        remaining -= chunk;
    }
}

opx::CrsBlock make_test_crs() {
    opx::CrsBlock crs;
    crs.local_engineering_crs_name = "OPX dataset test CRS";
    crs.coordinate_model.unit_name = "integer_unit";
    crs.coordinate_model.scale_x = opx::RationalScale{1, 1};
    crs.coordinate_model.scale_y = opx::RationalScale{1, 1};
    crs.coordinate_model.scale_z = opx::RationalScale{1, 1};
    return crs;
}

opx::DatasetBuilderOptions make_builder_options(
    const std::filesystem::path& path) {
    opx::DatasetBuilderOptions options;
    options.output_path = path;
    options.tiles_per_axis = 2;
    options.crs = make_test_crs();
    options.metadata_json = "{ \"test\": \"dataset\" }\n";
    return options;
}

std::vector<opx::BuildPoint> make_grid_points() {
    std::vector<opx::BuildPoint> points;
    for (std::int64_t z = 0; z < 2; ++z) {
        for (std::int64_t y = 0; y < 2; ++y) {
            for (std::int64_t x = 0; x < 2; ++x) {
                opx::BuildPoint point;
                point.x = x * 1000 + y * 10 + z;
                point.y = y * 1000 + x * 10 + z;
                point.z = z * 1000 + x + y;
                point.classification = static_cast<std::uint8_t>(2 + x + y);
                point.intensity =
                    static_cast<std::uint16_t>(100 + x + y * 10 + z * 20);
                points.push_back(point);
            }
        }
    }
    return points;
}

void write_synthetic_dataset(const std::filesystem::path& path) {
    std::filesystem::remove(path);
    opx::DatasetBuilder builder(make_builder_options(path));
    builder.add_points(make_grid_points());
    (void)builder.write();
}

void assign_uuid(opx::BlockDescriptor& descriptor,
                 std::uint8_t prefix) noexcept {
    for (std::size_t i = 0; i < sizeof(descriptor.uuid); ++i) {
        descriptor.uuid[i] = static_cast<std::uint8_t>(prefix + i);
    }
}

void write_dataset_without_spatial_index(const std::filesystem::path& path) {
    std::filesystem::remove(path);

    const opx::CrsBlock crs = make_test_crs();
    opx::MetadataBlock metadata;
    metadata.set_string("format.name", "OPX");
    metadata.set_string("test.name", "no-spatial-index");

    const std::uint64_t root_directory_offset =
        opx::kSuperblockSerializedSize;
    const std::uint64_t crs_payload_offset =
        root_directory_offset + opx::root_directory_serialized_size(2);
    const std::uint64_t crs_payload_size = opx::crs_block_serialized_size(crs);
    const std::uint64_t metadata_payload_offset =
        align_up_to_8(crs_payload_offset + crs_payload_size);
    const std::uint64_t metadata_payload_size =
        opx::metadata_block_serialized_size(metadata);
    const std::uint64_t file_size =
        metadata_payload_offset + metadata_payload_size;

    opx::OpxSuperblock superblock = opx::make_default_superblock(file_size);
    superblock.root_directory_offset = root_directory_offset;
    superblock.metadata_offset = metadata_payload_offset;
    superblock.feature_flags = opx::kFeatureRequiresMetadataBlock |
                               opx::kFeatureRequiresCrsBlock;

    opx::RootDirectory directory;
    opx::BlockDescriptor crs_descriptor = opx::make_block_descriptor(
        opx::BlockType::Crs,
        crs_payload_offset,
        crs_payload_size,
        opx::kBlockFlagRequired);
    assign_uuid(crs_descriptor, 0xA0U);
    directory.descriptors.push_back(crs_descriptor);

    opx::BlockDescriptor metadata_descriptor = opx::make_block_descriptor(
        opx::BlockType::Metadata,
        metadata_payload_offset,
        metadata_payload_size,
        opx::kBlockFlagRequired);
    assign_uuid(metadata_descriptor, 0xB0U);
    directory.descriptors.push_back(metadata_descriptor);

    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        throw std::runtime_error("failed to create no-spatial test dataset");
    }

    opx::write_superblock(output, superblock);
    opx::write_root_directory(output, directory);
    write_zero_padding_to(output,
                          root_directory_offset +
                              opx::root_directory_serialized_size(directory),
                          crs_payload_offset);
    opx::write_crs_block(output, crs);
    write_zero_padding_to(output,
                          crs_payload_offset + crs_payload_size,
                          metadata_payload_offset);
    opx::write_metadata_block(output, metadata);
}

std::array<std::uint8_t, 16> uuid_to_array(const std::uint8_t uuid[16]) {
    std::array<std::uint8_t, 16> value{};
    std::copy(uuid, uuid + value.size(), value.begin());
    return value;
}

void test_open_valid_synthetic_dataset(TestContext& context) {
    const std::filesystem::path path = test_path("opx-dataset-open.opx");
    write_synthetic_dataset(path);

    const opx::Dataset dataset = opx::open_dataset(path);
    context.expect(dataset.superblock().root_directory_offset != 0,
                   "Dataset exposes Superblock");
    context.expect(dataset.root_directory().descriptors.size() == 11,
                   "Dataset exposes RootDirectory descriptors");
    context.expect(dataset.point_tile_blocks().size() == 8,
                   "Dataset indexes all PointTile descriptors");
    std::filesystem::remove(path);
}

void test_read_crs_through_dataset(TestContext& context) {
    const std::filesystem::path path = test_path("opx-dataset-crs.opx");
    write_synthetic_dataset(path);

    const opx::Dataset dataset = opx::open_dataset(path);
    context.expect(dataset.crs().has_value(), "Dataset reads CRS block");
    context.expect(dataset.crs() &&
                       dataset.crs()->local_engineering_crs_name ==
                           "OPX dataset test CRS",
                   "Dataset CRS content is available");
    std::filesystem::remove(path);
}

void test_read_spatial_index_through_dataset(TestContext& context) {
    const std::filesystem::path path = test_path("opx-dataset-index.opx");
    write_synthetic_dataset(path);

    const opx::Dataset dataset = opx::open_dataset(path);
    context.expect(dataset.spatial_index().has_value(),
                   "Dataset reads SpatialIndex block");
    context.expect(dataset.spatial_index() &&
                       dataset.spatial_index()->nodes.size() == 8,
                   "Dataset SpatialIndex contains expected nodes");
    std::filesystem::remove(path);
}

void test_query_returns_expected_tile_count(TestContext& context) {
    const std::filesystem::path path = test_path("opx-dataset-query.opx");
    write_synthetic_dataset(path);

    const opx::Dataset dataset = opx::open_dataset(path);
    const opx::SpatialIndex& index = dataset.spatial_index().value();
    const std::vector<opx::SpatialNodeDescriptor> nodes =
        dataset.query_tiles(opx::Box3i{index.root_bbox_min,
                                       index.root_bbox_max});
    context.expect(nodes.size() == 8,
                   "Dataset query returns all intersecting tiles");
    std::filesystem::remove(path);
}

void test_read_tile_by_spatial_node(TestContext& context) {
    const std::filesystem::path path =
        test_path("opx-dataset-read-node.opx");
    write_synthetic_dataset(path);

    const opx::Dataset dataset = opx::open_dataset(path);
    const opx::SpatialNodeDescriptor node =
        dataset.spatial_index()->nodes.front();
    const opx::PointTile tile = dataset.read_point_tile(node);
    context.expect(tile.point_count == node.point_count,
                   "Dataset reads PointTile by SpatialNodeDescriptor");
    std::filesystem::remove(path);
}

void test_read_tile_by_uuid(TestContext& context) {
    const std::filesystem::path path =
        test_path("opx-dataset-read-uuid.opx");
    write_synthetic_dataset(path);

    const opx::Dataset dataset = opx::open_dataset(path);
    const opx::BlockDescriptor descriptor =
        dataset.point_tile_blocks().front();
    const opx::PointTile tile =
        dataset.read_point_tile_by_uuid(uuid_to_array(descriptor.uuid));
    context.expect(tile.point_count != 0,
                   "Dataset reads PointTile by UUID");
    std::filesystem::remove(path);
}

void test_invalid_uuid_fails_cleanly(TestContext& context) {
    const std::filesystem::path path =
        test_path("opx-dataset-invalid-uuid.opx");
    write_synthetic_dataset(path);

    const opx::Dataset dataset = opx::open_dataset(path);
    std::array<std::uint8_t, 16> uuid{};
    uuid.fill(0xEEU);

    bool threw = false;
    try {
        (void)dataset.read_point_tile_by_uuid(uuid);
    } catch (const opx::DatasetError&) {
        threw = true;
    }
    context.expect(threw, "Invalid PointTile UUID fails with DatasetError");
    std::filesystem::remove(path);
}

void test_dataset_without_spatial_index_query_fails_cleanly(
    TestContext& context) {
    const std::filesystem::path path =
        test_path("opx-dataset-no-spatial.opx");
    write_dataset_without_spatial_index(path);

    const opx::Dataset dataset = opx::open_dataset(path);
    bool threw = false;
    try {
        (void)dataset.query_tiles(
            opx::Box3i{opx::IntVector3{0, 0, 0},
                       opx::IntVector3{1, 1, 1}});
    } catch (const opx::DatasetError&) {
        threw = true;
    }
    context.expect(threw,
                   "Dataset query without SpatialIndex fails with DatasetError");
    std::filesystem::remove(path);
}

} // namespace

int main() {
    TestContext context;

    try {
        test_open_valid_synthetic_dataset(context);
        test_read_crs_through_dataset(context);
        test_read_spatial_index_through_dataset(context);
        test_query_returns_expected_tile_count(context);
        test_read_tile_by_spatial_node(context);
        test_read_tile_by_uuid(context);
        test_invalid_uuid_fails_cleanly(context);
        test_dataset_without_spatial_index_query_fails_cleanly(context);
    } catch (const std::exception& error) {
        std::cerr << "Unhandled exception: " << error.what() << '\n';
        return 1;
    }

    if (context.failures != 0) {
        std::cerr << context.failures << " test failure(s)\n";
        return 1;
    }

    std::cout << "All Dataset tests passed\n";
    return 0;
}
