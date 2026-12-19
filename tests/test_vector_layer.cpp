#include <opx/opx.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iostream>
#include <sstream>
#include <string>
#include <utility>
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
    const std::array<char, 8> padding{};
    std::uint64_t remaining = target_offset - current_offset;
    while (remaining != 0) {
        const std::size_t chunk =
            static_cast<std::size_t>(std::min<std::uint64_t>(
                remaining, padding.size()));
        opx::io::write_bytes(output, padding.data(), chunk);
        remaining -= chunk;
    }
}

std::string serialize_vector_layer(const opx::VectorLayerBlock& layer) {
    std::ostringstream output(std::ios::out | std::ios::binary);
    opx::write_vector_layer_block(output, layer);
    return output.str();
}

opx::VectorLayerBlock deserialize_vector_layer(const std::string& bytes) {
    std::istringstream input(bytes, std::ios::in | std::ios::binary);
    return opx::read_vector_layer_block(
        input, static_cast<std::uint64_t>(bytes.size()));
}

opx::MetadataValue metadata_string(std::string value) {
    opx::MetadataValue metadata_value;
    metadata_value.type = opx::MetadataValueType::String;
    metadata_value.string_value = std::move(value);
    return metadata_value;
}

opx::CrsBlock make_test_crs() {
    opx::CrsBlock crs;
    crs.local_engineering_crs_name = "OPX vector test CRS";
    crs.coordinate_model.unit_name = "integer_unit";
    crs.coordinate_model.scale_x = opx::RationalScale{1, 1};
    crs.coordinate_model.scale_y = opx::RationalScale{1, 1};
    crs.coordinate_model.scale_z = opx::RationalScale{1, 1};
    return crs;
}

opx::MetadataBlock make_metadata() {
    opx::MetadataBlock metadata;
    metadata.set_string("format.name", "OPX");
    metadata.set_string("test.name", "vector-layer");
    return metadata;
}

void assign_uuid(opx::BlockDescriptor& descriptor,
                 std::uint8_t prefix) noexcept {
    for (std::size_t i = 0; i < sizeof(descriptor.uuid); ++i) {
        descriptor.uuid[i] = static_cast<std::uint8_t>(prefix + i);
    }
}

std::array<std::uint8_t, 16> descriptor_uuid(
    const opx::BlockDescriptor& descriptor) {
    std::array<std::uint8_t, 16> uuid{};
    std::copy(std::begin(descriptor.uuid),
              std::end(descriptor.uuid),
              uuid.begin());
    return uuid;
}

opx::VectorFeature make_line_feature(std::uint64_t feature_id = 1) {
    opx::VectorFeature feature;
    feature.feature_id = feature_id;
    opx::VectorGeometryPart part;
    part.points = {opx::VectorPoint{0, 0, 0},
                   opx::VectorPoint{10, 0, 0},
                   opx::VectorPoint{20, 5, 0}};
    feature.parts.push_back(std::move(part));
    return feature;
}

opx::VectorLayerBlock make_linestring_layer() {
    opx::VectorLayerBlock layer;
    layer.geometry_type = opx::VectorGeometryType::LineString;
    layer.layer_name = "test-lines";
    layer.layer_metadata.set_string("layer.kind", "test");
    layer.features.push_back(make_line_feature());
    return layer;
}

opx::VectorLayerBlock make_polygon_layer() {
    opx::VectorLayerBlock layer;
    layer.geometry_type = opx::VectorGeometryType::Polygon;
    layer.layer_name = "test-polygons";

    opx::VectorFeature feature;
    feature.feature_id = 10;
    opx::VectorGeometryPart ring;
    ring.points = {opx::VectorPoint{0, 0, 0},
                   opx::VectorPoint{10, 0, 0},
                   opx::VectorPoint{10, 10, 0},
                   opx::VectorPoint{0, 0, 0}};
    feature.parts.push_back(std::move(ring));
    layer.features.push_back(std::move(feature));
    return layer;
}

opx::VectorLayerBlock make_multiline_layer() {
    opx::VectorLayerBlock layer;
    layer.geometry_type = opx::VectorGeometryType::MultiLineString;
    layer.layer_name = "test-multilines";

    opx::VectorFeature feature;
    feature.feature_id = 11;
    opx::VectorGeometryPart first;
    first.points = {opx::VectorPoint{0, 0, 0},
                    opx::VectorPoint{10, 0, 0}};
    opx::VectorGeometryPart second;
    second.points = {opx::VectorPoint{0, 5, 0},
                     opx::VectorPoint{10, 5, 0},
                     opx::VectorPoint{20, 5, 0}};
    feature.parts.push_back(std::move(first));
    feature.parts.push_back(std::move(second));
    layer.features.push_back(std::move(feature));
    return layer;
}

opx::VectorLayerBlock make_multipolygon_layer() {
    opx::VectorLayerBlock layer;
    layer.geometry_type = opx::VectorGeometryType::MultiPolygon;
    layer.layer_name = "test-multipolygons";

    opx::VectorFeature feature;
    feature.feature_id = 12;
    opx::VectorGeometryPart first;
    first.points = {opx::VectorPoint{0, 0, 0},
                    opx::VectorPoint{10, 0, 0},
                    opx::VectorPoint{10, 10, 0},
                    opx::VectorPoint{0, 0, 0}};
    opx::VectorGeometryPart second;
    second.points = {opx::VectorPoint{20, 20, 0},
                     opx::VectorPoint{30, 20, 0},
                     opx::VectorPoint{30, 30, 0},
                     opx::VectorPoint{20, 20, 0}};
    feature.parts.push_back(std::move(first));
    feature.parts.push_back(std::move(second));
    layer.features.push_back(std::move(feature));
    return layer;
}

opx::VectorLayerBlock make_text_label_layer() {
    opx::VectorLayerBlock layer;
    layer.geometry_type = opx::VectorGeometryType::TextLabel;
    layer.layer_name = "test-labels";

    opx::VectorFeature feature;
    feature.feature_id = 20;
    feature.text = "control point A";
    opx::VectorGeometryPart anchor;
    anchor.points = {opx::VectorPoint{5, 6, 7}};
    feature.parts.push_back(std::move(anchor));
    layer.features.push_back(std::move(feature));
    return layer;
}

void write_dataset_with_vector(const std::filesystem::path& path) {
    std::filesystem::remove(path);

    const opx::CrsBlock crs = make_test_crs();
    const opx::MetadataBlock metadata = make_metadata();
    const opx::VectorLayerBlock vector_layer = make_linestring_layer();

    constexpr std::uint32_t descriptor_count = 3;
    const std::uint64_t root_directory_offset =
        opx::kSuperblockSerializedSize;
    const std::uint64_t crs_payload_offset =
        root_directory_offset +
        opx::root_directory_serialized_size(descriptor_count);
    const std::uint64_t crs_payload_size = opx::crs_block_serialized_size(crs);
    const std::uint64_t metadata_payload_offset =
        align_up_to_8(crs_payload_offset + crs_payload_size);
    const std::uint64_t metadata_payload_size =
        opx::metadata_block_serialized_size(metadata);
    const std::uint64_t vector_payload_offset =
        align_up_to_8(metadata_payload_offset + metadata_payload_size);
    const std::uint64_t vector_payload_size =
        opx::vector_layer_block_serialized_size(vector_layer);
    const std::uint64_t file_size =
        align_up_to_8(vector_payload_offset + vector_payload_size);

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

    opx::BlockDescriptor vector_descriptor = opx::make_block_descriptor(
        opx::BlockType::VectorLayer,
        vector_payload_offset,
        vector_payload_size);
    assign_uuid(vector_descriptor, 0xC0U);
    directory.descriptors.push_back(vector_descriptor);

    std::ofstream output(path, std::ios::binary | std::ios::trunc);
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
    write_zero_padding_to(output,
                          metadata_payload_offset + metadata_payload_size,
                          vector_payload_offset);
    opx::write_vector_layer_block(output, vector_layer);
    write_zero_padding_to(output,
                          vector_payload_offset + vector_payload_size,
                          file_size);
}

void test_linestring_roundtrip(TestContext& context) {
    const opx::VectorLayerBlock decoded =
        deserialize_vector_layer(serialize_vector_layer(make_linestring_layer()));
    context.expect(decoded.geometry_type == opx::VectorGeometryType::LineString,
                   "LineString geometry type round-trips");
    context.expect(decoded.features.size() == 1,
                   "LineString feature count round-trips");
    context.expect(!decoded.features.empty() &&
                       decoded.features.front().parts.front().points.size() ==
                           3,
                   "LineString points round-trip");
}

void test_polygon_roundtrip(TestContext& context) {
    const opx::VectorLayerBlock decoded =
        deserialize_vector_layer(serialize_vector_layer(make_polygon_layer()));
    context.expect(decoded.geometry_type == opx::VectorGeometryType::Polygon,
                   "Polygon geometry type round-trips");
    context.expect(!decoded.features.empty() &&
                       decoded.features.front().parts.front().points.size() ==
                           4,
                   "Polygon ring points round-trip");
}

void test_multiline_roundtrip(TestContext& context) {
    const opx::VectorLayerBlock decoded =
        deserialize_vector_layer(serialize_vector_layer(make_multiline_layer()));
    context.expect(decoded.geometry_type ==
                       opx::VectorGeometryType::MultiLineString,
                   "MultiLineString geometry type round-trips");
    context.expect(!decoded.features.empty() &&
                       decoded.features.front().parts.size() == 2,
                   "MultiLineString parts round-trip");
}

void test_multipolygon_roundtrip(TestContext& context) {
    const opx::VectorLayerBlock decoded = deserialize_vector_layer(
        serialize_vector_layer(make_multipolygon_layer()));
    context.expect(decoded.geometry_type ==
                       opx::VectorGeometryType::MultiPolygon,
                   "MultiPolygon geometry type round-trips");
    context.expect(!decoded.features.empty() &&
                       decoded.features.front().parts.size() == 2,
                   "MultiPolygon rings round-trip");
}

void test_text_label_roundtrip(TestContext& context) {
    const opx::VectorLayerBlock decoded = deserialize_vector_layer(
        serialize_vector_layer(make_text_label_layer()));
    context.expect(decoded.geometry_type == opx::VectorGeometryType::TextLabel,
                   "TextLabel geometry type round-trips");
    context.expect(!decoded.features.empty() &&
                       decoded.features.front().text == "control point A",
                   "TextLabel text round-trips");
}

void test_feature_attributes_roundtrip(TestContext& context) {
    opx::VectorLayerBlock layer = make_linestring_layer();
    layer.features.front().attributes.push_back(
        opx::MetadataEntry{"feature.name", metadata_string("centerline")});

    const opx::VectorLayerBlock decoded =
        deserialize_vector_layer(serialize_vector_layer(layer));
    context.expect(!decoded.features.empty() &&
                       decoded.features.front().attributes.size() == 1,
                   "feature attribute count round-trips");
    context.expect(!decoded.features.empty() &&
                       decoded.features.front()
                               .attributes.front()
                               .value.string_value == "centerline",
                   "feature string attribute round-trips");
}

void test_layer_metadata_roundtrip(TestContext& context) {
    const opx::VectorLayerBlock decoded =
        deserialize_vector_layer(serialize_vector_layer(make_linestring_layer()));
    context.expect(decoded.layer_metadata.get_string("layer.kind") == "test",
                   "layer metadata round-trips");
}

void test_linked_point_tile_uuid_roundtrip(TestContext& context) {
    opx::BlockDescriptor point_tile_descriptor = opx::make_block_descriptor(
        opx::BlockType::PointTile, 1024, 128);
    assign_uuid(point_tile_descriptor, 0xD0U);

    opx::RootDirectory directory;
    directory.descriptors.push_back(point_tile_descriptor);

    opx::VectorLayerBlock layer = make_linestring_layer();
    layer.features.front().linked_point_tile_uuids.push_back(
        descriptor_uuid(point_tile_descriptor));
    context.expect(opx::validate_vector_layer_block(layer, &directory).ok(),
                   "linked PointTile UUID validates");

    const opx::VectorLayerBlock decoded =
        deserialize_vector_layer(serialize_vector_layer(layer));
    context.expect(!decoded.features.empty() &&
                       decoded.features.front()
                               .linked_point_tile_uuids.size() == 1,
                   "linked PointTile UUID round-trips");
}

void test_linked_image_uuid_roundtrip(TestContext& context) {
    opx::BlockDescriptor image_descriptor = opx::make_block_descriptor(
        opx::BlockType::Image, 2048, 256);
    assign_uuid(image_descriptor, 0xE0U);

    opx::RootDirectory directory;
    directory.descriptors.push_back(image_descriptor);

    opx::VectorLayerBlock layer = make_linestring_layer();
    layer.features.front().linked_image_uuids.push_back(
        descriptor_uuid(image_descriptor));
    context.expect(opx::validate_vector_layer_block(layer, &directory).ok(),
                   "linked Image UUID validates");

    const opx::VectorLayerBlock decoded =
        deserialize_vector_layer(serialize_vector_layer(layer));
    context.expect(!decoded.features.empty() &&
                       decoded.features.front().linked_image_uuids.size() == 1,
                   "linked Image UUID round-trips");
}

void test_invalid_empty_layer_name(TestContext& context) {
    opx::VectorLayerBlock layer = make_linestring_layer();
    layer.layer_name.clear();
    context.expect(!opx::validate_vector_layer_block(layer).ok(),
                   "empty layer name fails validation");
}

void test_duplicate_feature_id(TestContext& context) {
    opx::VectorLayerBlock layer = make_linestring_layer();
    layer.features.push_back(make_line_feature(1));
    context.expect(!opx::validate_vector_layer_block(layer).ok(),
                   "duplicate feature_id fails validation");
}

void test_invalid_linestring_one_point(TestContext& context) {
    opx::VectorLayerBlock layer = make_linestring_layer();
    layer.features.front().parts.front().points.resize(1);
    context.expect(!opx::validate_vector_layer_block(layer).ok(),
                   "LineString with one point fails validation");
}

void test_invalid_polygon_not_closed(TestContext& context) {
    opx::VectorLayerBlock layer = make_polygon_layer();
    layer.features.front().parts.front().points.back() =
        opx::VectorPoint{0, 1, 0};
    context.expect(!opx::validate_vector_layer_block(layer).ok(),
                   "open Polygon ring fails validation");
}

void test_invalid_text_label_without_text(TestContext& context) {
    opx::VectorLayerBlock layer = make_text_label_layer();
    layer.features.front().text.clear();
    context.expect(!opx::validate_vector_layer_block(layer).ok(),
                   "TextLabel without text fails validation");
}

void test_truncated_vector_payload(TestContext& context) {
    std::string bytes = serialize_vector_layer(make_linestring_layer());
    bytes.pop_back();

    bool threw = false;
    try {
        (void)deserialize_vector_layer(bytes);
    } catch (const std::exception&) {
        threw = true;
    }
    context.expect(threw, "truncated VectorLayer payload fails to read");
}

void test_dataset_reads_vector_layers(TestContext& context) {
    const std::filesystem::path path = test_path("opx-vector-dataset.opx");
    write_dataset_with_vector(path);

    const opx::Dataset dataset = opx::open_dataset(path);
    const std::vector<opx::VectorLayerBlock> layers =
        dataset.vector_layers();
    context.expect(layers.size() == 1, "Dataset reads VectorLayer blocks");
    context.expect(!layers.empty() && layers.front().layer_name == "test-lines",
                   "Dataset exposes VectorLayer contents");

    std::filesystem::remove(path);
}

} // namespace

int main() {
    TestContext context;

    try {
        test_linestring_roundtrip(context);
        test_polygon_roundtrip(context);
        test_multiline_roundtrip(context);
        test_multipolygon_roundtrip(context);
        test_text_label_roundtrip(context);
        test_feature_attributes_roundtrip(context);
        test_layer_metadata_roundtrip(context);
        test_linked_point_tile_uuid_roundtrip(context);
        test_linked_image_uuid_roundtrip(context);
        test_invalid_empty_layer_name(context);
        test_duplicate_feature_id(context);
        test_invalid_linestring_one_point(context);
        test_invalid_polygon_not_closed(context);
        test_invalid_text_label_without_text(context);
        test_truncated_vector_payload(context);
        test_dataset_reads_vector_layers(context);
    } catch (const std::exception& error) {
        std::cerr << "Unhandled exception: " << error.what() << '\n';
        return 1;
    }

    if (context.failures != 0) {
        std::cerr << context.failures << " test failure(s)\n";
        return 1;
    }

    std::cout << "All VectorLayer tests passed\n";
    return 0;
}
