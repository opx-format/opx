#include <opx/spatial_index.hpp>

#include <opx/binary_io.hpp>
#include <opx/validation.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <ios>
#include <limits>
#include <string>
#include <utility>

namespace opx {

namespace {

bool checked_add(std::uint64_t left,
                 std::uint64_t right,
                 std::uint64_t& result) noexcept {
    if (right > std::numeric_limits<std::uint64_t>::max() - left) {
        return false;
    }
    result = left + right;
    return true;
}

bool checked_mul(std::uint64_t left,
                 std::uint64_t right,
                 std::uint64_t& result) noexcept {
    if (left != 0 &&
        right > std::numeric_limits<std::uint64_t>::max() / left) {
        return false;
    }
    result = left * right;
    return true;
}

void throw_if_invalid(ValidationResult result) {
    if (!result.ok()) {
        throw OpxFormatError(std::move(result));
    }
}

class PayloadReader {
public:
    PayloadReader(std::istream& input, std::uint64_t remaining) noexcept
        : input_(input), bounded_(remaining != 0), remaining_(remaining) {}

    [[nodiscard]] std::uint64_t remaining() const noexcept {
        return remaining_;
    }

    void read(void* data, std::size_t size) {
        require(size);
        io::read_bytes(input_, data, size);
        consume(size);
    }

    std::uint16_t read_u16() {
        require(2);
        const std::uint16_t value = io::read_u16_le(input_);
        consume(2);
        return value;
    }

    std::uint32_t read_u32() {
        require(4);
        const std::uint32_t value = io::read_u32_le(input_);
        consume(4);
        return value;
    }

    std::uint64_t read_u64() {
        require(8);
        const std::uint64_t value = io::read_u64_le(input_);
        consume(8);
        return value;
    }

    std::int64_t read_i64() {
        require(8);
        const std::int64_t value = io::read_i64_le(input_);
        consume(8);
        return value;
    }

private:
    void require(std::uint64_t size) const {
        if (bounded_ && size > remaining_) {
            throw io::BinaryIoError("Truncated SpatialIndex payload.");
        }
    }

    void consume(std::uint64_t size) noexcept {
        if (bounded_) {
            remaining_ -= size;
        }
    }

    std::istream& input_;
    bool bounded_;
    std::uint64_t remaining_;
};

IntVector3 read_vector3(PayloadReader& reader) {
    IntVector3 value;
    value.x = reader.read_i64();
    value.y = reader.read_i64();
    value.z = reader.read_i64();
    return value;
}

void write_vector3(std::ostream& output, const IntVector3& value) {
    io::write_i64_le(output, value.x);
    io::write_i64_le(output, value.y);
    io::write_i64_le(output, value.z);
}

SpatialNodeDescriptor read_node(PayloadReader& reader) {
    SpatialNodeDescriptor node;
    node.node_id = reader.read_u64();
    node.parent_node_id = reader.read_u64();
    node.lod_level = reader.read_u32();
    node.child_mask = reader.read_u32();
    node.bbox_min = read_vector3(reader);
    node.bbox_max = read_vector3(reader);
    node.point_count = reader.read_u64();
    reader.read(node.point_tile_block_uuid,
                sizeof(node.point_tile_block_uuid));
    node.point_tile_payload_offset = reader.read_u64();
    node.point_tile_payload_size = reader.read_u64();
    node.flags = reader.read_u64();
    return node;
}

void write_node(std::ostream& output, const SpatialNodeDescriptor& node) {
    io::write_u64_le(output, node.node_id);
    io::write_u64_le(output, node.parent_node_id);
    io::write_u32_le(output, node.lod_level);
    io::write_u32_le(output, node.child_mask);
    write_vector3(output, node.bbox_min);
    write_vector3(output, node.bbox_max);
    io::write_u64_le(output, node.point_count);
    io::write_bytes(output,
                    node.point_tile_block_uuid,
                    sizeof(node.point_tile_block_uuid));
    io::write_u64_le(output, node.point_tile_payload_offset);
    io::write_u64_le(output, node.point_tile_payload_size);
    io::write_u64_le(output, node.flags);
}

} // namespace

std::vector<const SpatialNodeDescriptor*> SpatialIndex::query_box(
    const IntVector3& bbox_min,
    const IntVector3& bbox_max) const {
    std::vector<const SpatialNodeDescriptor*> hits;
    if (!bbox_is_valid(bbox_min, bbox_max)) {
        return hits;
    }

    for (const SpatialNodeDescriptor& node : nodes) {
        if (bbox_intersects(bbox_min, bbox_max, node.bbox_min,
                            node.bbox_max)) {
            hits.push_back(&node);
        }
    }
    return hits;
}

bool bbox_is_valid(const IntVector3& bbox_min,
                   const IntVector3& bbox_max) noexcept {
    return bbox_min.x <= bbox_max.x && bbox_min.y <= bbox_max.y &&
           bbox_min.z <= bbox_max.z;
}

bool bbox_intersects(const IntVector3& left_min,
                     const IntVector3& left_max,
                     const IntVector3& right_min,
                     const IntVector3& right_max) noexcept {
    if (!bbox_is_valid(left_min, left_max) ||
        !bbox_is_valid(right_min, right_max)) {
        return false;
    }
    return left_min.x <= right_max.x && left_max.x >= right_min.x &&
           left_min.y <= right_max.y && left_max.y >= right_min.y &&
           left_min.z <= right_max.z && left_max.z >= right_min.z;
}

std::uint64_t spatial_index_serialized_size(
    std::uint64_t node_count) noexcept {
    std::uint64_t nodes_size = 0;
    if (!checked_mul(node_count, kSpatialNodeDescriptorSerializedSize,
                     nodes_size)) {
        return std::numeric_limits<std::uint64_t>::max();
    }

    std::uint64_t total = 0;
    if (!checked_add(kSpatialIndexHeaderSize, nodes_size, total)) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return total;
}

std::uint64_t spatial_index_serialized_size(
    const SpatialIndex& index) noexcept {
    return spatial_index_serialized_size(
        static_cast<std::uint64_t>(index.nodes.size()));
}

SpatialIndex read_spatial_index(std::istream& input,
                                std::uint64_t payload_size) {
    if (payload_size != 0 && payload_size < kSpatialIndexHeaderSize) {
        throw io::BinaryIoError("Truncated SpatialIndex payload.");
    }

    PayloadReader reader(input, payload_size);
    std::array<char, 4> magic{};
    reader.read(magic.data(), magic.size());

    SpatialIndex index;
    index.version_major = reader.read_u16();
    index.version_minor = reader.read_u16();
    index.flags = reader.read_u64();
    const std::uint64_t node_count = reader.read_u64();
    index.root_bbox_min = read_vector3(reader);
    index.root_bbox_max = read_vector3(reader);

    ValidationResult result;
    if (std::memcmp(magic.data(), kSpatialIndexMagic, magic.size()) != 0) {
        result.add(ValidationCode::invalid_spatial_index_magic,
                   "SpatialIndex magic must be \"OPXI\".");
    }
    if (index.version_major != kSpatialIndexVersionMajor ||
        index.version_minor > kSpatialIndexVersionMinor) {
        result.add(ValidationCode::unsupported_version,
                   "Supported SpatialIndex version is 1.0.");
    }
    if ((index.flags & ~kKnownSpatialIndexFlags) != 0) {
        result.add(ValidationCode::unsupported_spatial_index_flags,
                   "Unsupported SpatialIndex flag bits are set.");
    }
    if (node_count > kMaxSpatialIndexNodes) {
        result.add(ValidationCode::invalid_spatial_index_payload,
                   "SpatialIndex node_count exceeds the reader limit.");
    }
    if (payload_size != 0 &&
        spatial_index_serialized_size(node_count) > payload_size) {
        result.add(ValidationCode::invalid_spatial_index_payload,
                   "SpatialIndex node_count exceeds payload_size.");
    }
    throw_if_invalid(std::move(result));

    index.nodes.reserve(static_cast<std::size_t>(node_count));
    for (std::uint64_t i = 0; i < node_count; ++i) {
        index.nodes.push_back(read_node(reader));
    }

    result = validate_spatial_index(index);
    if (payload_size != 0 && reader.remaining() != 0) {
        result.add(ValidationCode::invalid_spatial_index_payload,
                   "SpatialIndex payload has trailing bytes.");
    }
    throw_if_invalid(std::move(result));
    return index;
}

void write_spatial_index(std::ostream& output, const SpatialIndex& index) {
    throw_if_invalid(validate_spatial_index(index));

    io::write_bytes(output, kSpatialIndexMagic, sizeof(kSpatialIndexMagic));
    io::write_u16_le(output, index.version_major);
    io::write_u16_le(output, index.version_minor);
    io::write_u64_le(output, index.flags);
    io::write_u64_le(output, static_cast<std::uint64_t>(index.nodes.size()));
    write_vector3(output, index.root_bbox_min);
    write_vector3(output, index.root_bbox_max);

    for (const SpatialNodeDescriptor& node : index.nodes) {
        write_node(output, node);
    }
}

SpatialIndex read_spatial_index_file(const std::filesystem::path& path,
                                     std::uint64_t payload_offset,
                                     std::uint64_t payload_size) {
    if (payload_offset > static_cast<std::uint64_t>(
                             std::numeric_limits<std::streamoff>::max())) {
        throw io::BinaryIoError(
            "SpatialIndex payload offset is too large to seek.");
    }

    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw io::BinaryIoError("Failed to open OPX file for reading.");
    }

    input.seekg(static_cast<std::streamoff>(payload_offset));
    if (!input) {
        throw io::BinaryIoError("Failed to seek to SpatialIndex payload.");
    }

    return read_spatial_index(input, payload_size);
}

SpatialIndex read_spatial_index_file(const std::filesystem::path& path,
                                     const BlockDescriptor& descriptor) {
    return read_spatial_index_file(path, descriptor.payload_offset,
                                   descriptor.payload_size);
}

} // namespace opx
