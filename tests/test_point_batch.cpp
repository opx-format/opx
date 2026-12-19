#include <opx/opx.hpp>

#include <cstdint>
#include <exception>
#include <filesystem>
#include <iostream>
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

opx::DatasetBuilderOptions make_options(const std::filesystem::path& path) {
    opx::DatasetBuilderOptions options;
    options.output_path = path;
    options.tiles_per_axis = 1;
    options.crs.local_engineering_crs_name = "OPX PointBatch test CRS";
    options.crs.coordinate_model.unit_name = "integer_unit";
    options.crs.coordinate_model.scale_x = opx::RationalScale{1, 1};
    options.crs.coordinate_model.scale_y = opx::RationalScale{1, 1};
    options.crs.coordinate_model.scale_z = opx::RationalScale{1, 1};
    options.metadata_json = "{ \"test\": \"point_batch\" }\n";
    return options;
}

std::vector<opx::BuildPoint> make_points() {
    std::vector<opx::BuildPoint> points;
    for (std::int64_t i = 0; i < 3; ++i) {
        opx::BuildPoint point;
        point.x = i * 10;
        point.y = i * 10;
        point.z = i * 10;
        point.classification = static_cast<std::uint8_t>(2 + i);
        point.intensity = static_cast<std::uint16_t>(100 + i * 100);
        points.push_back(point);
    }
    return points;
}

void write_test_dataset(const std::filesystem::path& path) {
    std::filesystem::remove(path);
    opx::DatasetBuilder builder(make_options(path));
    builder.add_points(make_points());
    (void)builder.write();
}

opx::PointTile make_gps_time_tile() {
    opx::PointTile tile;
    tile.point_count = 2;
    tile.position_delta_type = opx::PositionDeltaType::Int32;
    tile.positions.x_i32 = {0, 1};
    tile.positions.y_i32 = {0, 1};
    tile.positions.z_i32 = {0, 1};
    tile.tile_origin = opx::IntVector3{0, 0, 0};
    tile.tile_bbox_min_delta = opx::IntVector3{0, 0, 0};
    tile.tile_bbox_max_delta = opx::IntVector3{1, 1, 1};
    tile.schema.add_float64("gps_time");
    tile.set_attribute<double>("gps_time", {123.5, 124.75});
    return tile;
}

opx::PointBatch first_batch_for_bounds(const std::filesystem::path& path,
                                       opx::Box3i bounds) {
    const opx::Dataset dataset = opx::open_dataset(path);
    const std::vector<opx::PointBatch> batches =
        dataset.query_points(bounds);
    if (batches.empty()) {
        return opx::PointBatch{};
    }
    return batches.front();
}

void test_query_points_returns_exact_points_inside_bbox(TestContext& context) {
    const std::filesystem::path path =
        test_path("opx-point-batch-exact.opx");
    write_test_dataset(path);

    const opx::PointBatch batch = first_batch_for_bounds(
        path,
        opx::Box3i{opx::IntVector3{0, 0, 0},
                   opx::IntVector3{10, 10, 10}});

    context.expect(batch.size() == 2,
                   "query_points returns only points inside bbox");
    context.expect(batch.size() == 2 && batch.x()[0] == 0 &&
                       batch.x()[1] == 10,
                   "query_points returns absolute integer positions");
    std::filesystem::remove(path);
}

void test_query_points_excludes_points_outside_matching_tile(
    TestContext& context) {
    const std::filesystem::path path =
        test_path("opx-point-batch-filter.opx");
    write_test_dataset(path);

    const opx::PointBatch batch = first_batch_for_bounds(
        path,
        opx::Box3i{opx::IntVector3{5, 5, 5},
                   opx::IntVector3{15, 15, 15}});

    context.expect(batch.size() == 1,
                   "query_points filters points after tile query");
    context.expect(batch.size() == 1 && batch.x()[0] == 10 &&
                       batch.y()[0] == 10 && batch.z()[0] == 10,
                   "filtered batch contains the expected point");
    std::filesystem::remove(path);
}

void test_count_points_exact_count(TestContext& context) {
    const std::filesystem::path path =
        test_path("opx-point-batch-count.opx");
    write_test_dataset(path);

    const opx::Dataset dataset = opx::open_dataset(path);
    const std::uint64_t count = dataset.count_points(
        opx::Box3i{opx::IntVector3{5, 5, 5},
                   opx::IntVector3{15, 15, 15}});
    context.expect(count == 1, "count_points returns exact point count");
    std::filesystem::remove(path);
}

void test_point_batch_typed_attribute_access(TestContext& context) {
    const std::filesystem::path path =
        test_path("opx-point-batch-attributes.opx");
    write_test_dataset(path);

    const opx::PointBatch batch = first_batch_for_bounds(
        path,
        opx::Box3i{opx::IntVector3{0, 0, 0},
                   opx::IntVector3{20, 20, 20}});
    context.expect(batch.has_attribute("classification"),
                   "PointBatch reports existing attribute");
    context.expect(batch.attribute_uint8("classification")[2] == 4,
                   "PointBatch UInt8 attribute access works");
    context.expect(batch.attribute<std::uint16_t>("intensity")[1] == 200,
                   "PointBatch template UInt16 attribute access works");

    const opx::PointBatch gps_batch = opx::make_point_batch(make_gps_time_tile());
    context.expect(gps_batch.attribute_float64("gps_time")[1] == 124.75,
                   "PointBatch Float64 attribute access works");
    std::filesystem::remove(path);
}

void test_missing_attribute_fails_cleanly(TestContext& context) {
    const std::filesystem::path path =
        test_path("opx-point-batch-missing.opx");
    write_test_dataset(path);

    const opx::PointBatch batch = first_batch_for_bounds(
        path,
        opx::Box3i{opx::IntVector3{0, 0, 0},
                   opx::IntVector3{20, 20, 20}});
    bool threw = false;
    try {
        (void)batch.attribute_uint8("red");
    } catch (const opx::PointBatchError&) {
        threw = true;
    }
    context.expect(threw, "missing attribute fails with PointBatchError");
    std::filesystem::remove(path);
}

void test_wrong_typed_accessor_fails_cleanly(TestContext& context) {
    const std::filesystem::path path =
        test_path("opx-point-batch-wrong-type.opx");
    write_test_dataset(path);

    const opx::PointBatch batch = first_batch_for_bounds(
        path,
        opx::Box3i{opx::IntVector3{0, 0, 0},
                   opx::IntVector3{20, 20, 20}});
    bool threw = false;
    try {
        (void)batch.attribute_uint16("classification");
    } catch (const opx::PointBatchError&) {
        threw = true;
    }
    context.expect(threw, "wrong typed accessor fails with PointBatchError");
    std::filesystem::remove(path);
}

} // namespace

int main() {
    TestContext context;

    try {
        test_query_points_returns_exact_points_inside_bbox(context);
        test_query_points_excludes_points_outside_matching_tile(context);
        test_count_points_exact_count(context);
        test_point_batch_typed_attribute_access(context);
        test_missing_attribute_fails_cleanly(context);
        test_wrong_typed_accessor_fails_cleanly(context);
    } catch (const std::exception& error) {
        std::cerr << "Unhandled exception: " << error.what() << '\n';
        return 1;
    }

    if (context.failures != 0) {
        std::cerr << context.failures << " test failure(s)\n";
        return 1;
    }

    std::cout << "All PointBatch tests passed\n";
    return 0;
}
