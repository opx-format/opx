#include <opx/opx.hpp>

#include <cstddef>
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

constexpr std::uint64_t kDirectoryOffset = opx::kSuperblockSerializedSize;
constexpr std::uint64_t kPointTileOffset = 1024;
constexpr std::uint64_t kPointTileSize = 256;

opx::BlockDescriptor make_point_tile_descriptor() {
    opx::BlockDescriptor descriptor = opx::make_block_descriptor(
        opx::BlockType::PointTile, kPointTileOffset, kPointTileSize);
    for (std::size_t i = 0; i < sizeof(descriptor.uuid); ++i) {
        descriptor.uuid[i] = static_cast<std::uint8_t>(0xC0U + i);
    }
    return descriptor;
}

opx::SpatialIndex make_spatial_index() {
    const opx::BlockDescriptor point_tile = make_point_tile_descriptor();

    opx::SpatialIndex index;
    index.root_bbox_min = opx::IntVector3{0, 0, 0};
    index.root_bbox_max = opx::IntVector3{100, 100, 100};

    opx::SpatialNodeDescriptor node;
    node.node_id = 1;
    node.lod_level = 0;
    node.bbox_min = opx::IntVector3{10, 10, 10};
    node.bbox_max = opx::IntVector3{20, 20, 20};
    node.point_count = 3;
    node.point_tile_payload_offset = point_tile.payload_offset;
    node.point_tile_payload_size = point_tile.payload_size;
    for (std::size_t i = 0; i < sizeof(node.point_tile_block_uuid); ++i) {
        node.point_tile_block_uuid[i] = point_tile.uuid[i];
    }
    index.nodes.push_back(node);
    return index;
}

opx::RootDirectory make_directory_with_point_tile() {
    opx::RootDirectory directory;
    directory.descriptors.push_back(make_point_tile_descriptor());
    return directory;
}

std::string serialize(const opx::SpatialIndex& index) {
    std::ostringstream output(std::ios::out | std::ios::binary);
    opx::write_spatial_index(output, index);
    return output.str();
}

opx::SpatialIndex deserialize(const std::string& bytes) {
    std::istringstream input(bytes, std::ios::in | std::ios::binary);
    return opx::read_spatial_index(
        input, static_cast<std::uint64_t>(bytes.size()));
}

bool throws_spatial_index_read_error(const std::string& bytes) {
    try {
        (void)deserialize(bytes);
    } catch (const opx::io::BinaryIoError&) {
        return true;
    } catch (const opx::OpxFormatError&) {
        return true;
    }
    return false;
}

void test_valid_spatial_index_roundtrip(TestContext& context) {
    const opx::SpatialIndex index = make_spatial_index();
    const std::string bytes = serialize(index);
    context.expect(bytes.size() == opx::spatial_index_serialized_size(index),
                   "SpatialIndex serialized size is stable");

    const opx::SpatialIndex decoded = deserialize(bytes);
    context.expect(decoded.nodes.size() == 1,
                   "SpatialIndex node count round-trips");
    context.expect(decoded.nodes[0].point_tile_payload_offset ==
                       kPointTileOffset,
                   "SpatialIndex node payload offset round-trips");
    context.expect(decoded.nodes[0].point_tile_payload_size == kPointTileSize,
                   "SpatialIndex node payload size round-trips");
}

void test_bbox_query_returns_matching_nodes(TestContext& context) {
    const opx::SpatialIndex index = make_spatial_index();
    const auto hits = index.query_box(opx::IntVector3{15, 15, 15},
                                      opx::IntVector3{16, 16, 16});
    context.expect(hits.size() == 1,
                   "bbox query returns intersecting node");
    context.expect(!hits.empty() && hits[0]->node_id == 1,
                   "bbox query returns the expected node");
}

void test_bbox_query_excludes_non_overlapping_nodes(TestContext& context) {
    const opx::SpatialIndex index = make_spatial_index();
    const auto hits = index.query_box(opx::IntVector3{50, 50, 50},
                                      opx::IntVector3{60, 60, 60});
    context.expect(hits.empty(),
                   "bbox query excludes non-overlapping node");
}

void test_invalid_bbox_min_greater_than_max(TestContext& context) {
    opx::SpatialIndex index = make_spatial_index();
    index.nodes[0].bbox_min.x = 30;
    index.nodes[0].bbox_max.x = 20;

    context.expect(!opx::validate_spatial_index(index).ok(),
                   "invalid node bbox is rejected");
}

void test_missing_required_spatial_index_block(TestContext& context) {
    opx::RootDirectory directory;
    const std::uint64_t metadata_offset =
        kDirectoryOffset + opx::root_directory_serialized_size(1);
    directory.descriptors.push_back(opx::make_block_descriptor(
        opx::BlockType::Metadata, metadata_offset, 8,
        opx::kBlockFlagRequired));

    opx::OpxSuperblock superblock =
        opx::make_default_superblock(metadata_offset + 8);
    superblock.root_directory_offset = kDirectoryOffset;
    superblock.feature_flags = opx::kFeatureRequiresSpatialIndexBlock;

    const opx::ValidationResult result = opx::validate_root_directory(
        directory, superblock, kDirectoryOffset);
    context.expect(!result.ok(),
                   "missing required SpatialIndex block is rejected");
}

void test_node_referencing_missing_point_tile(TestContext& context) {
    opx::RootDirectory directory;
    directory.descriptors.push_back(opx::make_block_descriptor(
        opx::BlockType::Metadata, 2048, 8));

    const opx::SpatialIndex index = make_spatial_index();
    const opx::ValidationResult result =
        opx::validate_spatial_index(index, &directory, 4096);
    context.expect(!result.ok(),
                   "node referencing missing PointTile is rejected");
}

void test_truncated_spatial_index_payload(TestContext& context) {
    const std::string bytes = serialize(make_spatial_index());
    context.expect(throws_spatial_index_read_error(
                       bytes.substr(0, bytes.size() - 1U)),
                   "truncated SpatialIndex payload is rejected");
}

void test_unsupported_spatial_index_flags(TestContext& context) {
    opx::SpatialIndex index = make_spatial_index();
    index.flags = 1;

    context.expect(!opx::validate_spatial_index(index).ok(),
                   "unsupported SpatialIndex flags are rejected");

    index.flags = 0;
    index.nodes[0].flags = 1;
    context.expect(!opx::validate_spatial_index(index).ok(),
                   "unsupported SpatialNode flags are rejected");
}

void test_node_reference_to_existing_point_tile(TestContext& context) {
    const opx::SpatialIndex index = make_spatial_index();
    const opx::RootDirectory directory = make_directory_with_point_tile();
    const opx::ValidationResult result =
        opx::validate_spatial_index(index, &directory, 4096);
    context.expect(result.ok(),
                   "node reference to existing PointTile is valid");
}

} // namespace

int main() {
    TestContext context;

    try {
        test_valid_spatial_index_roundtrip(context);
        test_bbox_query_returns_matching_nodes(context);
        test_bbox_query_excludes_non_overlapping_nodes(context);
        test_invalid_bbox_min_greater_than_max(context);
        test_missing_required_spatial_index_block(context);
        test_node_referencing_missing_point_tile(context);
        test_truncated_spatial_index_payload(context);
        test_unsupported_spatial_index_flags(context);
        test_node_reference_to_existing_point_tile(context);
    } catch (const std::exception& error) {
        std::cerr << "Unhandled exception: " << error.what() << '\n';
        return 1;
    }

    if (context.failures != 0) {
        std::cerr << context.failures << " test failure(s)\n";
        return 1;
    }

    std::cout << "All SpatialIndex tests passed\n";
    return 0;
}
