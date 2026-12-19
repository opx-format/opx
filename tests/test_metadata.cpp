#include <opx/opx.hpp>

#include <cmath>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <string>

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

std::string serialize_metadata(const opx::MetadataBlock& metadata) {
    std::ostringstream output(std::ios::out | std::ios::binary);
    opx::write_metadata_block(output, metadata);
    return output.str();
}

opx::MetadataBlock deserialize_metadata(const std::string& bytes) {
    std::istringstream input(bytes, std::ios::in | std::ios::binary);
    return opx::read_metadata_block(
        input, static_cast<std::uint64_t>(bytes.size()));
}

opx::CrsBlock make_test_crs() {
    opx::CrsBlock crs;
    crs.local_engineering_crs_name = "OPX metadata test CRS";
    crs.coordinate_model.unit_name = "integer_unit";
    crs.coordinate_model.scale_x = opx::RationalScale{1, 1};
    crs.coordinate_model.scale_y = opx::RationalScale{1, 1};
    crs.coordinate_model.scale_z = opx::RationalScale{1, 1};
    return crs;
}

opx::MetadataBlock make_test_metadata() {
    opx::MetadataBlock metadata;
    metadata.set_string("format.name", "OPX");
    metadata.set_string("project.name", "metadata-test");
    metadata.set_int64("survey.offset", -42);
    metadata.set_uint64("survey.point_count", 123);
    metadata.set_float64("quality.rmse", 0.125);
    metadata.set_bool("project.public", true);
    metadata.set_null("notes.none");
    return metadata;
}

void write_dataset_with_metadata(const std::filesystem::path& path) {
    std::filesystem::remove(path);

    opx::DatasetBuilderOptions options;
    options.output_path = path;
    options.tiles_per_axis = 1;
    options.crs = make_test_crs();
    options.metadata = make_test_metadata();

    opx::DatasetBuilder builder(options);
    opx::BuildPoint point;
    point.x = 1;
    point.y = 2;
    point.z = 3;
    point.classification = 2;
    builder.add_point(point);
    (void)builder.write();
}

void test_metadata_roundtrip(TestContext& context) {
    opx::MetadataBlock metadata;
    metadata.set_string("project.name", "demo");
    metadata.set_string("project.author", "OPX");

    const opx::MetadataBlock decoded =
        deserialize_metadata(serialize_metadata(metadata));
    context.expect(decoded.entries.size() == 2,
                   "metadata roundtrip preserves entry count");
    context.expect(decoded.get_string("project.name") == "demo",
                   "metadata roundtrip preserves string value");
    context.expect(decoded.get_string("project.author") == "OPX",
                   "metadata roundtrip preserves second string");
}

void test_all_supported_value_types(TestContext& context) {
    const opx::MetadataBlock decoded =
        deserialize_metadata(serialize_metadata(make_test_metadata()));

    context.expect(decoded.get_string("format.name") == "OPX",
                   "metadata supports string values");
    context.expect(decoded.get_int64("survey.offset") == -42,
                   "metadata supports int64 values");
    context.expect(decoded.get_uint64("survey.point_count") == 123,
                   "metadata supports uint64 values");
    context.expect(std::fabs(decoded.get_float64("quality.rmse") - 0.125) <
                       0.0000001,
                   "metadata supports float64 values");
    context.expect(decoded.get_bool("project.public"),
                   "metadata supports bool values");
    bool null_ok = true;
    try {
        decoded.require_null("notes.none");
    } catch (const opx::MetadataError&) {
        null_ok = false;
    }
    context.expect(null_ok, "metadata supports null values");
}

void test_duplicate_key_failure(TestContext& context) {
    opx::MetadataBlock metadata;
    opx::MetadataValue null_value;
    null_value.type = opx::MetadataValueType::Null;
    metadata.entries.push_back(opx::MetadataEntry{"project.name", null_value});
    metadata.entries.push_back(opx::MetadataEntry{"project.name", null_value});

    context.expect(!opx::validate_metadata_block(metadata).ok(),
                   "duplicate metadata keys fail validation");
}

void test_empty_key_failure(TestContext& context) {
    opx::MetadataBlock metadata;
    metadata.set_string("", "empty");

    context.expect(!opx::validate_metadata_block(metadata).ok(),
                   "empty metadata keys fail validation");
}

void test_truncated_metadata_failure(TestContext& context) {
    std::string bytes = serialize_metadata(make_test_metadata());
    bytes.pop_back();

    bool threw = false;
    try {
        (void)deserialize_metadata(bytes);
    } catch (const std::exception&) {
        threw = true;
    }
    context.expect(threw, "truncated metadata payload fails to read");
}

void test_unsupported_flags_failure(TestContext& context) {
    opx::MetadataBlock metadata = make_test_metadata();
    metadata.flags = 1;

    context.expect(!opx::validate_metadata_block(metadata).ok(),
                   "unsupported metadata flags fail validation");
}

void test_dataset_reads_metadata(TestContext& context) {
    const std::filesystem::path path =
        test_path("opx-metadata-dataset.opx");
    write_dataset_with_metadata(path);

    const opx::Dataset dataset = opx::open_dataset(path);
    context.expect(dataset.metadata().has_value(),
                   "Dataset reads Metadata block");
    context.expect(dataset.metadata() &&
                       dataset.metadata()->get_string("project.name") ==
                           "metadata-test",
                   "Dataset exposes metadata values");
    std::filesystem::remove(path);
}

void test_rewrite_preserves_metadata_values(TestContext& context) {
    const std::filesystem::path input =
        test_path("opx-metadata-rewrite-input.opx");
    const std::filesystem::path output =
        test_path("opx-metadata-rewrite-output.opx");
    write_dataset_with_metadata(input);

    opx::rewrite_dataset_preserving_unknown_blocks(input, output);
    const opx::Dataset rewritten = opx::open_dataset(output);

    context.expect(rewritten.metadata().has_value(),
                   "rewrite preserves Metadata block");
    context.expect(rewritten.metadata() &&
                       rewritten.metadata()->get_string("project.name") ==
                           "metadata-test",
                   "rewrite preserves metadata string value");
    context.expect(rewritten.metadata() &&
                       rewritten.metadata()->get_uint64(
                           "survey.point_count") == 123,
                   "rewrite preserves metadata numeric value");

    std::filesystem::remove(input);
    std::filesystem::remove(output);
}

void test_wrong_accessor_failure(TestContext& context) {
    const opx::MetadataBlock metadata = make_test_metadata();

    bool threw = false;
    try {
        (void)metadata.get_uint64("project.name");
    } catch (const opx::MetadataError&) {
        threw = true;
    }
    context.expect(threw, "wrong metadata typed getter fails cleanly");
}

} // namespace

int main() {
    TestContext context;

    try {
        test_metadata_roundtrip(context);
        test_all_supported_value_types(context);
        test_duplicate_key_failure(context);
        test_empty_key_failure(context);
        test_truncated_metadata_failure(context);
        test_unsupported_flags_failure(context);
        test_dataset_reads_metadata(context);
        test_rewrite_preserves_metadata_values(context);
        test_wrong_accessor_failure(context);
    } catch (const std::exception& error) {
        std::cerr << "Unhandled exception: " << error.what() << '\n';
        return 1;
    }

    if (context.failures != 0) {
        std::cerr << context.failures << " test failure(s)\n";
        return 1;
    }

    std::cout << "All Metadata tests passed\n";
    return 0;
}
