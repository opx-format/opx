#include <opx/opx.hpp>

#include <algorithm>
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

std::vector<opx::BuildPoint> make_points() {
    std::vector<opx::BuildPoint> points;
    for (std::int64_t z = 0; z < 2; ++z) {
        for (std::int64_t y = 0; y < 2; ++y) {
            for (std::int64_t x = 0; x < 2; ++x) {
                opx::BuildPoint point;
                point.x = x * 1000;
                point.y = y * 1000;
                point.z = z * 1000;
                point.classification = static_cast<std::uint8_t>(2 + x + y);
                point.intensity =
                    static_cast<std::uint16_t>(100 + x + y + z);
                points.push_back(point);
            }
        }
    }
    return points;
}

opx::Dataset write_dataset(const std::filesystem::path& path) {
    std::filesystem::remove(path);
    opx::DatasetBuilderOptions options;
    options.output_path = path;
    options.tiles_per_axis = 2;
    options.crs.local_engineering_crs_name = "OPX Web API test CRS";
    options.crs.coordinate_model.unit_name = "integer_unit";
    options.crs.coordinate_model.scale_x = opx::RationalScale{1, 1};
    options.crs.coordinate_model.scale_y = opx::RationalScale{1, 1};
    options.crs.coordinate_model.scale_z = opx::RationalScale{1, 1};
    options.metadata.set_string("format.name", "OPX");
    options.metadata.set_string("project.name", "web-api-test");

    opx::DatasetBuilder builder(options);
    builder.add_points(make_points());
    (void)builder.write();
    return opx::open_dataset(path);
}

std::size_t count_occurrences(const std::string& text,
                              const std::string& needle) {
    std::size_t count = 0;
    std::size_t offset = 0;
    while (true) {
        offset = text.find(needle, offset);
        if (offset == std::string::npos) {
            return count;
        }
        ++count;
        offset += needle.size();
    }
}

void test_json_escaping(TestContext& context) {
    const std::string escaped = opx::json_escape("a\"b\\c\n\t\001");
    context.expect(escaped == "a\\\"b\\\\c\\n\\t\\u0001",
                   "json_escape escapes quotes, slashes, and controls");
}

void test_dataset_info_json(TestContext& context) {
    const std::filesystem::path path = test_path("opx-webapi-info.opx");
    const opx::Dataset dataset = write_dataset(path);
    const std::string json = opx::build_dataset_info_json(dataset);

    context.expect(json.find("\"file_size\"") != std::string::npos,
                   "dataset_info JSON includes file_size");
    context.expect(json.find("\"block_count\"") != std::string::npos,
                   "dataset_info JSON includes block_count");
    context.expect(json.find("\"point_tile_count\"") != std::string::npos,
                   "dataset_info JSON includes point_tile_count");
    context.expect(json.find("\"project.name\"") != std::string::npos,
                   "dataset_info JSON includes metadata keys");
    std::filesystem::remove(path);
}

void test_tiles_json(TestContext& context) {
    const std::filesystem::path path = test_path("opx-webapi-tiles.opx");
    const opx::Dataset dataset = write_dataset(path);
    const std::string full_json = opx::build_tiles_json(dataset);
    const std::string filtered_json = opx::build_tiles_json(
        dataset,
        opx::Box3i{opx::IntVector3{0, 0, 0},
                   opx::IntVector3{100, 100, 100}});

    const std::size_t full_nodes = count_occurrences(full_json, "\"node_id\"");
    const std::size_t filtered_nodes =
        count_occurrences(filtered_json, "\"node_id\"");
    context.expect(full_nodes == dataset.spatial_index()->nodes.size(),
                   "tiles JSON includes all nodes by default");
    context.expect(filtered_nodes < full_nodes,
                   "bbox-filtered tiles JSON reduces matching nodes");
    context.expect(full_json.find("\"payload_offset\"") != std::string::npos,
                   "tiles JSON includes payload offsets by default");
    std::filesystem::remove(path);
}

void test_metadata_json(TestContext& context) {
    const std::filesystem::path path = test_path("opx-webapi-metadata.opx");
    const opx::Dataset dataset = write_dataset(path);
    const std::string json = opx::build_metadata_json(dataset);

    context.expect(json.find("\"project.name\"") != std::string::npos,
                   "metadata JSON includes project.name");
    context.expect(json.find("\"web-api-test\"") != std::string::npos,
                   "metadata JSON includes sample metadata value");
    std::filesystem::remove(path);
}

void test_attribute_schema_json(TestContext& context) {
    const std::filesystem::path path = test_path("opx-webapi-schema.opx");
    const opx::Dataset dataset = write_dataset(path);
    const std::string json = opx::build_attributes_schema_json(dataset);

    context.expect(json.find("\"classification\"") != std::string::npos,
                   "attributes_schema JSON includes classification");
    context.expect(json.find("\"intensity\"") != std::string::npos,
                   "attributes_schema JSON includes intensity");
    std::filesystem::remove(path);
}

} // namespace

int main() {
    TestContext context;

    try {
        test_json_escaping(context);
        test_dataset_info_json(context);
        test_tiles_json(context);
        test_metadata_json(context);
        test_attribute_schema_json(context);
    } catch (const std::exception& error) {
        std::cerr << "Unhandled exception: " << error.what() << '\n';
        return 1;
    }

    if (context.failures != 0) {
        std::cerr << context.failures << " test failure(s)\n";
        return 1;
    }

    std::cout << "All Web API tests passed\n";
    return 0;
}
