#include <opx/opx.hpp>

#include <cmath>
#include <cstdint>
#include <exception>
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

opx::CoordinateModel make_micrometer_model() {
    opx::CoordinateModel model;
    model.crs_origin = opx::IntVector3{500000, 0, 0};
    model.scale_x = opx::RationalScale{1, 1000000};
    model.scale_y = opx::RationalScale{1, 1000000};
    model.scale_z = opx::RationalScale{1, 1000000};
    model.unit_name = "metre";
    return model;
}

opx::CrsBlock make_base_crs() {
    opx::CrsBlock crs;
    crs.epsg_code = 32633;
    crs.coordinate_model = make_micrometer_model();
    return crs;
}

std::string serialize(const opx::CrsBlock& crs) {
    std::ostringstream output(std::ios::out | std::ios::binary);
    opx::write_crs_block(output, crs);
    return output.str();
}

opx::CrsBlock deserialize(const std::string& bytes) {
    std::istringstream input(bytes, std::ios::in | std::ios::binary);
    return opx::read_crs_block(input, static_cast<std::uint64_t>(bytes.size()));
}

bool throws_crs_read_error(const std::string& bytes) {
    try {
        (void)deserialize(bytes);
    } catch (const opx::io::BinaryIoError&) {
        return true;
    } catch (const opx::OpxFormatError&) {
        return true;
    }
    return false;
}

bool nearly_equal(double left, double right, double tolerance) {
    return std::fabs(left - right) <= tolerance;
}

void test_valid_crs_roundtrip(TestContext& context) {
    const opx::CrsBlock crs = make_base_crs();
    const std::string bytes = serialize(crs);
    context.expect(bytes.size() == opx::crs_block_serialized_size(crs),
                   "CRS serialized size is stable");

    const opx::CrsBlock decoded = deserialize(bytes);
    context.expect(decoded.epsg_code == 32633, "CRS EPSG code round-trips");
    context.expect(decoded.coordinate_model.scale_x.denominator == 1000000,
                   "CRS scale round-trips");
    context.expect(decoded.coordinate_model.unit_name == "metre",
                   "CRS unit name round-trips");
}

void test_epsg_only_crs(TestContext& context) {
    opx::CrsBlock crs = make_base_crs();
    crs.epsg_code = 4326;

    const opx::CrsBlock decoded = deserialize(serialize(crs));
    context.expect(decoded.epsg_code == 4326, "EPSG-only CRS round-trips");
    context.expect(decoded.wkt2.empty() && decoded.projjson.empty(),
                   "EPSG-only CRS has no definition strings");
}

void test_wkt2_crs(TestContext& context) {
    opx::CrsBlock crs = make_base_crs();
    crs.wkt2 = "PROJCRS[\"WGS 84 / UTM zone 33N\"]";

    const opx::CrsBlock decoded = deserialize(serialize(crs));
    context.expect(decoded.wkt2 == crs.wkt2, "WKT2 CRS string round-trips");
}

void test_projjson_crs(TestContext& context) {
    opx::CrsBlock crs = make_base_crs();
    crs.projjson = "{\"type\":\"ProjectedCRS\",\"name\":\"UTM 33N\"}";

    const opx::CrsBlock decoded = deserialize(serialize(crs));
    context.expect(decoded.projjson == crs.projjson,
                   "PROJJSON CRS string round-trips");
}

void test_local_engineering_crs(TestContext& context) {
    opx::CrsBlock crs = make_base_crs();
    crs.epsg_code = 0;
    crs.local_engineering_crs_name = "Plant grid A";

    const opx::CrsBlock decoded = deserialize(serialize(crs));
    context.expect(decoded.local_engineering_crs_name ==
                       crs.local_engineering_crs_name,
                   "local engineering CRS name round-trips");
}

void test_compound_crs_with_vertical_text(TestContext& context) {
    opx::CrsBlock crs = make_base_crs();
    crs.wkt2 = "COMPOUNDCRS[\"UTM 33N + height\"]";
    crs.vertical_crs = "VERTCRS[\"Local height\"]";

    const opx::CrsBlock decoded = deserialize(serialize(crs));
    context.expect(decoded.vertical_crs == crs.vertical_crs,
                   "vertical CRS text round-trips");
}

void test_invalid_zero_scale_denominator(TestContext& context) {
    opx::CrsBlock crs = make_base_crs();
    crs.coordinate_model.scale_x.denominator = 0;

    const opx::ValidationResult result = opx::validate_crs_block(crs);
    context.expect(!result.ok(), "zero scale denominator is invalid");
}

void test_invalid_crs_payload_truncation(TestContext& context) {
    const std::string bytes = serialize(make_base_crs());
    context.expect(throws_crs_read_error(bytes.substr(0, bytes.size() - 1U)),
                   "truncated CRS payload is rejected");
}

void test_missing_required_crs_block(TestContext& context) {
    opx::RootDirectory directory;
    const std::uint64_t directory_offset = opx::kSuperblockSerializedSize;
    const std::uint64_t metadata_offset =
        directory_offset + opx::root_directory_serialized_size(1);
    directory.descriptors.push_back(opx::make_block_descriptor(
        opx::BlockType::Metadata, metadata_offset, 8, opx::kBlockFlagRequired));

    opx::OpxSuperblock superblock =
        opx::make_default_superblock(metadata_offset + 8);
    superblock.root_directory_offset = directory_offset;
    superblock.feature_flags = opx::kFeatureRequiresCrsBlock;

    const opx::ValidationResult result = opx::validate_root_directory(
        directory, superblock, directory_offset);
    context.expect(!result.ok(), "missing required CRS block is invalid");
}

void test_large_utm_micrometer_precision(TestContext& context) {
    const opx::CoordinateModel model = make_micrometer_model();
    const std::int64_t delta = 123456;
    const double world = model.to_world_x(0, delta);
    context.expect(nearly_equal(world, 500000.123456, 1e-9),
                   "UTM micrometer world coordinate is preserved");
    context.expect(model.from_world_x(0.0, world) == delta,
                   "UTM micrometer world coordinate converts back to delta");
}

void test_1000_km_corridor_micrometer_precision(TestContext& context) {
    opx::CoordinateModel model = make_micrometer_model();
    model.crs_origin = opx::IntVector3{0, 0, 0};

    const std::int64_t delta = 1000000000000LL;
    const double world = model.to_world_x(0, delta);
    context.expect(nearly_equal(world, 1000000.0, 1e-9),
                   "1000 km corridor supports micrometer scale");
    context.expect(model.from_world_x(0.0, world) == delta,
                   "1000 km corridor converts back to delta");

    std::int64_t exact_world = 0;
    context.expect(model.to_world_x_exact_int64(0, delta, exact_world),
                   "1000 km corridor has exact integer world helper");
    context.expect(exact_world == 1000000,
                   "exact integer world coordinate is correct");
}

} // namespace

int main() {
    TestContext context;

    try {
        test_valid_crs_roundtrip(context);
        test_epsg_only_crs(context);
        test_wkt2_crs(context);
        test_projjson_crs(context);
        test_local_engineering_crs(context);
        test_compound_crs_with_vertical_text(context);
        test_invalid_zero_scale_denominator(context);
        test_invalid_crs_payload_truncation(context);
        test_missing_required_crs_block(context);
        test_large_utm_micrometer_precision(context);
        test_1000_km_corridor_micrometer_precision(context);
    } catch (const std::exception& error) {
        std::cerr << "Unhandled exception: " << error.what() << '\n';
        return 1;
    }

    if (context.failures != 0) {
        std::cerr << context.failures << " test failure(s)\n";
        return 1;
    }

    std::cout << "All CRS tests passed\n";
    return 0;
}

