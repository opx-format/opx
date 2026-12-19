#include <opx/opx.hpp>

#include <cstdint>
#include <exception>
#include <iostream>
#include <sstream>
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

std::string serialize_schema(const opx::AttributeSchema& schema) {
    std::ostringstream output(std::ios::out | std::ios::binary);
    opx::write_attribute_schema(output, schema);
    return output.str();
}

opx::AttributeSchema deserialize_schema(const std::string& bytes) {
    std::istringstream input(bytes, std::ios::in | std::ios::binary);
    return opx::read_attribute_schema(
        input, static_cast<std::uint64_t>(bytes.size()));
}

std::string serialize_tile(const opx::PointTile& tile) {
    std::ostringstream output(std::ios::out | std::ios::binary);
    opx::write_point_tile(output, tile);
    return output.str();
}

opx::PointTile deserialize_tile(const std::string& bytes) {
    std::istringstream input(bytes, std::ios::in | std::ios::binary);
    return opx::read_point_tile(input,
                                static_cast<std::uint64_t>(bytes.size()));
}

bool throws_tile_read_error(const std::string& bytes) {
    try {
        (void)deserialize_tile(bytes);
    } catch (const opx::io::BinaryIoError&) {
        return true;
    } catch (const opx::OpxFormatError&) {
        return true;
    }
    return false;
}

bool throws_tile_write_error(const opx::PointTile& tile) {
    try {
        (void)serialize_tile(tile);
    } catch (const opx::OpxFormatError&) {
        return true;
    }
    return false;
}

void write_u32_le(std::string& bytes,
                  std::size_t offset,
                  std::uint32_t value) {
    for (std::size_t i = 0; i < 4U; ++i) {
        bytes[offset + i] =
            static_cast<char>((value >> (8U * i)) & 0xffU);
    }
}

void write_u64_le(std::string& bytes,
                  std::size_t offset,
                  std::uint64_t value) {
    for (std::size_t i = 0; i < 8U; ++i) {
        bytes[offset + i] =
            static_cast<char>((value >> (8U * i)) & 0xffU);
    }
}

opx::PointTile make_int32_tile() {
    opx::PointTile tile;
    tile.point_count = 3;
    tile.position_delta_type = opx::PositionDeltaType::Int32;
    tile.tile_origin = opx::IntVector3{500000000000LL, 5700000000000LL, 0};
    tile.tile_bbox_min_delta = opx::IntVector3{0, 0, 0};
    tile.tile_bbox_max_delta = opx::IntVector3{2000, 2000, 100};
    tile.positions.x_i32 = {0, 1000, 2000};
    tile.positions.y_i32 = {0, 1000, 2000};
    tile.positions.z_i32 = {0, 0, 100};
    return tile;
}

opx::PointTile make_compressed_classification_tile() {
    opx::PointTile tile = make_int32_tile();
    tile.schema.add_uint8("classification");
    tile.set_attribute<std::uint8_t>("classification", {2, 2, 2});
    opx::set_point_tile_attribute_compression(
        tile, "classification", opx::CompressionCodec::RleUInt8);
    return tile;
}

opx::PointTile make_zstd_classification_tile() {
    opx::PointTile tile = make_int32_tile();
    tile.schema.add_uint8("classification");
    tile.set_attribute<std::uint8_t>("classification", {2, 2, 6});
    opx::set_point_tile_attribute_compression(
        tile, "classification", opx::CompressionCodec::Zstd);
    return tile;
}

opx::PointTile make_int64_tile() {
    opx::PointTile tile;
    tile.point_count = 3;
    tile.position_delta_type = opx::PositionDeltaType::Int64;
    tile.tile_origin = opx::IntVector3{0, 0, 0};
    tile.tile_bbox_min_delta = opx::IntVector3{0, 0, 0};
    tile.tile_bbox_max_delta = opx::IntVector3{5000000000LL, 0, 100};
    tile.positions.x_i64 = {0, 3000000000LL, 5000000000LL};
    tile.positions.y_i64 = {0, 1000000000LL, 2000000000LL};
    tile.positions.z_i64 = {0, 0, 100};
    return tile;
}

const opx::AttributeValueStream* find_stream(const opx::PointTile& tile,
                                             const std::string& name) {
    for (const opx::AttributeValueStream& stream : tile.attribute_streams) {
        if (stream.attribute_name == name && stream.component_index == 0) {
            return &stream;
        }
    }
    return nullptr;
}

void test_valid_schema_roundtrip(TestContext& context) {
    opx::AttributeSchema schema;
    schema.schema_id = 42;
    opx::AttributeDescriptor& intensity = schema.add_uint16("intensity");
    intensity.unit = "digital_number";
    intensity.scale = opx::RationalScale{1, 100};
    schema.add_float64("gps_time");

    const std::string bytes = serialize_schema(schema);
    context.expect(bytes.size() == opx::attribute_schema_serialized_size(schema),
                   "AttributeSchema serialized size is stable");

    const opx::AttributeSchema decoded = deserialize_schema(bytes);
    context.expect(decoded.schema_id == 42, "schema_id round-trips");
    context.expect(decoded.attributes.size() == 2,
                   "attribute count round-trips");
    context.expect(decoded.find("intensity") != nullptr,
                   "attribute name round-trips");
    const opx::AttributeDescriptor* gps_time = decoded.find("gps_time");
    context.expect(gps_time != nullptr &&
                       gps_time->type == opx::AttributeType::Float64,
                   "attribute type round-trips");
}

void test_duplicate_attribute_name_failure(TestContext& context) {
    opx::AttributeSchema schema;
    schema.add_uint8("classification");
    schema.add_uint16("classification");

    context.expect(!opx::validate_attribute_schema(schema).ok(),
                   "duplicate attribute names are rejected");
}

void test_invalid_empty_attribute_name(TestContext& context) {
    opx::AttributeSchema schema;
    schema.add_uint8("");

    context.expect(!opx::validate_attribute_schema(schema).ok(),
                   "empty attribute names are rejected");
}

void test_invalid_component_count(TestContext& context) {
    opx::AttributeSchema schema;
    schema.add_uint8("normal", 0);

    context.expect(!opx::validate_attribute_schema(schema).ok(),
                   "zero component_count is rejected");
}

void test_invalid_scale_denominator(TestContext& context) {
    opx::AttributeSchema schema;
    opx::AttributeDescriptor& descriptor = schema.add_uint16("intensity");
    descriptor.scale.denominator = 0;

    context.expect(!opx::validate_attribute_schema(schema).ok(),
                   "zero attribute scale denominator is rejected");
}

void test_point_tile_with_int32_deltas(TestContext& context) {
    const opx::PointTile tile = make_int32_tile();
    const std::string bytes = serialize_tile(tile);
    context.expect(bytes.size() == opx::point_tile_serialized_size(tile),
                   "PointTile int32 serialized size is stable");

    const opx::PointTile decoded = deserialize_tile(bytes);
    context.expect(decoded.position_delta_type == opx::PositionDeltaType::Int32,
                   "int32 position delta type round-trips");
    context.expect(decoded.positions.x_i32[2] == 2000,
                   "int32 x delta stream round-trips");
}

void test_point_tile_with_int64_deltas(TestContext& context) {
    const opx::PointTile tile = make_int64_tile();
    const opx::PointTile decoded = deserialize_tile(serialize_tile(tile));
    context.expect(decoded.position_delta_type == opx::PositionDeltaType::Int64,
                   "int64 position delta type round-trips");
    context.expect(decoded.positions.x_i64[2] == 5000000000LL,
                   "int64 x delta stream round-trips");
}

void test_point_tile_with_rgb_attributes(TestContext& context) {
    opx::PointTile tile = make_int32_tile();
    tile.schema.add_uint16("red");
    tile.schema.add_uint16("green");
    tile.schema.add_uint16("blue");
    tile.set_attribute<std::uint16_t>("red", {65535, 60000, 50000});
    tile.set_attribute<std::uint16_t>("green", {10000, 20000, 30000});
    tile.set_attribute<std::uint16_t>("blue", {5000, 7000, 9000});

    const opx::PointTile decoded = deserialize_tile(serialize_tile(tile));
    const opx::AttributeValueStream* red = find_stream(decoded, "red");
    const opx::AttributeValueStream* blue = find_stream(decoded, "blue");
    context.expect(red != nullptr && blue != nullptr,
                   "RGB attribute streams are present");
    context.expect(red != nullptr && red->unsigned_values[0] == 65535,
                   "red stream round-trips");
    context.expect(blue != nullptr && blue->unsigned_values[2] == 9000,
                   "blue stream round-trips");
}

void test_point_tile_with_classification(TestContext& context) {
    opx::PointTile tile = make_int32_tile();
    tile.schema.add_uint8("classification");
    tile.set_attribute<std::uint8_t>("classification", {2, 2, 6});

    const opx::PointTile decoded = deserialize_tile(serialize_tile(tile));
    const opx::AttributeValueStream* classification =
        find_stream(decoded, "classification");
    context.expect(classification != nullptr,
                   "classification stream is present");
    context.expect(classification != nullptr &&
                       classification->unsigned_values[2] == 6,
                   "classification stream round-trips");
}

void test_point_tile_uncompressed_backward_compatibility(TestContext& context) {
    opx::PointTile tile = make_int32_tile();
    tile.version_minor = 0;

    const opx::PointTile decoded = deserialize_tile(serialize_tile(tile));
    context.expect(decoded.version_minor == 0,
                   "PointTile 1.0 layout remains readable");
    context.expect(decoded.stream_compression.size() ==
                       opx::point_tile_stream_count(decoded),
                   "PointTile 1.0 read exposes implicit None compression");
    context.expect(decoded.stream_compression[0].codec ==
                       opx::CompressionCodec::None,
                   "PointTile 1.0 streams are implicit None codec");
}

void test_point_tile_with_rle_classification(TestContext& context) {
    const opx::PointTile decoded =
        deserialize_tile(serialize_tile(make_compressed_classification_tile()));
    const opx::AttributeValueStream* classification =
        find_stream(decoded, "classification");
    const std::uint32_t stream_index =
        opx::point_tile_attribute_stream_index(decoded, "classification");

    context.expect(classification != nullptr,
                   "RLE classification stream is present");
    context.expect(classification != nullptr &&
                       classification->unsigned_values[2] == 2,
                   "RLE classification stream round-trips");
    context.expect(decoded.stream_compression[stream_index].codec ==
                       opx::CompressionCodec::RleUInt8,
                   "RLE compression descriptor round-trips");
}

void test_point_tile_with_zstd_classification(TestContext& context) {
    const opx::PointTile tile = make_zstd_classification_tile();
    if (!opx::zstd_support_built()) {
        context.expect(throws_tile_write_error(tile),
                       "Zstd PointTile write fails clearly when disabled");
        return;
    }

    const opx::PointTile decoded = deserialize_tile(serialize_tile(tile));
    const opx::AttributeValueStream* classification =
        find_stream(decoded, "classification");
    const std::uint32_t stream_index =
        opx::point_tile_attribute_stream_index(decoded, "classification");

    context.expect(classification != nullptr,
                   "Zstd classification stream is present");
    context.expect(classification != nullptr &&
                       classification->unsigned_values[2] == 6,
                   "Zstd classification stream round-trips");
    context.expect(decoded.stream_compression[stream_index].codec ==
                       opx::CompressionCodec::Zstd,
                   "Zstd compression descriptor round-trips");
}

void test_malformed_zstd_payload_failure(TestContext& context) {
    opx::PointTile tile = make_int32_tile();
    tile.schema.add_uint8("classification");
    tile.set_attribute<std::uint8_t>("classification", {2, 2, 6});
    std::string bytes = serialize_tile(tile);
    const std::size_t descriptor_offset =
        static_cast<std::size_t>(opx::kPointTileHeaderSize +
                                 opx::attribute_schema_serialized_size(
                                     tile.schema));
    const std::size_t stream_index =
        opx::point_tile_attribute_stream_index(tile, "classification");
    write_u32_le(bytes,
                 descriptor_offset +
                     stream_index *
                         opx::kCompressionDescriptorSerializedSize,
                 opx::compression_codec_value(opx::CompressionCodec::Zstd));

    context.expect(throws_tile_read_error(bytes),
                   "malformed or unsupported Zstd payload is rejected");
}

void test_zstd_metadata_read_without_decompress(TestContext& context) {
    opx::PointTile tile = make_int32_tile();
    tile.schema.add_uint8("classification");
    tile.set_attribute<std::uint8_t>("classification", {2, 2, 6});
    std::string bytes = serialize_tile(tile);
    const std::size_t descriptor_offset =
        static_cast<std::size_t>(opx::kPointTileHeaderSize +
                                 opx::attribute_schema_serialized_size(
                                     tile.schema));
    const std::size_t stream_index =
        opx::point_tile_attribute_stream_index(tile, "classification");
    write_u32_le(bytes,
                 descriptor_offset +
                     stream_index *
                         opx::kCompressionDescriptorSerializedSize,
                 opx::compression_codec_value(opx::CompressionCodec::Zstd));

    std::istringstream input(bytes, std::ios::in | std::ios::binary);
    const opx::PointTile metadata =
        opx::read_point_tile_metadata(input,
                                      static_cast<std::uint64_t>(bytes.size()));
    context.expect(metadata.stream_compression[stream_index].codec ==
                       opx::CompressionCodec::Zstd,
                   "PointTile metadata reader reports Zstd without "
                   "decompressing");
}

void test_wrong_compressed_size_failure(TestContext& context) {
    const opx::PointTile tile = make_compressed_classification_tile();
    std::string bytes = serialize_tile(tile);
    const std::size_t descriptor_offset =
        static_cast<std::size_t>(opx::kPointTileHeaderSize +
                                 opx::attribute_schema_serialized_size(
                                     tile.schema));
    const std::size_t stream_index =
        opx::point_tile_attribute_stream_index(tile, "classification");
    write_u64_le(bytes,
                 descriptor_offset +
                     stream_index *
                         opx::kCompressionDescriptorSerializedSize +
                     16U,
                 1);

    context.expect(throws_tile_read_error(bytes),
                   "wrong compressed_size is rejected");
}

void test_wrong_uncompressed_size_failure(TestContext& context) {
    const opx::PointTile tile = make_compressed_classification_tile();
    std::string bytes = serialize_tile(tile);
    const std::size_t descriptor_offset =
        static_cast<std::size_t>(opx::kPointTileHeaderSize +
                                 opx::attribute_schema_serialized_size(
                                     tile.schema));
    const std::size_t stream_index =
        opx::point_tile_attribute_stream_index(tile, "classification");
    write_u64_le(bytes,
                 descriptor_offset +
                     stream_index *
                         opx::kCompressionDescriptorSerializedSize +
                     8U,
                 99);

    context.expect(throws_tile_read_error(bytes),
                   "wrong uncompressed_size is rejected");
}

void test_unsupported_stream_codec_failure(TestContext& context) {
    opx::PointTile tile = make_int32_tile();
    tile.stream_compression.resize(opx::point_tile_stream_count(tile));
    tile.stream_compression[0].codec = opx::CompressionCodec::Zstd;

    context.expect(!opx::validate_point_tile(tile).ok(),
                   "unsupported PointTile stream codec is rejected");
}

void test_point_tile_with_gps_time_float64(TestContext& context) {
    opx::PointTile tile = make_int32_tile();
    tile.schema.add_float64("gps_time");
    tile.set_attribute<double>("gps_time", {123.25, 124.5, 125.75});

    const opx::PointTile decoded = deserialize_tile(serialize_tile(tile));
    const opx::AttributeValueStream* gps_time =
        find_stream(decoded, "gps_time");
    context.expect(gps_time != nullptr, "gps_time stream is present");
    context.expect(gps_time != nullptr && gps_time->float_values[1] == 124.5,
                   "gps_time float64 stream round-trips");
}

void test_mismatched_point_count_failure(TestContext& context) {
    opx::PointTile tile = make_int32_tile();
    tile.point_count = 4;

    context.expect(!opx::validate_point_tile(tile).ok(),
                   "mismatched point_count is rejected");
}

void test_truncated_tile_payload_failure(TestContext& context) {
    const std::string bytes = serialize_tile(make_int32_tile());
    context.expect(throws_tile_read_error(bytes.substr(0, bytes.size() - 1U)),
                   "truncated PointTile payload is rejected");
}

void test_unsupported_tile_flags_failure(TestContext& context) {
    opx::PointTile tile = make_int32_tile();
    tile.flags = 1;

    context.expect(!opx::validate_point_tile(tile).ok(),
                   "unsupported PointTile flags are rejected");
}

void test_invalid_tile_magic_failure(TestContext& context) {
    std::string bytes = serialize_tile(make_int32_tile());
    bytes[0] = 'X';

    context.expect(throws_tile_read_error(bytes),
                   "invalid PointTile magic is rejected");
}

} // namespace

int main() {
    TestContext context;

    try {
        test_valid_schema_roundtrip(context);
        test_duplicate_attribute_name_failure(context);
        test_invalid_empty_attribute_name(context);
        test_invalid_component_count(context);
        test_invalid_scale_denominator(context);
        test_point_tile_with_int32_deltas(context);
        test_point_tile_with_int64_deltas(context);
        test_point_tile_with_rgb_attributes(context);
        test_point_tile_with_classification(context);
        test_point_tile_uncompressed_backward_compatibility(context);
        test_point_tile_with_rle_classification(context);
        test_point_tile_with_zstd_classification(context);
        test_malformed_zstd_payload_failure(context);
        test_zstd_metadata_read_without_decompress(context);
        test_wrong_compressed_size_failure(context);
        test_wrong_uncompressed_size_failure(context);
        test_unsupported_stream_codec_failure(context);
        test_point_tile_with_gps_time_float64(context);
        test_mismatched_point_count_failure(context);
        test_truncated_tile_payload_failure(context);
        test_unsupported_tile_flags_failure(context);
        test_invalid_tile_magic_failure(context);
    } catch (const std::exception& error) {
        std::cerr << "Unhandled exception: " << error.what() << '\n';
        return 1;
    }

    if (context.failures != 0) {
        std::cerr << context.failures << " test failure(s)\n";
        return 1;
    }

    std::cout << "All AttributeSchema and PointTile tests passed\n";
    return 0;
}
