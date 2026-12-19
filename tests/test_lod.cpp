#include <opx/opx.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <iostream>
#include <map>
#include <sstream>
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

std::array<std::uint8_t, 16> make_uuid(std::uint8_t seed) {
    std::array<std::uint8_t, 16> uuid{};
    for (std::size_t i = 0; i < uuid.size(); ++i) {
        uuid[i] = static_cast<std::uint8_t>(seed + i);
    }
    return uuid;
}

void assign_uuid(opx::BlockDescriptor& descriptor,
                 const std::array<std::uint8_t, 16>& uuid) {
    std::copy(uuid.begin(), uuid.end(), descriptor.uuid);
}

opx::RootDirectory make_directory_with_point_tile(
    const std::array<std::uint8_t, 16>& uuid) {
    opx::RootDirectory directory;
    opx::BlockDescriptor descriptor = opx::make_block_descriptor(
        opx::BlockType::PointTile, 256, 128, opx::kBlockFlagRequired);
    assign_uuid(descriptor, uuid);
    directory.descriptors.push_back(descriptor);
    return directory;
}

opx::LodSummaryBlock make_lod_block(
    const std::array<std::uint8_t, 16>& uuid,
    std::uint64_t point_count = 8) {
    opx::LodSummaryBlock block;
    opx::add_lod_summaries_for_tile(block, uuid, point_count, 2);
    return block;
}

std::string serialize_lod_block(const opx::LodSummaryBlock& block) {
    std::ostringstream output(std::ios::binary);
    opx::write_lod_summary_block(output, block);
    return output.str();
}

opx::LodSummaryBlock read_lod_block_from_bytes(const std::string& bytes) {
    std::istringstream input(bytes, std::ios::binary);
    return opx::read_lod_summary_block(
        input, static_cast<std::uint64_t>(bytes.size()));
}

opx::DatasetBuilderOptions make_builder_options(
    const std::filesystem::path& path) {
    opx::DatasetBuilderOptions options;
    options.output_path = path;
    options.tiles_per_axis = 1;
    options.with_lod = true;
    options.max_lod_level = 2;
    options.crs.local_engineering_crs_name = "OPX LOD test CRS";
    options.crs.coordinate_model.unit_name = "integer_unit";
    options.crs.coordinate_model.scale_x = opx::RationalScale{1, 1};
    options.crs.coordinate_model.scale_y = opx::RationalScale{1, 1};
    options.crs.coordinate_model.scale_z = opx::RationalScale{1, 1};
    options.metadata_json = "{ \"test\": \"lod\" }\n";
    return options;
}

std::vector<opx::BuildPoint> make_points() {
    std::vector<opx::BuildPoint> points;
    for (std::int64_t i = 0; i < 8; ++i) {
        opx::BuildPoint point;
        point.x = i * 10;
        point.y = 0;
        point.z = 0;
        point.classification = static_cast<std::uint8_t>(2 + (i % 4));
        point.intensity = static_cast<std::uint16_t>(100 + i);
        points.push_back(point);
    }
    return points;
}

opx::DatasetBuildResult write_lod_dataset(const std::filesystem::path& path) {
    std::filesystem::remove(path);
    opx::DatasetBuilder builder(make_builder_options(path));
    builder.add_points(make_points());
    return builder.write();
}

opx::Box3i full_bounds() {
    return opx::Box3i{opx::IntVector3{0, -1, -1},
                      opx::IntVector3{100, 1, 1}};
}

bool has_descriptor(const opx::RootDirectory& directory,
                    opx::BlockType type) {
    const std::uint32_t block_type = opx::block_type_value(type);
    return std::any_of(directory.descriptors.begin(),
                       directory.descriptors.end(),
                       [block_type](const opx::BlockDescriptor& descriptor) {
                           return descriptor.block_type == block_type;
                       });
}

void test_lod_summary_roundtrip(TestContext& context) {
    const std::array<std::uint8_t, 16> uuid = make_uuid(0x20U);
    const opx::LodSummaryBlock block = make_lod_block(uuid);
    const opx::LodSummaryBlock read =
        read_lod_block_from_bytes(serialize_lod_block(block));

    context.expect(read.summaries.size() == 2,
                   "LOD roundtrip preserves summary count");
    context.expect(read.summaries[0].point_tile_uuid == uuid,
                   "LOD roundtrip preserves referenced tile UUID");
    context.expect(read.summaries[0].lod_level == 1,
                   "LOD roundtrip preserves LOD 1");
    context.expect(read.summaries[0].sample_indices ==
                       std::vector<std::uint32_t>({0, 2, 4, 6}),
                   "LOD 1 uses every second point");
    context.expect(read.summaries[1].lod_level == 2,
                   "LOD roundtrip preserves LOD 2");
    context.expect(read.summaries[1].sample_indices ==
                       std::vector<std::uint32_t>({0, 4}),
                   "LOD 2 uses every fourth point");
    context.expect(opx::validate_lod_summary_block(read).ok(),
                   "roundtripped LOD summary validates");
}

void test_large_lod_summary_is_capped(TestContext& context) {
    const std::array<std::uint8_t, 16> uuid = make_uuid(0x21U);
    opx::LodSummaryBlock block;
    opx::add_lod_summaries_for_tile(block, uuid, 250000, 2);

    context.expect(block.summaries.size() == 2,
                   "capped LOD generation keeps requested levels");
    for (const opx::LodSummary& summary : block.summaries) {
        context.expect(summary.sample_point_count <=
                           opx::kDefaultMaxLodSamplesPerTileLevel,
                       "large LOD summary is capped per tile level");
        context.expect(summary.sample_indices.size() ==
                           summary.sample_point_count,
                       "large LOD summary sample count matches indices");
        context.expect(std::is_sorted(summary.sample_indices.begin(),
                                      summary.sample_indices.end()),
                       "large LOD summary remains sorted");
    }
    context.expect(block.summaries[0].sample_indices.front() == 0,
                   "large LOD summary keeps first point");
    context.expect(opx::validate_lod_summary_block(block).ok(),
                   "capped LOD summary validates");
}

void test_builder_generates_lod_summaries(TestContext& context) {
    const std::filesystem::path path = test_path("opx-lod-builder.opx");
    const opx::DatasetBuildResult result = write_lod_dataset(path);

    context.expect(result.lod_summary.summaries.size() == 2,
                   "builder writes requested LOD summaries");
    context.expect(has_descriptor(result.root_directory,
                                  opx::BlockType::LodSummary),
                   "builder adds a LodSummary descriptor");
    std::filesystem::remove(path);
}

void test_dataset_full_resolution_matches_current_behavior(
    TestContext& context) {
    const std::filesystem::path path = test_path("opx-lod-full.opx");
    write_lod_dataset(path);

    const opx::Dataset dataset = opx::open_dataset(path);
    context.expect(dataset.count_points(full_bounds()) == 8,
                   "default Dataset count stays full resolution");
    opx::QueryOptions options;
    options.lod_mode = opx::LodMode::FullResolution;
    context.expect(dataset.count_points(full_bounds(), options) == 8,
                   "FullResolution QueryOptions returns all points");
    std::filesystem::remove(path);
}

void test_requested_lod_returns_fewer_points(TestContext& context) {
    const std::filesystem::path path = test_path("opx-lod-requested.opx");
    write_lod_dataset(path);

    const opx::Dataset dataset = opx::open_dataset(path);
    opx::QueryOptions options;
    options.lod_mode = opx::LodMode::Coarse;
    options.requested_lod_level = 1;
    context.expect(dataset.count_points(full_bounds(), options) == 4,
                   "requested LOD 1 returns every second point");
    options.requested_lod_level = 2;
    context.expect(dataset.count_points(full_bounds(), options) == 2,
                   "requested LOD 2 returns every fourth point");
    std::filesystem::remove(path);
}

void test_adaptive_max_points_limits_result(TestContext& context) {
    const std::filesystem::path path = test_path("opx-lod-adaptive.opx");
    write_lod_dataset(path);

    const opx::Dataset dataset = opx::open_dataset(path);
    opx::QueryOptions options;
    options.lod_mode = opx::LodMode::Adaptive;
    options.max_points = 3;
    const std::uint64_t count = dataset.count_points(full_bounds(), options);
    context.expect(count <= 3,
                   "adaptive LOD honors max_points when a summary can");
    context.expect(count == 2, "adaptive LOD chooses the coarser available summary");
    std::filesystem::remove(path);
}

void test_exact_filter_with_lod(TestContext& context) {
    const std::filesystem::path path = test_path("opx-lod-filter.opx");
    write_lod_dataset(path);

    const opx::Dataset dataset = opx::open_dataset(path);
    opx::QueryOptions options;
    options.lod_mode = opx::LodMode::Coarse;
    options.requested_lod_level = 1;
    options.exact_filter = true;
    const opx::Box3i bounds{opx::IntVector3{15, -1, -1},
                            opx::IntVector3{45, 1, 1}};
    const std::vector<opx::PointBatch> batches =
        dataset.query_points(bounds, options);
    std::uint64_t count = 0;
    for (const opx::PointBatch& batch : batches) {
        count += static_cast<std::uint64_t>(batch.size());
        for (const std::int64_t x : batch.x()) {
            context.expect(x >= 15 && x <= 45,
                           "exact LOD filter keeps points inside bounds");
        }
    }
    context.expect(count == 2,
                   "exact LOD filter excludes sampled points outside bounds");
    std::filesystem::remove(path);
}

void test_invalid_sample_index_fails_validation(TestContext& context) {
    const std::array<std::uint8_t, 16> uuid = make_uuid(0x30U);
    opx::LodSummaryBlock block;
    block.summaries.push_back(opx::LodSummary{
        uuid, 1, 3, 2, std::vector<std::uint32_t>{0, 3}});
    std::map<std::array<std::uint8_t, 16>, std::uint64_t> point_counts;
    point_counts.emplace(uuid, 3);

    context.expect(
        !opx::validate_lod_summary_block(block, nullptr, &point_counts).ok(),
        "sample index outside point_count fails validation");
}

void test_duplicate_lod_level_fails_validation(TestContext& context) {
    const std::array<std::uint8_t, 16> uuid = make_uuid(0x40U);
    opx::LodSummaryBlock block;
    block.summaries.push_back(opx::LodSummary{
        uuid, 1, 4, 2, std::vector<std::uint32_t>{0, 2}});
    block.summaries.push_back(opx::LodSummary{
        uuid, 1, 4, 1, std::vector<std::uint32_t>{0}});

    context.expect(!opx::validate_lod_summary_block(block).ok(),
                   "duplicate LOD level for one tile fails validation");
}

void test_missing_point_tile_reference_fails_validation(TestContext& context) {
    const std::array<std::uint8_t, 16> referenced_uuid = make_uuid(0x50U);
    const std::array<std::uint8_t, 16> existing_uuid = make_uuid(0x60U);
    const opx::RootDirectory directory =
        make_directory_with_point_tile(existing_uuid);
    const opx::LodSummaryBlock block = make_lod_block(referenced_uuid, 4);

    context.expect(!opx::validate_lod_summary_block(block, &directory).ok(),
                   "missing PointTile UUID reference fails validation");
}

void test_truncated_lod_payload_fails(TestContext& context) {
    const opx::LodSummaryBlock block = make_lod_block(make_uuid(0x70U));
    std::string bytes = serialize_lod_block(block);
    bytes.pop_back();

    bool threw = false;
    try {
        (void)read_lod_block_from_bytes(bytes);
    } catch (const std::exception&) {
        threw = true;
    }
    context.expect(threw, "truncated LOD payload fails to read");
}

} // namespace

int main() {
    TestContext context;

    try {
        test_lod_summary_roundtrip(context);
        test_large_lod_summary_is_capped(context);
        test_builder_generates_lod_summaries(context);
        test_dataset_full_resolution_matches_current_behavior(context);
        test_requested_lod_returns_fewer_points(context);
        test_adaptive_max_points_limits_result(context);
        test_exact_filter_with_lod(context);
        test_invalid_sample_index_fails_validation(context);
        test_duplicate_lod_level_fails_validation(context);
        test_missing_point_tile_reference_fails_validation(context);
        test_truncated_lod_payload_fails(context);
    } catch (const std::exception& error) {
        std::cerr << "Unhandled exception: " << error.what() << '\n';
        return 1;
    }

    if (context.failures != 0) {
        std::cerr << context.failures << " test failure(s)\n";
        return 1;
    }

    std::cout << "All LOD tests passed\n";
    return 0;
}
