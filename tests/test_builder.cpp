#include <opx/opx.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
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

opx::DatasetBuilderOptions make_options(const std::filesystem::path& path,
                                        std::uint32_t tiles_per_axis) {
    opx::DatasetBuilderOptions options;
    options.output_path = path;
    options.tiles_per_axis = tiles_per_axis;
    options.crs.local_engineering_crs_name = "OPX builder test CRS";
    options.crs.coordinate_model.unit_name = "integer_unit";
    options.crs.coordinate_model.scale_x = opx::RationalScale{1, 1};
    options.crs.coordinate_model.scale_y = opx::RationalScale{1, 1};
    options.crs.coordinate_model.scale_z = opx::RationalScale{1, 1};
    options.metadata_json = "{ \"test\": \"builder\" }\n";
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
                point.red = static_cast<std::uint16_t>(1000 + x);
                point.green = static_cast<std::uint16_t>(2000 + y);
                point.blue = static_cast<std::uint16_t>(3000 + z);
                points.push_back(point);
            }
        }
    }
    return points;
}

std::vector<opx::BuildPoint> make_octree_points(std::uint64_t count = 32) {
    std::vector<opx::BuildPoint> points;
    points.reserve(static_cast<std::size_t>(count));
    for (std::uint64_t i = 0; i < count; ++i) {
        opx::BuildPoint point;
        point.x = static_cast<std::int64_t>(i * 1000U);
        point.y = static_cast<std::int64_t>((i % 4U) * 1000U);
        point.z = static_cast<std::int64_t>((i % 2U) * 1000U);
        point.classification = static_cast<std::uint8_t>(2U + (i % 5U));
        point.intensity = static_cast<std::uint16_t>(100U + i);
        points.push_back(point);
    }
    return points;
}

std::vector<unsigned char> read_binary_file(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    return std::vector<unsigned char>(
        std::istreambuf_iterator<char>(input),
        std::istreambuf_iterator<char>());
}

const opx::BlockDescriptor* find_descriptor(
    const opx::RootDirectory& directory,
    opx::BlockType type) {
    const std::uint32_t type_value = opx::block_type_value(type);
    const auto found = std::find_if(
        directory.descriptors.begin(), directory.descriptors.end(),
        [type_value](const opx::BlockDescriptor& descriptor) {
            return descriptor.block_type == type_value;
        });
    return found == directory.descriptors.end() ? nullptr : &*found;
}

std::vector<const opx::BlockDescriptor*> find_point_tile_descriptors(
    const opx::RootDirectory& directory) {
    std::vector<const opx::BlockDescriptor*> descriptors;
    for (const opx::BlockDescriptor& descriptor : directory.descriptors) {
        if (descriptor.block_type ==
            opx::block_type_value(opx::BlockType::PointTile)) {
            descriptors.push_back(&descriptor);
        }
    }
    return descriptors;
}

bool descriptor_uuid_equal(const opx::BlockDescriptor& descriptor,
                           const std::uint8_t uuid[16]) {
    return std::equal(descriptor.uuid, descriptor.uuid + 16, uuid);
}

opx::ValidationResult validate_generated_file(
    const std::filesystem::path& path) {
    const opx::OpxSuperblock superblock = opx::read_superblock_file(path);
    const opx::RootDirectory directory = opx::read_root_directory_file(
        path, superblock.root_directory_offset);
    const std::uint64_t actual_file_size =
        static_cast<std::uint64_t>(std::filesystem::file_size(path));

    opx::ValidationResult result;
    result.merge(opx::validate_superblock(superblock, actual_file_size));
    result.merge(opx::validate_root_directory(
        directory, superblock, superblock.root_directory_offset));

    for (const opx::BlockDescriptor& descriptor : directory.descriptors) {
        if (descriptor.block_type ==
            opx::block_type_value(opx::BlockType::Crs)) {
            result.merge(opx::validate_crs_block(
                opx::read_crs_block_file(path, descriptor)));
        } else if (descriptor.block_type ==
                   opx::block_type_value(opx::BlockType::Metadata)) {
            result.merge(opx::validate_metadata_block(
                opx::read_metadata_block_file(path, descriptor)));
        } else if (descriptor.block_type ==
                   opx::block_type_value(opx::BlockType::SpatialIndex)) {
            result.merge(opx::validate_spatial_index(
                opx::read_spatial_index_file(path, descriptor),
                &directory,
                actual_file_size));
        } else if (descriptor.block_type ==
                   opx::block_type_value(opx::BlockType::PointTile)) {
            result.merge(opx::validate_point_tile(
                opx::read_point_tile_file(path, descriptor)));
        }
    }

    return result;
}

opx::DatasetBuildResult write_builder_file(
    const std::filesystem::path& path,
    std::uint32_t tiles_per_axis,
    const std::vector<opx::BuildPoint>& points) {
    std::filesystem::remove(path);
    opx::DatasetBuilder builder(make_options(path, tiles_per_axis));
    builder.add_points(points);
    return builder.write();
}

opx::DatasetBuildResult write_octree_file(
    const std::filesystem::path& path,
    const std::vector<opx::BuildPoint>& points,
    std::uint64_t max_points_per_tile = 4,
    std::uint32_t max_octree_depth = 8,
    bool with_lod = false) {
    std::filesystem::remove(path);
    opx::DatasetBuilderOptions options = make_options(path, 1);
    options.tiling_mode = opx::TilingMode::AdaptiveOctree;
    options.max_points_per_tile = max_points_per_tile;
    options.max_octree_depth = max_octree_depth;
    options.with_lod = with_lod;
    opx::DatasetBuilder builder(options);
    builder.add_points(points);
    return builder.write();
}

opx::StagedPointTilePayload stage_point_tile(
    const std::filesystem::path& path,
    const std::vector<opx::BuildPoint>& points,
    const opx::AttributeSchema& schema) {
    const opx::PointTile tile =
        opx::make_point_tile_for_points(points, schema);
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    opx::write_point_tile(output, tile);
    output.close();
    if (!output) {
        throw std::runtime_error("Failed to stage builder test PointTile.");
    }
    return opx::StagedPointTilePayload{
        path,
        tile.point_count,
        opx::IntVector3{
            tile.tile_origin.x + tile.tile_bbox_min_delta.x,
            tile.tile_origin.y + tile.tile_bbox_min_delta.y,
            tile.tile_origin.z + tile.tile_bbox_min_delta.z},
        opx::IntVector3{
            tile.tile_origin.x + tile.tile_bbox_max_delta.x,
            tile.tile_origin.y + tile.tile_bbox_max_delta.y,
            tile.tile_origin.z + tile.tile_bbox_max_delta.z},
        0};
}

void test_builder_creates_valid_file(TestContext& context) {
    const std::filesystem::path path =
        test_path("opx-builder-valid.opx");
    const opx::DatasetBuildResult result =
        write_builder_file(path, 2, make_grid_points());

    context.expect(result.file_size ==
                       static_cast<std::uint64_t>(
                           std::filesystem::file_size(path)),
                   "builder reports the written file size");
    context.expect(validate_generated_file(path).ok(),
                   "builder output validates");
    std::filesystem::remove(path);
}

void test_builder_creates_multiple_tiles(TestContext& context) {
    const std::filesystem::path path =
        test_path("opx-builder-multiple.opx");
    const opx::DatasetBuildResult result =
        write_builder_file(path, 2, make_grid_points());

    context.expect(result.point_tile_descriptors.size() > 1,
                   "builder creates more than one point tile");
    context.expect(result.spatial_index.nodes.size() ==
                       result.point_tile_descriptors.size(),
                   "builder creates one spatial node per point tile");
    std::filesystem::remove(path);
}

void test_builder_selects_compact_position_deltas(TestContext& context) {
    std::vector<opx::BuildPoint> compact(2);
    compact[1].x = 1'000;
    compact[1].y = 2'000;
    compact[1].z = 3'000;
    const opx::AttributeSchema compact_schema =
        opx::make_attribute_schema_for_points(compact);
    const opx::PointTile compact_tile =
        opx::make_point_tile_for_points(compact, compact_schema);
    context.expect(
        compact_tile.position_delta_type == opx::PositionDeltaType::Int32,
        "builder uses Int32 deltas when the tile extent fits");
    context.expect(compact_tile.positions.x_i32.size() == compact.size() &&
                       compact_tile.positions.x_i64.empty(),
                   "compact tile stores only Int32 positions");

    std::vector<opx::BuildPoint> wide(2);
    wide[1].x =
        static_cast<std::int64_t>(std::numeric_limits<std::int32_t>::max()) +
        1;
    const opx::AttributeSchema wide_schema =
        opx::make_attribute_schema_for_points(wide);
    const opx::PointTile wide_tile =
        opx::make_point_tile_for_points(wide, wide_schema);
    context.expect(
        wide_tile.position_delta_type == opx::PositionDeltaType::Int64,
        "builder retains Int64 deltas when any tile extent is too wide");
    context.expect(wide_tile.positions.x_i64.size() == wide.size() &&
                       wide_tile.positions.x_i32.empty(),
                   "wide tile stores only Int64 positions");
}

void test_spatial_index_references_all_tile_blocks(TestContext& context) {
    const std::filesystem::path path =
        test_path("opx-builder-references.opx");
    const opx::DatasetBuildResult result =
        write_builder_file(path, 2, make_grid_points());

    for (const opx::SpatialNodeDescriptor& node :
         result.spatial_index.nodes) {
        const bool found = std::any_of(
            result.point_tile_descriptors.begin(),
            result.point_tile_descriptors.end(),
            [&node](const opx::BlockDescriptor& descriptor) {
                return descriptor.payload_offset ==
                           node.point_tile_payload_offset &&
                       descriptor.payload_size ==
                           node.point_tile_payload_size &&
                       descriptor_uuid_equal(descriptor,
                                             node.point_tile_block_uuid);
            });
        context.expect(found, "spatial node references a PointTile block");
    }
    std::filesystem::remove(path);
}

void test_query_bbox_returns_subset(TestContext& context) {
    const std::filesystem::path path =
        test_path("opx-builder-query.opx");
    const opx::DatasetBuildResult result =
        write_builder_file(path, 2, make_grid_points());

    const opx::SpatialNodeDescriptor& first = result.spatial_index.nodes[0];
    const auto hits =
        result.spatial_index.query_box(first.bbox_min, first.bbox_max);
    context.expect(!hits.empty(), "query returns the matching tile");
    context.expect(hits.size() < result.spatial_index.nodes.size(),
                   "query excludes at least one non-overlapping tile");
    std::filesystem::remove(path);
}

void test_root_bbox_covers_all_points(TestContext& context) {
    const std::vector<opx::BuildPoint> points = make_grid_points();
    const std::filesystem::path path =
        test_path("opx-builder-root-bbox.opx");
    const opx::DatasetBuildResult result = write_builder_file(path, 2, points);

    for (const opx::BuildPoint& point : points) {
        context.expect(point.x >= result.spatial_index.root_bbox_min.x &&
                           point.x <= result.spatial_index.root_bbox_max.x,
                       "root bbox covers point x");
        context.expect(point.y >= result.spatial_index.root_bbox_min.y &&
                           point.y <= result.spatial_index.root_bbox_max.y,
                       "root bbox covers point y");
        context.expect(point.z >= result.spatial_index.root_bbox_min.z &&
                           point.z <= result.spatial_index.root_bbox_max.z,
                       "root bbox covers point z");
    }
    std::filesystem::remove(path);
}

void test_tile_bbox_covers_tile_points(TestContext& context) {
    const std::filesystem::path path =
        test_path("opx-builder-tile-bbox.opx");
    (void)write_builder_file(path, 2, make_grid_points());

    const opx::OpxSuperblock superblock = opx::read_superblock_file(path);
    const opx::RootDirectory directory = opx::read_root_directory_file(
        path, superblock.root_directory_offset);
    const auto descriptors = find_point_tile_descriptors(directory);

    for (const opx::BlockDescriptor* descriptor : descriptors) {
        const opx::PointTile tile = opx::read_point_tile_file(
            path, *descriptor);
        for (std::size_t i = 0;
             i < static_cast<std::size_t>(tile.point_count);
             ++i) {
            const std::int64_t delta_x =
                tile.position_delta_type == opx::PositionDeltaType::Int32
                    ? tile.positions.x_i32[i]
                    : tile.positions.x_i64[i];
            const std::int64_t delta_y =
                tile.position_delta_type == opx::PositionDeltaType::Int32
                    ? tile.positions.y_i32[i]
                    : tile.positions.y_i64[i];
            const std::int64_t delta_z =
                tile.position_delta_type == opx::PositionDeltaType::Int32
                    ? tile.positions.z_i32[i]
                    : tile.positions.z_i64[i];
            const std::int64_t x =
                tile.tile_origin.x + delta_x;
            const std::int64_t y =
                tile.tile_origin.y + delta_y;
            const std::int64_t z =
                tile.tile_origin.z + delta_z;

            context.expect(
                x >= tile.tile_origin.x + tile.tile_bbox_min_delta.x &&
                    x <= tile.tile_origin.x + tile.tile_bbox_max_delta.x,
                "tile bbox covers point x");
            context.expect(
                y >= tile.tile_origin.y + tile.tile_bbox_min_delta.y &&
                    y <= tile.tile_origin.y + tile.tile_bbox_max_delta.y,
                "tile bbox covers point y");
            context.expect(
                z >= tile.tile_origin.z + tile.tile_bbox_min_delta.z &&
                    z <= tile.tile_origin.z + tile.tile_bbox_max_delta.z,
                "tile bbox covers point z");
        }
    }
    std::filesystem::remove(path);
}

void test_generated_file_has_expected_blocks(TestContext& context) {
    const std::filesystem::path path =
        test_path("opx-builder-blocks.opx");
    (void)write_builder_file(path, 2, make_grid_points());

    const opx::OpxSuperblock superblock = opx::read_superblock_file(path);
    const opx::RootDirectory directory = opx::read_root_directory_file(
        path, superblock.root_directory_offset);

    context.expect(find_descriptor(directory, opx::BlockType::Crs) != nullptr,
                   "builder writes a CRS block");
    context.expect(find_descriptor(directory, opx::BlockType::SpatialIndex) !=
                       nullptr,
                   "builder writes a SpatialIndex block");
    context.expect(find_descriptor(directory, opx::BlockType::Metadata) !=
                       nullptr,
                   "builder writes a Metadata block");
    context.expect(!find_point_tile_descriptors(directory).empty(),
                   "builder writes PointTile blocks");
    context.expect((superblock.feature_flags &
                    opx::kFeatureRequiresSpatialIndexBlock) != 0,
                   "builder marks SpatialIndex as required");
    std::filesystem::remove(path);
}

void test_zero_points_fails_gracefully(TestContext& context) {
    const std::filesystem::path path =
        test_path("opx-builder-zero.opx");
    std::filesystem::remove(path);
    opx::DatasetBuilder builder(make_options(path, 1));

    bool threw = false;
    try {
        (void)builder.write();
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    context.expect(threw, "zero points fail with an invalid_argument");
}

void test_invalid_tile_count_fails_gracefully(TestContext& context) {
    const std::filesystem::path path =
        test_path("opx-builder-invalid-tiles.opx");
    std::filesystem::remove(path);
    opx::DatasetBuilder builder(make_options(path, 0));
    builder.add_point(make_grid_points().front());

    bool threw = false;
    try {
        (void)builder.write();
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    context.expect(threw, "invalid tile count fails with invalid_argument");
}

void test_adaptive_octree_creates_valid_file(TestContext& context) {
    const std::filesystem::path path =
        test_path("opx-builder-octree-valid.opx");
    const opx::DatasetBuildResult result =
        write_octree_file(path, make_octree_points(), 4, 8);

    context.expect(!result.point_tile_descriptors.empty(),
                   "adaptive octree creates PointTile blocks");
    context.expect(validate_generated_file(path).ok(),
                   "adaptive octree output validates");
    std::filesystem::remove(path);
}

void test_adaptive_octree_respects_point_budget(TestContext& context) {
    const std::filesystem::path path =
        test_path("opx-builder-octree-budget.opx");
    const opx::DatasetBuildResult result =
        write_octree_file(path, make_octree_points(), 2, 8);

    for (const opx::SpatialNodeDescriptor& node :
         result.spatial_index.nodes) {
        context.expect(node.point_count <= 2,
                       "adaptive octree leaf respects max_points_per_tile");
    }
    std::filesystem::remove(path);
}

void test_adaptive_octree_respects_max_depth(TestContext& context) {
    const std::filesystem::path path =
        test_path("opx-builder-octree-depth.opx");
    const opx::DatasetBuildResult result =
        write_octree_file(path, make_octree_points(), 1, 1);

    bool found_budget_limited_leaf = false;
    for (const opx::SpatialNodeDescriptor& node :
         result.spatial_index.nodes) {
        context.expect(node.lod_level <= 1,
                       "adaptive octree leaf depth is capped");
        if (node.point_count > 1) {
            found_budget_limited_leaf = true;
        }
    }
    context.expect(found_budget_limited_leaf,
                   "max depth can stop before point budget is reached");
    std::filesystem::remove(path);
}

void test_adaptive_octree_is_deterministic(TestContext& context) {
    const std::filesystem::path first =
        test_path("opx-builder-octree-deterministic-a.opx");
    const std::filesystem::path second =
        test_path("opx-builder-octree-deterministic-b.opx");
    const std::vector<opx::BuildPoint> points = make_octree_points();
    (void)write_octree_file(first, points, 3, 8, true);
    (void)write_octree_file(second, points, 3, 8, true);

    context.expect(read_binary_file(first) == read_binary_file(second),
                   "adaptive octree output is deterministic");
    std::filesystem::remove(first);
    std::filesystem::remove(second);
}

void test_octree_query_bbox_works(TestContext& context) {
    const std::filesystem::path path =
        test_path("opx-builder-octree-query.opx");
    (void)write_octree_file(path, make_octree_points(), 4, 8);

    const opx::Dataset dataset = opx::open_dataset(path);
    const std::uint64_t count = dataset.count_points(
        opx::Box3i{opx::IntVector3{0, 0, 0},
                   opx::IntVector3{8000, 3000, 1000}});
    context.expect(count > 0 && count < make_octree_points().size(),
                   "octree dataset query returns a point subset");
    std::filesystem::remove(path);
}

void test_lod_generation_works_with_octree(TestContext& context) {
    const std::filesystem::path path =
        test_path("opx-builder-octree-lod.opx");
    const std::vector<opx::BuildPoint> points = make_octree_points(16);
    const opx::DatasetBuildResult result =
        write_octree_file(path, points, 100, 8, true);

    const opx::Dataset dataset = opx::open_dataset(path);
    opx::QueryOptions options;
    options.lod_mode = opx::LodMode::Coarse;
    options.requested_lod_level = 1;
    const std::uint64_t coarse_count = dataset.count_points(
        opx::Box3i{opx::IntVector3{0, 0, 0},
                   opx::IntVector3{100000, 100000, 100000}},
        options);

    context.expect(!result.lod_summary.summaries.empty(),
                   "adaptive octree can write LOD summaries");
    context.expect(coarse_count > 0 &&
                       coarse_count <= static_cast<std::uint64_t>(points.size()),
                   "adaptive octree LOD query returns sampled points");
    context.expect(coarse_count < static_cast<std::uint64_t>(points.size()),
                   "adaptive octree LOD query can reduce point count");
    std::filesystem::remove(path);
}

void test_builder_consumes_staged_point_tiles(TestContext& context) {
    const std::filesystem::path output_path =
        test_path("opx-builder-staged.opx");
    const std::filesystem::path first_path =
        test_path("opx-builder-staged-1.opxtile");
    const std::filesystem::path second_path =
        test_path("opx-builder-staged-2.opxtile");
    std::filesystem::remove(output_path);
    std::filesystem::remove(first_path);
    std::filesystem::remove(second_path);

    const std::vector<opx::BuildPoint> all_points = make_grid_points();
    const opx::AttributeSchema schema =
        opx::make_attribute_schema_for_points(all_points);
    const std::vector<opx::BuildPoint> first(all_points.begin(),
                                             all_points.begin() + 4);
    const std::vector<opx::BuildPoint> second(all_points.begin() + 4,
                                              all_points.end());

    opx::DatasetBuilderOptions options = make_options(output_path, 1);
    options.with_lod = true;
    options.with_integrity = true;
    options.layout_profile = opx::LayoutProfile::CloudOptimized;
    opx::DatasetBuilder builder(options);
    builder.add_staged_point_tile(stage_point_tile(first_path, first, schema));
    builder.add_staged_point_tile(stage_point_tile(second_path, second, schema));
    const opx::DatasetBuildResult result = builder.write();

    context.expect(result.point_count == all_points.size(),
                   "staged builder preserves total point count");
    context.expect(result.point_tile_descriptors.size() == 2,
                   "staged builder writes every PointTile payload");
    context.expect(result.spatial_index.nodes.size() == 2,
                   "staged builder indexes every PointTile payload");
    context.expect(!result.lod_summary.summaries.empty(),
                   "staged builder generates LOD summaries");
    context.expect(result.integrity.entries.size() == 6,
                   "staged builder hashes all non-Integrity blocks");
    bool checksums_match = true;
    for (const opx::IntegrityEntry& entry : result.integrity.entries) {
        std::ifstream input(output_path, std::ios::binary);
        input.seekg(static_cast<std::streamoff>(entry.payload_offset));
        checksums_match = checksums_match && input &&
            opx::crc32_stream(input, entry.payload_size) == entry.checksum;
    }
    context.expect(checksums_match,
                   "staged builder Integrity CRCs match written payloads");
    context.expect(validate_generated_file(output_path).ok(),
                   "staged builder output validates");
    context.expect(!std::filesystem::exists(first_path) &&
                       !std::filesystem::exists(second_path),
                   "staged builder consumes copied payload files");
    std::filesystem::remove(output_path);
}

void test_builder_rejects_staged_point_count_mismatch(TestContext& context) {
    const std::filesystem::path output_path =
        test_path("opx-builder-staged-invalid.opx");
    const std::filesystem::path tile_path =
        test_path("opx-builder-staged-invalid.opxtile");
    std::filesystem::remove(output_path);
    std::filesystem::remove(tile_path);

    const std::vector<opx::BuildPoint> points = make_grid_points();
    const opx::AttributeSchema schema =
        opx::make_attribute_schema_for_points(points);
    opx::StagedPointTilePayload staged =
        stage_point_tile(tile_path, points, schema);
    ++staged.point_count;

    opx::DatasetBuilder builder(make_options(output_path, 1));
    builder.add_staged_point_tile(std::move(staged));
    bool threw = false;
    try {
        (void)builder.write();
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    context.expect(threw,
                   "staged builder rejects a mismatched point count");
    context.expect(!std::filesystem::exists(output_path),
                   "invalid staged input does not create an OPX file");
    std::filesystem::remove(tile_path);
}

void test_builder_honors_cancellation(TestContext& context) {
    const std::filesystem::path output_path =
        test_path("opx-builder-cancelled.opx");
    std::filesystem::remove(output_path);
    opx::DatasetBuilderOptions options = make_options(output_path, 1);
    options.cancellation_requested = [] { return true; };
    opx::DatasetBuilder builder(std::move(options));
    builder.add_points(make_grid_points());
    bool cancelled = false;
    try {
        (void)builder.write();
    } catch (const opx::ImportCancelledError&) {
        cancelled = true;
    }
    context.expect(cancelled, "DatasetBuilder honors cancellation callback");
    context.expect(!std::filesystem::exists(output_path),
                   "cancelled DatasetBuilder does not create output");
}

} // namespace

int main() {
    TestContext context;

    try {
        test_builder_creates_valid_file(context);
        test_builder_creates_multiple_tiles(context);
        test_builder_selects_compact_position_deltas(context);
        test_spatial_index_references_all_tile_blocks(context);
        test_query_bbox_returns_subset(context);
        test_root_bbox_covers_all_points(context);
        test_tile_bbox_covers_tile_points(context);
        test_generated_file_has_expected_blocks(context);
        test_zero_points_fails_gracefully(context);
        test_invalid_tile_count_fails_gracefully(context);
        test_adaptive_octree_creates_valid_file(context);
        test_adaptive_octree_respects_point_budget(context);
        test_adaptive_octree_respects_max_depth(context);
        test_adaptive_octree_is_deterministic(context);
        test_octree_query_bbox_works(context);
        test_lod_generation_works_with_octree(context);
        test_builder_consumes_staged_point_tiles(context);
        test_builder_rejects_staged_point_count_mismatch(context);
        test_builder_honors_cancellation(context);
    } catch (const std::exception& error) {
        std::cerr << "Unhandled exception: " << error.what() << '\n';
        return 1;
    }

    if (context.failures != 0) {
        std::cerr << context.failures << " test failure(s)\n";
        return 1;
    }

    std::cout << "All DatasetBuilder tests passed\n";
    return 0;
}
