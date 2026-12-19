#include <opx/builder.hpp>

#include <opx/binary_io.hpp>
#include <opx/integrity.hpp>
#include <opx/superblock.hpp>
#include <opx/validation.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <limits>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace opx {

namespace {

struct CellKey {
    std::uint32_t x = 0;
    std::uint32_t y = 0;
    std::uint32_t z = 0;

    [[nodiscard]] bool operator<(const CellKey& other) const noexcept {
        if (x != other.x) {
            return x < other.x;
        }
        if (y != other.y) {
            return y < other.y;
        }
        return z < other.z;
    }
};

struct AxisTiling {
    std::int64_t min = 0;
    std::int64_t max = 0;
    std::uint64_t cell_size = 1;
};

struct PreparedTile {
    PointTile tile;
    SpatialNodeDescriptor node;
    BlockDescriptor descriptor{};
    std::filesystem::path staged_payload_path;
    std::uint64_t point_count = 0;
};

struct PointBounds {
    IntVector3 min;
    IntVector3 max;
};

std::uint64_t align_up_to_8(std::uint64_t value) {
    if (value > std::numeric_limits<std::uint64_t>::max() - 7U) {
        throw std::overflow_error("OPX offset alignment overflows uint64.");
    }
    return ((value + 7U) / 8U) * static_cast<std::uint64_t>(8U);
}

void write_zero_padding_to(std::ostream& output,
                           std::uint64_t current_offset,
                           std::uint64_t target_offset) {
    if (target_offset < current_offset) {
        throw io::BinaryIoError("OPX block offsets are inconsistent.");
    }

    const std::array<char, 8> padding{};
    std::uint64_t remaining = target_offset - current_offset;
    while (remaining != 0) {
        const std::size_t chunk =
            static_cast<std::size_t>(std::min<std::uint64_t>(
                remaining, padding.size()));
        io::write_bytes(output, padding.data(), chunk);
        remaining -= chunk;
    }
}

std::vector<std::uint8_t> string_to_bytes(const std::string& bytes) {
    return std::vector<std::uint8_t>(bytes.begin(), bytes.end());
}

std::vector<std::uint8_t> serialize_crs_block_to_bytes(const CrsBlock& crs) {
    std::ostringstream output(std::ios::out | std::ios::binary);
    write_crs_block(output, crs);
    return string_to_bytes(output.str());
}

std::vector<std::uint8_t> serialize_metadata_block_to_bytes(
    const MetadataBlock& metadata) {
    std::ostringstream output(std::ios::out | std::ios::binary);
    write_metadata_block(output, metadata);
    return string_to_bytes(output.str());
}

std::vector<std::uint8_t> serialize_spatial_index_to_bytes(
    const SpatialIndex& index) {
    std::ostringstream output(std::ios::out | std::ios::binary);
    write_spatial_index(output, index);
    return string_to_bytes(output.str());
}

std::vector<std::uint8_t> serialize_lod_summary_block_to_bytes(
    const LodSummaryBlock& block) {
    std::ostringstream output(std::ios::out | std::ios::binary);
    write_lod_summary_block(output, block);
    return string_to_bytes(output.str());
}

std::vector<std::uint8_t> serialize_point_tile_to_bytes(
    const PointTile& tile) {
    std::ostringstream output(std::ios::out | std::ios::binary);
    write_point_tile(output, tile);
    return string_to_bytes(output.str());
}

std::filesystem::path make_builder_staging_directory(
    const DatasetBuilderOptions& options) {
    const std::filesystem::path base = options.temp_dir.empty()
        ? std::filesystem::temp_directory_path()
        : options.temp_dir;
    const auto stamp =
        std::chrono::steady_clock::now().time_since_epoch().count();
    std::filesystem::path directory =
        base / ("opx-builder-tiles-" + std::to_string(stamp));
    std::filesystem::create_directories(directory);
    return directory;
}

std::filesystem::path staged_tile_payload_path(
    const std::filesystem::path& staging_directory,
    std::uint64_t tile_index) {
    return staging_directory /
        ("point-tile-" + std::to_string(tile_index) + ".opxtile");
}

void remove_file_ignoring_errors(const std::filesystem::path& path) noexcept {
    std::error_code ignored;
    std::filesystem::remove(path, ignored);
}

void remove_directory_ignoring_errors(
    const std::filesystem::path& path) noexcept {
    std::error_code ignored;
    std::filesystem::remove_all(path, ignored);
}

struct ScopedStagingDirectory {
    std::filesystem::path path;

    ~ScopedStagingDirectory() {
        if (!path.empty()) {
            remove_directory_ignoring_errors(path);
        }
    }
};

struct CopiedPayload {
    std::uint64_t size = 0;
    std::uint32_t checksum = 0;
};

CopiedPayload copy_file_to_output(std::ostream& output,
                                  const std::filesystem::path& path,
                                  bool compute_checksum,
                                  const ImportCancellationCallback&
                                      cancellation_requested) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw io::BinaryIoError("Failed to read staged PointTile payload.");
    }
    std::array<char, 64 * 1024> buffer{};
    Crc32 crc;
    CopiedPayload result;
    while (input) {
        throw_if_import_cancelled(cancellation_requested);
        input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const std::streamsize read_count = input.gcount();
        if (read_count > 0) {
            if (static_cast<std::uint64_t>(read_count) >
                std::numeric_limits<std::uint64_t>::max() - result.size) {
                throw io::BinaryIoError(
                    "Staged PointTile payload size overflows uint64.");
            }
            result.size += static_cast<std::uint64_t>(read_count);
            if (compute_checksum) {
                crc.update(reinterpret_cast<const std::uint8_t*>(buffer.data()),
                           static_cast<std::uint64_t>(read_count));
            }
            io::write_bytes(output,
                            buffer.data(),
                            static_cast<std::size_t>(read_count));
        }
    }
    if (!input.eof()) {
        throw io::BinaryIoError("Failed while reading staged PointTile "
                                "payload.");
    }
    if (compute_checksum) {
        result.checksum = crc.checksum();
    }
    return result;
}

IntegrityBlock make_integrity_manifest(const RootDirectory& directory) {
    IntegrityBlock integrity;
    integrity.entries.reserve(directory.descriptors.size());
    for (const BlockDescriptor& descriptor : directory.descriptors) {
        if (descriptor.block_type == block_type_value(BlockType::Integrity)) {
            continue;
        }
        IntegrityEntry entry;
        std::copy(descriptor.uuid,
                  descriptor.uuid + entry.block_uuid.size(),
                  entry.block_uuid.begin());
        entry.payload_offset = descriptor.payload_offset;
        entry.payload_size = descriptor.payload_size;
        integrity.entries.push_back(entry);
    }
    return integrity;
}

void throw_if_invalid(ValidationResult result) {
    if (!result.ok()) {
        throw OpxFormatError(std::move(result));
    }
}

std::uint64_t coordinate_delta(std::int64_t value, std::int64_t minimum) {
    if (value < minimum) {
        throw std::invalid_argument("Point coordinate is outside the tiling "
                                    "axis range.");
    }

    if (minimum < 0) {
        return static_cast<std::uint64_t>(value) +
               static_cast<std::uint64_t>(-(minimum + 1)) + 1U;
    }
    return static_cast<std::uint64_t>(value - minimum);
}

std::uint64_t inclusive_axis_width(std::int64_t minimum,
                                   std::int64_t maximum) {
    const std::uint64_t delta = coordinate_delta(maximum, minimum);
    if (delta == std::numeric_limits<std::uint64_t>::max()) {
        throw std::overflow_error("Point coordinate range is too large.");
    }
    return delta + 1U;
}

std::int64_t checked_axis_add(std::int64_t minimum, std::uint64_t delta) {
    if (delta >
        static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
        throw std::overflow_error("Tile origin delta is too large.");
    }
    const std::int64_t signed_delta = static_cast<std::int64_t>(delta);
    if (signed_delta > 0 &&
        minimum > std::numeric_limits<std::int64_t>::max() - signed_delta) {
        throw std::overflow_error("Tile origin overflows int64.");
    }
    return minimum + signed_delta;
}

std::int64_t checked_axis_increment(std::int64_t value) {
    if (value == std::numeric_limits<std::int64_t>::max()) {
        throw std::overflow_error("Octree split coordinate overflows int64.");
    }
    return value + 1;
}

std::int64_t checked_axis_subtract(std::int64_t value,
                                   std::int64_t origin) {
    const std::uint64_t delta = coordinate_delta(value, origin);
    if (delta >
        static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
        throw std::overflow_error("Point delta is too large for int64.");
    }
    return static_cast<std::int64_t>(delta);
}

AxisTiling make_axis_tiling(std::int64_t minimum,
                            std::int64_t maximum,
                            std::uint32_t tiles_per_axis) {
    if (minimum > maximum) {
        throw std::invalid_argument("Point bounding box is invalid.");
    }
    const std::uint64_t width = inclusive_axis_width(minimum, maximum);
    const std::uint64_t divisor = tiles_per_axis == 0 ? 1U : tiles_per_axis;
    AxisTiling axis;
    axis.min = minimum;
    axis.max = maximum;
    axis.cell_size = width / divisor + (width % divisor == 0 ? 0U : 1U);
    if (axis.cell_size == 0) {
        axis.cell_size = 1;
    }
    return axis;
}

std::uint32_t cell_coordinate(std::int64_t value,
                              const AxisTiling& axis,
                              std::uint32_t tiles_per_axis) {
    const std::uint64_t delta = coordinate_delta(value, axis.min);
    std::uint64_t coordinate = delta / axis.cell_size;
    if (coordinate >= tiles_per_axis) {
        coordinate = tiles_per_axis - 1U;
    }
    return static_cast<std::uint32_t>(coordinate);
}

std::int64_t cell_minimum(const AxisTiling& axis,
                          std::uint32_t coordinate) {
    const std::uint64_t delta =
        static_cast<std::uint64_t>(coordinate) * axis.cell_size;
    return checked_axis_add(axis.min, delta);
}

std::int64_t axis_midpoint(std::int64_t minimum, std::int64_t maximum) {
    return checked_axis_add(minimum,
                            coordinate_delta(maximum, minimum) / 2U);
}

bool bounds_can_split(const PointBounds& bounds) noexcept {
    return bounds.min.x < bounds.max.x || bounds.min.y < bounds.max.y ||
           bounds.min.z < bounds.max.z;
}

std::uint64_t child_node_id(std::uint64_t parent_node_id,
                            std::uint32_t child_index) {
    if (child_index >= 8U) {
        throw std::invalid_argument("Octree child index must be < 8.");
    }
    if (parent_node_id >
        (std::numeric_limits<std::uint64_t>::max() -
         static_cast<std::uint64_t>(child_index) - 1U) /
            8U) {
        throw std::overflow_error("Octree node_id overflows uint64.");
    }
    return parent_node_id * 8U + static_cast<std::uint64_t>(child_index) + 1U;
}

PointBounds compute_bounds(const std::vector<BuildPoint>& points) {
    PointBounds bounds{IntVector3{points.front().x,
                                  points.front().y,
                                  points.front().z},
                       IntVector3{points.front().x,
                                  points.front().y,
                                  points.front().z}};
    for (const BuildPoint& point : points) {
        bounds.min.x = std::min(bounds.min.x, point.x);
        bounds.min.y = std::min(bounds.min.y, point.y);
        bounds.min.z = std::min(bounds.min.z, point.z);
        bounds.max.x = std::max(bounds.max.x, point.x);
        bounds.max.y = std::max(bounds.max.y, point.y);
        bounds.max.z = std::max(bounds.max.z, point.z);
    }
    return bounds;
}

PointBounds compute_bounds(const std::vector<const BuildPoint*>& points) {
    PointBounds bounds{IntVector3{points.front()->x,
                                  points.front()->y,
                                  points.front()->z},
                       IntVector3{points.front()->x,
                                  points.front()->y,
                                  points.front()->z}};
    for (const BuildPoint* point : points) {
        bounds.min.x = std::min(bounds.min.x, point->x);
        bounds.min.y = std::min(bounds.min.y, point->y);
        bounds.min.z = std::min(bounds.min.z, point->z);
        bounds.max.x = std::max(bounds.max.x, point->x);
        bounds.max.y = std::max(bounds.max.y, point->y);
        bounds.max.z = std::max(bounds.max.z, point->z);
    }
    return bounds;
}

void assign_uuid(BlockDescriptor& descriptor,
                 std::uint8_t prefix,
                 std::uint64_t sequence) noexcept {
    descriptor.uuid[0] = prefix;
    descriptor.uuid[1] = 0x50U;
    descriptor.uuid[2] = 0x58U;
    descriptor.uuid[3] = 0xB0U;
    for (std::size_t i = 4; i < sizeof(descriptor.uuid); ++i) {
        descriptor.uuid[i] =
            static_cast<std::uint8_t>((sequence >> ((i - 4U) % 8U * 8U)) &
                                      0xffU);
    }
}

std::array<std::uint8_t, 16> uuid_to_array(
    const std::uint8_t uuid[16]) noexcept {
    std::array<std::uint8_t, 16> value{};
    std::copy(uuid, uuid + value.size(), value.begin());
    return value;
}

bool schema_has_attribute(const AttributeSchema& schema,
                          const std::string& name) {
    return schema.find(name) != nullptr;
}

void add_attribute_if_missing(AttributeSchema& schema,
                              const std::string& name,
                              AttributeType type) {
    if (!schema_has_attribute(schema, name)) {
        schema.add_attribute(name, type);
    }
}

std::uint64_t standard_attribute_value(const BuildPoint& point,
                                       const std::string& name) {
    if (name == "classification") {
        return point.classification.value_or(0);
    }
    if (name == "return_number") {
        return point.return_number.value_or(0);
    }
    if (name == "number_of_returns") {
        return point.number_of_returns.value_or(0);
    }
    if (name == "user_data") {
        return point.user_data.value_or(0);
    }
    if (name == "point_source_id") {
        return point.point_source_id.value_or(0);
    }
    if (name == "intensity") {
        return point.intensity.value_or(0);
    }
    if (name == "red") {
        return point.red.value_or(0);
    }
    if (name == "green") {
        return point.green.value_or(0);
    }
    if (name == "blue") {
        return point.blue.value_or(0);
    }
    return 0;
}

std::int64_t standard_signed_attribute_value(const BuildPoint& point,
                                             const std::string& name) {
    if (name == "scan_angle_rank") {
        return point.scan_angle_rank.value_or(0);
    }
    return static_cast<std::int64_t>(standard_attribute_value(point, name));
}

bool is_standard_attribute_name(const std::string& name) {
    return name == "classification" || name == "return_number" ||
           name == "number_of_returns" || name == "user_data" ||
           name == "point_source_id" || name == "intensity" ||
           name == "red" || name == "green" || name == "blue" ||
           name == "scan_angle_rank" || name == "gps_time";
}

double standard_float_attribute_value(const BuildPoint& point,
                                      const std::string& name) {
    if (name == "gps_time") {
        return point.gps_time.value_or(0.0);
    }
    return static_cast<double>(standard_attribute_value(point, name));
}

const AttributeValueStream* find_custom_attribute(
    const BuildPoint& point,
    const std::string& name,
    std::uint16_t component_index) noexcept {
    const auto found = std::find_if(
        point.custom_attributes.begin(),
        point.custom_attributes.end(),
        [&](const AttributeValueStream& stream) {
            return stream.attribute_name == name &&
                   stream.component_index == component_index;
        });
    return found == point.custom_attributes.end() ? nullptr : &*found;
}

std::uint64_t custom_unsigned_attribute_value(
    const BuildPoint& point,
    const std::string& name,
    std::uint16_t component_index) {
    const AttributeValueStream* stream =
        find_custom_attribute(point, name, component_index);
    if (stream == nullptr || stream->unsigned_values.empty()) {
        return 0;
    }
    return stream->unsigned_values.front();
}

std::int64_t custom_signed_attribute_value(const BuildPoint& point,
                                           const std::string& name,
                                           std::uint16_t component_index) {
    const AttributeValueStream* stream =
        find_custom_attribute(point, name, component_index);
    if (stream == nullptr || stream->signed_values.empty()) {
        return 0;
    }
    return stream->signed_values.front();
}

double custom_float_attribute_value(const BuildPoint& point,
                                    const std::string& name,
                                    std::uint16_t component_index) {
    const AttributeValueStream* stream =
        find_custom_attribute(point, name, component_index);
    if (stream == nullptr || stream->float_values.empty()) {
        return 0.0;
    }
    return stream->float_values.front();
}

AttributeValueStream make_attribute_stream(
    const AttributeDescriptor& attribute,
    std::uint16_t component_index,
    const std::vector<const BuildPoint*>& points) {
    AttributeValueStream stream;
    stream.attribute_name = attribute.name;
    stream.component_index = component_index;
    stream.type = attribute.type;

    const bool standard_component =
        component_index == 0 && is_standard_attribute_name(attribute.name);
    switch (attribute.type) {
    case AttributeType::Int8:
    case AttributeType::Int16:
    case AttributeType::Int32:
    case AttributeType::Int64:
        stream.signed_values.reserve(points.size());
        for (const BuildPoint* point : points) {
            const std::int64_t value =
                standard_component
                    ? standard_signed_attribute_value(*point, attribute.name)
                    : custom_signed_attribute_value(*point,
                                                    attribute.name,
                                                    component_index);
            stream.signed_values.push_back(value);
        }
        break;
    case AttributeType::UInt8:
    case AttributeType::UInt16:
    case AttributeType::UInt32:
    case AttributeType::UInt64:
        stream.unsigned_values.reserve(points.size());
        for (const BuildPoint* point : points) {
            const std::uint64_t value =
                standard_component
                    ? standard_attribute_value(*point, attribute.name)
                    : custom_unsigned_attribute_value(*point,
                                                      attribute.name,
                                                      component_index);
            stream.unsigned_values.push_back(value);
        }
        break;
    case AttributeType::Float32:
    case AttributeType::Float64:
        stream.float_values.reserve(points.size());
        for (const BuildPoint* point : points) {
            const double value =
                standard_component
                    ? standard_float_attribute_value(*point, attribute.name)
                    : custom_float_attribute_value(*point,
                                                   attribute.name,
                                                   component_index);
            stream.float_values.push_back(value);
        }
        break;
    }

    return stream;
}

void apply_attribute_compression(PointTile& tile, CompressionCodec codec) {
    if (codec == CompressionCodec::None) {
        return;
    }
    for (const AttributeDescriptor& attribute : tile.schema.attributes) {
        for (std::uint16_t component = 0;
             component < attribute.component_count;
             ++component) {
            if (codec == CompressionCodec::RleUInt8 &&
                attribute_type_size(attribute.type) != 1U) {
                continue;
            }
            set_point_tile_attribute_compression(
                tile, attribute.name, codec, component);
        }
    }
}

MetadataBlock make_builder_metadata(const DatasetBuilderOptions& options) {
    if (!options.metadata.entries.empty()) {
        return options.metadata;
    }

    MetadataBlock metadata;
    metadata.set_string("format.name", "OPX");
    metadata.set_string("generator.name", "opx-dataset-builder");
    if (!options.metadata_json.empty()) {
        metadata.set_string("metadata.source", options.metadata_json);
    }
    return metadata;
}

PreparedTile make_prepared_tile(
    const AttributeSchema& schema,
    const std::vector<const BuildPoint*>& tile_points,
    const IntVector3& tile_origin,
    std::uint64_t node_id,
    std::uint64_t parent_node_id,
    std::uint32_t lod_level,
    CompressionCodec attribute_compression) {
    const PointBounds actual_bounds = compute_bounds(tile_points);

    PointTile tile;
    tile.point_count = static_cast<std::uint64_t>(tile_points.size());
    tile.schema = schema;
    tile.tile_origin = tile_origin;
    tile.tile_bbox_min_delta = IntVector3{
        checked_axis_subtract(actual_bounds.min.x, tile_origin.x),
        checked_axis_subtract(actual_bounds.min.y, tile_origin.y),
        checked_axis_subtract(actual_bounds.min.z, tile_origin.z)};
    tile.tile_bbox_max_delta = IntVector3{
        checked_axis_subtract(actual_bounds.max.x, tile_origin.x),
        checked_axis_subtract(actual_bounds.max.y, tile_origin.y),
        checked_axis_subtract(actual_bounds.max.z, tile_origin.z)};

    const auto fits_i32 = [](std::int64_t value) noexcept {
        return value >= std::numeric_limits<std::int32_t>::min() &&
               value <= std::numeric_limits<std::int32_t>::max();
    };
    const bool use_i32 =
        fits_i32(tile.tile_bbox_min_delta.x) &&
        fits_i32(tile.tile_bbox_min_delta.y) &&
        fits_i32(tile.tile_bbox_min_delta.z) &&
        fits_i32(tile.tile_bbox_max_delta.x) &&
        fits_i32(tile.tile_bbox_max_delta.y) &&
        fits_i32(tile.tile_bbox_max_delta.z);
    tile.position_delta_type = use_i32 ? PositionDeltaType::Int32
                                       : PositionDeltaType::Int64;
    if (use_i32) {
        tile.positions.x_i32.reserve(tile_points.size());
        tile.positions.y_i32.reserve(tile_points.size());
        tile.positions.z_i32.reserve(tile_points.size());
        for (const BuildPoint* point : tile_points) {
            tile.positions.x_i32.push_back(static_cast<std::int32_t>(
                checked_axis_subtract(point->x, tile_origin.x)));
            tile.positions.y_i32.push_back(static_cast<std::int32_t>(
                checked_axis_subtract(point->y, tile_origin.y)));
            tile.positions.z_i32.push_back(static_cast<std::int32_t>(
                checked_axis_subtract(point->z, tile_origin.z)));
        }
    } else {
        tile.positions.x_i64.reserve(tile_points.size());
        tile.positions.y_i64.reserve(tile_points.size());
        tile.positions.z_i64.reserve(tile_points.size());
        for (const BuildPoint* point : tile_points) {
            tile.positions.x_i64.push_back(
                checked_axis_subtract(point->x, tile_origin.x));
            tile.positions.y_i64.push_back(
                checked_axis_subtract(point->y, tile_origin.y));
            tile.positions.z_i64.push_back(
                checked_axis_subtract(point->z, tile_origin.z));
        }
    }

    for (const AttributeDescriptor& attribute : schema.attributes) {
        for (std::uint16_t component = 0;
             component < attribute.component_count;
             ++component) {
            tile.attribute_streams.push_back(
                make_attribute_stream(attribute, component, tile_points));
        }
    }
    apply_attribute_compression(tile, attribute_compression);

    PreparedTile prepared;
    prepared.tile = std::move(tile);
    prepared.node.node_id = node_id;
    prepared.node.parent_node_id = parent_node_id;
    prepared.node.lod_level = lod_level;
    prepared.node.child_mask = 0;
    prepared.node.bbox_min = actual_bounds.min;
    prepared.node.bbox_max = actual_bounds.max;
    prepared.node.point_count =
        static_cast<std::uint64_t>(tile_points.size());
    prepared.point_count = prepared.node.point_count;
    return prepared;
}

void stage_prepared_tile_payload(PreparedTile& prepared,
                                 const std::filesystem::path& staging_dir,
                                 std::uint64_t tile_index) {
    prepared.descriptor = make_block_descriptor(
        BlockType::PointTile, 0, point_tile_serialized_size(prepared.tile));
    prepared.staged_payload_path =
        staged_tile_payload_path(staging_dir, tile_index);

    std::ofstream output(prepared.staged_payload_path,
                         std::ios::binary | std::ios::trunc);
    if (!output) {
        throw io::BinaryIoError("Failed to stage PointTile payload.");
    }
    write_point_tile(output, prepared.tile);
    output.close();
    if (!output) {
        throw io::BinaryIoError("Failed while staging PointTile payload.");
    }

    const std::uint64_t actual_size = static_cast<std::uint64_t>(
        std::filesystem::file_size(prepared.staged_payload_path));
    if (actual_size != prepared.descriptor.payload_size) {
        throw io::BinaryIoError("Staged PointTile size does not match "
                                "serialized size calculation.");
    }
    prepared.tile = PointTile{};
}

std::vector<PreparedTile> prepare_fixed_grid_tiles(
    const std::vector<BuildPoint>& points,
    const AttributeSchema& schema,
    std::uint32_t tiles_per_axis,
    CompressionCodec attribute_compression,
    const std::filesystem::path* staging_dir) {
    const PointBounds bounds = compute_bounds(points);

    const AxisTiling x_axis =
        make_axis_tiling(bounds.min.x, bounds.max.x, tiles_per_axis);
    const AxisTiling y_axis =
        make_axis_tiling(bounds.min.y, bounds.max.y, tiles_per_axis);
    const AxisTiling z_axis =
        make_axis_tiling(bounds.min.z, bounds.max.z, tiles_per_axis);

    std::map<CellKey, std::vector<const BuildPoint*>> cells;
    for (const BuildPoint& point : points) {
        const CellKey key{
            cell_coordinate(point.x, x_axis, tiles_per_axis),
            cell_coordinate(point.y, y_axis, tiles_per_axis),
            cell_coordinate(point.z, z_axis, tiles_per_axis)};
        cells[key].push_back(&point);
    }

    std::vector<PreparedTile> prepared_tiles;
    prepared_tiles.reserve(cells.size());
    std::uint64_t node_id = 1;
    for (const auto& [key, cell_points] : cells) {
        const IntVector3 tile_origin{
            cell_minimum(x_axis, key.x),
            cell_minimum(y_axis, key.y),
            cell_minimum(z_axis, key.z)};
        PreparedTile prepared = make_prepared_tile(
            schema,
            cell_points,
            tile_origin,
            node_id++,
            0,
            0,
            attribute_compression);
        if (staging_dir != nullptr) {
            stage_prepared_tile_payload(
                prepared,
                *staging_dir,
                static_cast<std::uint64_t>(prepared_tiles.size() + 1U));
        }
        prepared_tiles.push_back(std::move(prepared));
    }

    return prepared_tiles;
}

void append_octree_leaves(
    const AttributeSchema& schema,
    const std::vector<const BuildPoint*>& node_points,
    const PointBounds& node_bounds,
    std::uint64_t node_id,
    std::uint64_t parent_node_id,
    std::uint32_t depth,
    std::uint64_t max_points_per_tile,
    std::uint32_t max_octree_depth,
    std::vector<PreparedTile>& prepared_tiles,
    CompressionCodec attribute_compression,
    const std::filesystem::path* staging_dir) {
    if (node_points.size() <= max_points_per_tile ||
        depth >= max_octree_depth ||
        !bounds_can_split(node_bounds)) {
        PreparedTile prepared = make_prepared_tile(
            schema, node_points, node_bounds.min, node_id, parent_node_id,
            depth, attribute_compression);
        if (staging_dir != nullptr) {
            stage_prepared_tile_payload(
                prepared,
                *staging_dir,
                static_cast<std::uint64_t>(prepared_tiles.size() + 1U));
        }
        prepared_tiles.push_back(std::move(prepared));
        return;
    }

    const bool split_x = node_bounds.min.x < node_bounds.max.x;
    const bool split_y = node_bounds.min.y < node_bounds.max.y;
    const bool split_z = node_bounds.min.z < node_bounds.max.z;
    const IntVector3 midpoint{
        split_x ? axis_midpoint(node_bounds.min.x, node_bounds.max.x)
                : node_bounds.min.x,
        split_y ? axis_midpoint(node_bounds.min.y, node_bounds.max.y)
                : node_bounds.min.y,
        split_z ? axis_midpoint(node_bounds.min.z, node_bounds.max.z)
                : node_bounds.min.z};

    std::array<std::vector<const BuildPoint*>, 8> children;
    for (const BuildPoint* point : node_points) {
        std::uint32_t child_index = 0;
        if (split_x && point->x > midpoint.x) {
            child_index |= 1U;
        }
        if (split_y && point->y > midpoint.y) {
            child_index |= 2U;
        }
        if (split_z && point->z > midpoint.z) {
            child_index |= 4U;
        }
        children[child_index].push_back(point);
    }

    for (std::uint32_t child_index = 0; child_index < children.size();
         ++child_index) {
        const std::vector<const BuildPoint*>& child_points =
            children[child_index];
        if (child_points.empty()) {
            continue;
        }

        PointBounds child_bounds = node_bounds;
        if (split_x) {
            if ((child_index & 1U) != 0) {
                child_bounds.min.x = checked_axis_increment(midpoint.x);
            } else {
                child_bounds.max.x = midpoint.x;
            }
        }
        if (split_y) {
            if ((child_index & 2U) != 0) {
                child_bounds.min.y = checked_axis_increment(midpoint.y);
            } else {
                child_bounds.max.y = midpoint.y;
            }
        }
        if (split_z) {
            if ((child_index & 4U) != 0) {
                child_bounds.min.z = checked_axis_increment(midpoint.z);
            } else {
                child_bounds.max.z = midpoint.z;
            }
        }

        append_octree_leaves(schema,
                             child_points,
                             child_bounds,
                             child_node_id(node_id, child_index),
                             node_id,
                             depth + 1U,
                             max_points_per_tile,
                             max_octree_depth,
                             prepared_tiles,
                             attribute_compression,
                             staging_dir);
    }
}

std::vector<PreparedTile> prepare_adaptive_octree_tiles(
    const std::vector<BuildPoint>& points,
    const AttributeSchema& schema,
    std::uint64_t max_points_per_tile,
    std::uint32_t max_octree_depth,
    CompressionCodec attribute_compression,
    const std::filesystem::path* staging_dir) {
    std::vector<const BuildPoint*> root_points;
    root_points.reserve(points.size());
    for (const BuildPoint& point : points) {
        root_points.push_back(&point);
    }

    std::vector<PreparedTile> prepared_tiles;
    append_octree_leaves(schema,
                         root_points,
                         compute_bounds(points),
                         1,
                         0,
                         0,
                         max_points_per_tile,
                         max_octree_depth,
                         prepared_tiles,
                         attribute_compression,
                         staging_dir);
    return prepared_tiles;
}

} // namespace

DatasetBuilder::DatasetBuilder(DatasetBuilderOptions options)
    : options_(std::move(options)) {}

void DatasetBuilder::set_attribute_schema(AttributeSchema schema) {
    throw_if_invalid(validate_attribute_schema(schema));
    schema_ = std::move(schema);
}

void DatasetBuilder::add_point(BuildPoint point) {
    points_.push_back(std::move(point));
}

void DatasetBuilder::add_points(const std::vector<BuildPoint>& points) {
    points_.insert(points_.end(), points.begin(), points.end());
}

void DatasetBuilder::add_points(std::vector<BuildPoint>&& points) {
    if (points.empty()) {
        return;
    }
    if (points_.empty()) {
        points_ = std::move(points);
        return;
    }
    points_.reserve(points_.size() + points.size());
    points_.insert(points_.end(),
                   std::make_move_iterator(points.begin()),
                   std::make_move_iterator(points.end()));
}

void DatasetBuilder::add_world_point(const BuildWorldPoint& point) {
    BuildPoint converted;
    const CoordinateModel& model = options_.crs.coordinate_model;
    converted.x = model.from_world_x(0.0, point.x);
    converted.y = model.from_world_y(0.0, point.y);
    converted.z = model.from_world_z(0.0, point.z);
    converted.classification = point.classification;
    converted.intensity = point.intensity;
    converted.return_number = point.return_number;
    converted.number_of_returns = point.number_of_returns;
    converted.scan_angle_rank = point.scan_angle_rank;
    converted.user_data = point.user_data;
    converted.point_source_id = point.point_source_id;
    converted.gps_time = point.gps_time;
    converted.red = point.red;
    converted.green = point.green;
    converted.blue = point.blue;
    converted.custom_attributes = point.custom_attributes;
    add_point(std::move(converted));
}

void DatasetBuilder::add_world_points(
    const std::vector<BuildWorldPoint>& points) {
    for (const BuildWorldPoint& point : points) {
        add_world_point(point);
    }
}

void DatasetBuilder::add_staged_point_tile(StagedPointTilePayload payload) {
    if (!points_.empty()) {
        throw std::invalid_argument(
            "DatasetBuilder cannot mix BuildPoint input with staged PointTiles.");
    }
    if (payload.path.empty()) {
        throw std::invalid_argument(
            "DatasetBuilder staged PointTile path is required.");
    }
    if (payload.point_count == 0) {
        throw std::invalid_argument(
            "DatasetBuilder staged PointTile must contain points.");
    }
    if (payload.bbox_min.x > payload.bbox_max.x ||
        payload.bbox_min.y > payload.bbox_max.y ||
        payload.bbox_min.z > payload.bbox_max.z) {
        throw std::invalid_argument(
            "DatasetBuilder staged PointTile bounds are invalid.");
    }
    staged_point_tiles_.push_back(std::move(payload));
}

const std::vector<BuildPoint>& DatasetBuilder::points() const noexcept {
    return points_;
}

const DatasetBuilderOptions& DatasetBuilder::options() const noexcept {
    return options_;
}

DatasetBuildResult DatasetBuilder::write() const {
    throw_if_import_cancelled(options_.cancellation_requested);
    if (options_.output_path.empty()) {
        throw std::invalid_argument("DatasetBuilder output_path is required.");
    }
    if (options_.tiling_mode == TilingMode::FixedGrid &&
        options_.tiles_per_axis == 0) {
        throw std::invalid_argument(
            "DatasetBuilder tiles_per_axis must be greater than zero.");
    }
    if (options_.tiling_mode == TilingMode::AdaptiveOctree &&
        options_.max_points_per_tile == 0) {
        throw std::invalid_argument(
            "DatasetBuilder max_points_per_tile must be greater than zero.");
    }
    if (points_.empty() && staged_point_tiles_.empty()) {
        throw std::invalid_argument(
            "DatasetBuilder requires at least one point.");
    }
    if (!points_.empty() && !staged_point_tiles_.empty()) {
        throw std::invalid_argument(
            "DatasetBuilder cannot mix BuildPoint input with staged PointTiles.");
    }
    if (!options_.crs.coordinate_model.is_valid()) {
        throw std::invalid_argument(
            "DatasetBuilder CRS coordinate model is invalid.");
    }
    if (!is_codec_supported(options_.point_tile_attribute_compression)) {
        throw std::invalid_argument(
            "DatasetBuilder requested unsupported point tile attribute "
            "compression codec: " +
            codec_name(options_.point_tile_attribute_compression) + ".");
    }

    AttributeSchema schema;
    if (!points_.empty()) {
        schema = make_attribute_schema_for_points(points_, schema_);
        throw_if_invalid(validate_attribute_schema(schema));
    }

    const std::filesystem::path staging_directory =
        options_.stage_point_tile_payloads && !points_.empty()
            ? make_builder_staging_directory(options_)
            : std::filesystem::path{};
    const ScopedStagingDirectory staging_guard{staging_directory};

    std::vector<PreparedTile> prepared_tiles;
    try {
        const std::filesystem::path* staging_dir_ptr =
            staging_directory.empty() ? nullptr : &staging_directory;
        if (!staged_point_tiles_.empty()) {
            prepared_tiles.reserve(staged_point_tiles_.size());
            std::uint64_t node_id = 1;
            for (const StagedPointTilePayload& staged : staged_point_tiles_) {
                throw_if_import_cancelled(options_.cancellation_requested);
                if (!std::filesystem::is_regular_file(staged.path)) {
                    throw std::invalid_argument(
                        "DatasetBuilder staged PointTile file is missing.");
                }
                const std::uint64_t payload_size =
                    static_cast<std::uint64_t>(
                        std::filesystem::file_size(staged.path));
                std::ifstream staged_input(staged.path, std::ios::binary);
                if (!staged_input) {
                    throw std::invalid_argument(
                        "DatasetBuilder staged PointTile file cannot be read.");
                }
                PointTile metadata =
                    read_point_tile_metadata(staged_input, payload_size);
                if (metadata.point_count != staged.point_count) {
                    throw std::invalid_argument(
                        "DatasetBuilder staged PointTile point count does not "
                        "match its payload.");
                }
                const IntVector3 actual_min{
                    metadata.tile_origin.x + metadata.tile_bbox_min_delta.x,
                    metadata.tile_origin.y + metadata.tile_bbox_min_delta.y,
                    metadata.tile_origin.z + metadata.tile_bbox_min_delta.z};
                const IntVector3 actual_max{
                    metadata.tile_origin.x + metadata.tile_bbox_max_delta.x,
                    metadata.tile_origin.y + metadata.tile_bbox_max_delta.y,
                    metadata.tile_origin.z + metadata.tile_bbox_max_delta.z};
                if (actual_min.x != staged.bbox_min.x ||
                    actual_min.y != staged.bbox_min.y ||
                    actual_min.z != staged.bbox_min.z ||
                    actual_max.x != staged.bbox_max.x ||
                    actual_max.y != staged.bbox_max.y ||
                    actual_max.z != staged.bbox_max.z) {
                    throw std::invalid_argument(
                        "DatasetBuilder staged PointTile bounds do not match "
                        "its payload.");
                }

                PreparedTile prepared;
                prepared.staged_payload_path = staged.path;
                prepared.descriptor = make_block_descriptor(
                    BlockType::PointTile, 0, payload_size);
                prepared.node.node_id = node_id++;
                prepared.node.parent_node_id = 0;
                prepared.node.lod_level = staged.lod_level;
                prepared.node.child_mask = 0;
                prepared.node.bbox_min = staged.bbox_min;
                prepared.node.bbox_max = staged.bbox_max;
                prepared.node.point_count = staged.point_count;
                prepared.point_count = staged.point_count;
                prepared_tiles.push_back(std::move(prepared));
            }
        } else {
            switch (options_.tiling_mode) {
            case TilingMode::FixedGrid:
                prepared_tiles =
                    prepare_fixed_grid_tiles(
                        points_,
                        schema,
                        options_.tiles_per_axis,
                        options_.point_tile_attribute_compression,
                        staging_dir_ptr);
                break;
            case TilingMode::AdaptiveOctree:
                prepared_tiles = prepare_adaptive_octree_tiles(
                    points_,
                    schema,
                    options_.max_points_per_tile,
                    options_.max_octree_depth,
                    options_.point_tile_attribute_compression,
                    staging_dir_ptr);
                break;
            }
        }
    } catch (...) {
        if (!staging_directory.empty()) {
            remove_directory_ignoring_errors(staging_directory);
        }
        throw;
    }
    if (prepared_tiles.empty()) {
        if (!staging_directory.empty()) {
            remove_directory_ignoring_errors(staging_directory);
        }
        throw std::invalid_argument(
            "DatasetBuilder produced no non-empty point tiles.");
    }

    const std::uint32_t fixed_descriptor_count =
        3U + (options_.with_lod ? 1U : 0U) +
        (options_.with_integrity ? 1U : 0U);
    if (prepared_tiles.size() >
        static_cast<std::size_t>(kMaxRootDirectoryDescriptors -
                                 fixed_descriptor_count)) {
        throw std::out_of_range(
            "DatasetBuilder produced too many point tile blocks.");
    }
    if (prepared_tiles.size() >
        static_cast<std::size_t>(kMaxSpatialIndexNodes)) {
        throw std::out_of_range(
            "DatasetBuilder produced too many spatial index nodes.");
    }

    const MetadataBlock metadata = make_builder_metadata(options_);
    throw_if_invalid(validate_metadata_block(metadata));
    const std::uint64_t metadata_size =
        metadata_block_serialized_size(metadata);
    const std::uint32_t descriptor_count =
        static_cast<std::uint32_t>(fixed_descriptor_count +
                                   prepared_tiles.size());

    const std::uint64_t root_directory_offset = kSuperblockSerializedSize;
    const std::uint64_t crs_payload_size =
        crs_block_serialized_size(options_.crs);
    const std::uint64_t spatial_index_payload_size =
        spatial_index_serialized_size(
            static_cast<std::uint64_t>(prepared_tiles.size()));

    for (std::size_t i = 0; i < prepared_tiles.size(); ++i) {
        throw_if_import_cancelled(options_.cancellation_requested);
        PreparedTile& prepared = prepared_tiles[i];
        const std::uint64_t payload_size =
            prepared.descriptor.payload_size != 0
                ? prepared.descriptor.payload_size
                : point_tile_serialized_size(prepared.tile);
        prepared.descriptor = make_block_descriptor(
            BlockType::PointTile, 0, payload_size);
        assign_uuid(prepared.descriptor, 0xD0U,
                    static_cast<std::uint64_t>(i + 1U));
    }

    LodSummaryBlock lod_summary;
    if (options_.with_lod) {
        for (const PreparedTile& prepared : prepared_tiles) {
            add_lod_summaries_for_tile(
                lod_summary,
                uuid_to_array(prepared.descriptor.uuid),
                prepared.point_count,
                options_.max_lod_level);
        }
        throw_if_invalid(validate_lod_summary_block(lod_summary));
    }

    const std::uint64_t lod_payload_size = options_.with_lod
        ? lod_summary_block_serialized_size(lod_summary)
        : 0U;

    std::uint64_t next_payload_offset =
        root_directory_offset + root_directory_serialized_size(descriptor_count);
    const std::uint64_t crs_payload_offset = next_payload_offset;
    next_payload_offset = align_up_to_8(crs_payload_offset + crs_payload_size);

    std::uint64_t spatial_index_payload_offset = 0;
    std::uint64_t metadata_payload_offset = 0;
    if (options_.layout_profile == LayoutProfile::CloudOptimized) {
        metadata_payload_offset = next_payload_offset;
        next_payload_offset =
            align_up_to_8(metadata_payload_offset + metadata_size);
        spatial_index_payload_offset = next_payload_offset;
        next_payload_offset = align_up_to_8(spatial_index_payload_offset +
                                            spatial_index_payload_size);
    } else {
        spatial_index_payload_offset = next_payload_offset;
        next_payload_offset = align_up_to_8(spatial_index_payload_offset +
                                            spatial_index_payload_size);
        metadata_payload_offset = next_payload_offset;
        next_payload_offset =
            align_up_to_8(metadata_payload_offset + metadata_size);
    }

    const std::uint64_t lod_payload_offset = options_.with_lod
        ? next_payload_offset
        : 0U;
    if (options_.with_lod) {
        next_payload_offset =
            align_up_to_8(lod_payload_offset + lod_payload_size);
    }
    std::uint64_t next_point_tile_offset = next_payload_offset;

    for (PreparedTile& prepared : prepared_tiles) {
        prepared.descriptor.payload_offset = next_point_tile_offset;

        std::copy_n(prepared.descriptor.uuid,
                    sizeof(prepared.descriptor.uuid),
                    prepared.node.point_tile_block_uuid);
        prepared.node.point_tile_payload_offset =
            prepared.descriptor.payload_offset;
        prepared.node.point_tile_payload_size =
            prepared.descriptor.payload_size;
        next_point_tile_offset =
            align_up_to_8(next_point_tile_offset +
                          prepared.descriptor.payload_size);
    }

    const std::uint64_t integrity_payload_offset = options_.with_integrity
        ? next_point_tile_offset
        : 0U;
    const std::uint64_t integrity_payload_size = options_.with_integrity
        ? integrity_block_serialized_size(IntegrityBlock{
              kIntegrityBlockVersionMajor,
              kIntegrityBlockVersionMinor,
              0,
              std::vector<IntegrityEntry>(
                  static_cast<std::size_t>(descriptor_count - 1U))})
        : 0U;
    if (options_.with_integrity) {
        next_point_tile_offset =
            align_up_to_8(integrity_payload_offset + integrity_payload_size);
    }

    SpatialIndex spatial_index;
    spatial_index.root_bbox_min = prepared_tiles.front().node.bbox_min;
    spatial_index.root_bbox_max = prepared_tiles.front().node.bbox_max;
    spatial_index.nodes.reserve(prepared_tiles.size());
    for (const PreparedTile& prepared : prepared_tiles) {
        spatial_index.root_bbox_min.x =
            std::min(spatial_index.root_bbox_min.x, prepared.node.bbox_min.x);
        spatial_index.root_bbox_min.y =
            std::min(spatial_index.root_bbox_min.y, prepared.node.bbox_min.y);
        spatial_index.root_bbox_min.z =
            std::min(spatial_index.root_bbox_min.z, prepared.node.bbox_min.z);
        spatial_index.root_bbox_max.x =
            std::max(spatial_index.root_bbox_max.x, prepared.node.bbox_max.x);
        spatial_index.root_bbox_max.y =
            std::max(spatial_index.root_bbox_max.y, prepared.node.bbox_max.y);
        spatial_index.root_bbox_max.z =
            std::max(spatial_index.root_bbox_max.z, prepared.node.bbox_max.z);
        spatial_index.nodes.push_back(prepared.node);
    }

    RootDirectory directory;
    BlockDescriptor crs_descriptor = make_block_descriptor(
        BlockType::Crs, crs_payload_offset, crs_payload_size,
        kBlockFlagRequired);
    assign_uuid(crs_descriptor, 0xC0U, 1);
    directory.descriptors.push_back(crs_descriptor);

    BlockDescriptor spatial_index_descriptor = make_block_descriptor(
        BlockType::SpatialIndex, spatial_index_payload_offset,
        spatial_index_payload_size, kBlockFlagRequired);
    assign_uuid(spatial_index_descriptor, 0xC1U, 1);

    BlockDescriptor metadata_descriptor = make_block_descriptor(
        BlockType::Metadata, metadata_payload_offset, metadata_size,
        kBlockFlagRequired);
    assign_uuid(metadata_descriptor, 0xC2U, 1);

    if (options_.layout_profile == LayoutProfile::CloudOptimized) {
        directory.descriptors.push_back(metadata_descriptor);
        directory.descriptors.push_back(spatial_index_descriptor);
    } else {
        directory.descriptors.push_back(spatial_index_descriptor);
        directory.descriptors.push_back(metadata_descriptor);
    }

    BlockDescriptor lod_descriptor{};
    if (options_.with_lod) {
        lod_descriptor = make_block_descriptor(
            BlockType::LodSummary, lod_payload_offset, lod_payload_size);
        assign_uuid(lod_descriptor, 0xC3U, 1);
        directory.descriptors.push_back(lod_descriptor);
    }

    std::vector<BlockDescriptor> point_tile_descriptors;
    point_tile_descriptors.reserve(prepared_tiles.size());
    for (const PreparedTile& prepared : prepared_tiles) {
        directory.descriptors.push_back(prepared.descriptor);
        point_tile_descriptors.push_back(prepared.descriptor);
    }

    BlockDescriptor integrity_descriptor{};
    if (options_.with_integrity) {
        integrity_descriptor = make_block_descriptor(BlockType::Integrity,
                                                     integrity_payload_offset,
                                                     integrity_payload_size);
        assign_uuid(integrity_descriptor, 0xC4U, 1);
        directory.descriptors.push_back(integrity_descriptor);
    }

    const std::uint64_t file_size = next_point_tile_offset;
    OpxSuperblock superblock = make_default_superblock(file_size);
    superblock.root_directory_offset = root_directory_offset;
    superblock.spatial_index_offset = spatial_index_payload_offset;
    superblock.metadata_offset = metadata_payload_offset;
    superblock.feature_flags = kFeatureRequiresMetadataBlock |
                               kFeatureRequiresCrsBlock |
                               kFeatureRequiresSpatialIndexBlock;
    for (std::size_t i = 0; i < sizeof(superblock.uuid); ++i) {
        superblock.uuid[i] = static_cast<std::uint8_t>(0x40U + i);
    }

    throw_if_invalid(validate_root_directory(directory, superblock,
                                             root_directory_offset));
    throw_if_invalid(validate_spatial_index(spatial_index, &directory,
                                            file_size));
    if (options_.with_lod) {
        throw_if_invalid(validate_lod_summary_block(lod_summary, &directory));
    }

    IntegrityBlock integrity;
    if (options_.with_integrity) {
        integrity = make_integrity_manifest(directory);
    }

    const std::filesystem::path parent = options_.output_path.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent);
    }

    std::ofstream output(options_.output_path,
                         std::ios::binary | std::ios::trunc);
    if (!output) {
        throw io::BinaryIoError("Failed to open OPX dataset for writing.");
    }

    std::size_t integrity_payloads_written = 0;
    auto record_integrity_checksum = [&](std::size_t entry_index,
                                         const BlockDescriptor& descriptor,
                                         std::uint32_t checksum) {
        if (!options_.with_integrity) {
            return;
        }
        if (entry_index >= integrity.entries.size()) {
            throw io::BinaryIoError(
                "Integrity entry index exceeds the generated manifest.");
        }
        IntegrityEntry& entry = integrity.entries[entry_index];
        if (entry.payload_offset != descriptor.payload_offset ||
            entry.payload_size != descriptor.payload_size ||
            !std::equal(entry.block_uuid.begin(),
                        entry.block_uuid.end(),
                        descriptor.uuid)) {
            throw io::BinaryIoError(
                "Integrity manifest does not match the block descriptor.");
        }
        entry.checksum = checksum;
        ++integrity_payloads_written;
    };
    auto write_integrity_payload =
        [&](std::size_t entry_index,
            const BlockDescriptor& descriptor,
            const std::vector<std::uint8_t>& bytes) {
            if (bytes.size() != descriptor.payload_size) {
                throw io::BinaryIoError(
                    "Serialized block size does not match its descriptor.");
            }
            record_integrity_checksum(entry_index,
                                      descriptor,
                                      crc32_bytes(bytes));
            if (!bytes.empty()) {
                io::write_bytes(output, bytes.data(), bytes.size());
            }
        };

    constexpr std::size_t crs_integrity_index = 0;
    const std::size_t metadata_integrity_index =
        options_.layout_profile == LayoutProfile::CloudOptimized ? 1U : 2U;
    const std::size_t spatial_index_integrity_index =
        options_.layout_profile == LayoutProfile::CloudOptimized ? 2U : 1U;
    constexpr std::size_t lod_integrity_index = 3;
    const std::size_t first_point_tile_integrity_index =
        options_.with_lod ? 4U : 3U;

    write_superblock(output, superblock);
    write_root_directory(output, directory);
    write_zero_padding_to(output, root_directory_offset +
                                      root_directory_serialized_size(directory),
                          crs_payload_offset);
    if (options_.with_integrity) {
        write_integrity_payload(crs_integrity_index,
                                crs_descriptor,
                                serialize_crs_block_to_bytes(options_.crs));
    } else {
        write_crs_block(output, options_.crs);
    }

    std::uint64_t current_offset = crs_payload_offset + crs_payload_size;
    if (options_.layout_profile == LayoutProfile::CloudOptimized) {
        write_zero_padding_to(output, current_offset, metadata_payload_offset);
        if (options_.with_integrity) {
            write_integrity_payload(metadata_integrity_index,
                                    metadata_descriptor,
                                    serialize_metadata_block_to_bytes(metadata));
        } else {
            write_metadata_block(output, metadata);
        }
        current_offset = metadata_payload_offset + metadata_size;
        write_zero_padding_to(output, current_offset,
                              spatial_index_payload_offset);
        if (options_.with_integrity) {
            write_integrity_payload(
                spatial_index_integrity_index,
                spatial_index_descriptor,
                serialize_spatial_index_to_bytes(spatial_index));
        } else {
            write_spatial_index(output, spatial_index);
        }
        current_offset =
            spatial_index_payload_offset + spatial_index_payload_size;
    } else {
        write_zero_padding_to(output, current_offset,
                              spatial_index_payload_offset);
        if (options_.with_integrity) {
            write_integrity_payload(
                spatial_index_integrity_index,
                spatial_index_descriptor,
                serialize_spatial_index_to_bytes(spatial_index));
        } else {
            write_spatial_index(output, spatial_index);
        }
        current_offset =
            spatial_index_payload_offset + spatial_index_payload_size;
        write_zero_padding_to(output, current_offset, metadata_payload_offset);
        if (options_.with_integrity) {
            write_integrity_payload(metadata_integrity_index,
                                    metadata_descriptor,
                                    serialize_metadata_block_to_bytes(metadata));
        } else {
            write_metadata_block(output, metadata);
        }
        current_offset = metadata_payload_offset + metadata_size;
    }

    if (options_.with_lod) {
        write_zero_padding_to(output, current_offset, lod_payload_offset);
        if (options_.with_integrity) {
            write_integrity_payload(lod_integrity_index,
                                    lod_descriptor,
                                    serialize_lod_summary_block_to_bytes(
                                        lod_summary));
        } else {
            write_lod_summary_block(output, lod_summary);
        }
        current_offset = lod_payload_offset + lod_payload_size;
    }
    for (std::size_t i = 0; i < prepared_tiles.size(); ++i) {
        throw_if_import_cancelled(options_.cancellation_requested);
        PreparedTile& prepared = prepared_tiles[i];
        write_zero_padding_to(output, current_offset,
                              prepared.descriptor.payload_offset);
        if (!prepared.staged_payload_path.empty()) {
            const CopiedPayload copied = copy_file_to_output(
                output,
                prepared.staged_payload_path,
                options_.with_integrity,
                options_.cancellation_requested);
            if (copied.size != prepared.descriptor.payload_size) {
                throw io::BinaryIoError(
                    "Staged PointTile payload size changed during writing.");
            }
            record_integrity_checksum(first_point_tile_integrity_index + i,
                                      prepared.descriptor,
                                      copied.checksum);
            remove_file_ignoring_errors(prepared.staged_payload_path);
        } else if (options_.with_integrity) {
            write_integrity_payload(first_point_tile_integrity_index + i,
                                    prepared.descriptor,
                                    serialize_point_tile_to_bytes(
                                        prepared.tile));
        } else {
            write_point_tile(output, prepared.tile);
        }
        current_offset = prepared.descriptor.payload_offset +
                         prepared.descriptor.payload_size;
    }
    if (options_.with_integrity) {
        if (integrity_payloads_written != integrity.entries.size()) {
            throw io::BinaryIoError(
                "Integrity manifest was not populated for every block.");
        }
        throw_if_invalid(validate_integrity_block(integrity, &directory));
        write_zero_padding_to(output, current_offset,
                              integrity_payload_offset);
        write_integrity_block(output, integrity);
        current_offset = integrity_payload_offset + integrity_payload_size;
    }
    write_zero_padding_to(output, current_offset, file_size);

    DatasetBuildResult result;
    result.file_size = file_size;
    for (const PreparedTile& prepared : prepared_tiles) {
        if (prepared.point_count >
            std::numeric_limits<std::uint64_t>::max() - result.point_count) {
            throw std::overflow_error(
                "DatasetBuilder point count overflows uint64.");
        }
        result.point_count += prepared.point_count;
    }
    result.root_directory = std::move(directory);
    result.spatial_index = std::move(spatial_index);
    result.lod_summary = std::move(lod_summary);
    result.integrity = std::move(integrity);
    result.point_tile_descriptors = std::move(point_tile_descriptors);
    if (!staging_directory.empty()) {
        remove_directory_ignoring_errors(staging_directory);
    }
    return result;
}

AttributeSchema make_attribute_schema_for_points(
    const std::vector<BuildPoint>& points,
    const std::optional<AttributeSchema>& requested_schema) {
    if (requested_schema) {
        return *requested_schema;
    }

    AttributeSchema schema;
    const bool has_classification = std::any_of(
        points.begin(), points.end(),
        [](const BuildPoint& point) { return point.classification.has_value(); });
    const bool has_return_number = std::any_of(
        points.begin(), points.end(),
        [](const BuildPoint& point) { return point.return_number.has_value(); });
    const bool has_number_of_returns = std::any_of(
        points.begin(), points.end(),
        [](const BuildPoint& point) {
            return point.number_of_returns.has_value();
        });
    const bool has_scan_angle_rank = std::any_of(
        points.begin(), points.end(),
        [](const BuildPoint& point) {
            return point.scan_angle_rank.has_value();
        });
    const bool has_user_data = std::any_of(
        points.begin(), points.end(),
        [](const BuildPoint& point) { return point.user_data.has_value(); });
    const bool has_point_source_id = std::any_of(
        points.begin(), points.end(),
        [](const BuildPoint& point) {
            return point.point_source_id.has_value();
        });
    const bool has_gps_time = std::any_of(
        points.begin(), points.end(),
        [](const BuildPoint& point) { return point.gps_time.has_value(); });
    const bool has_intensity = std::any_of(
        points.begin(), points.end(),
        [](const BuildPoint& point) { return point.intensity.has_value(); });
    const bool has_red = std::any_of(
        points.begin(), points.end(),
        [](const BuildPoint& point) { return point.red.has_value(); });
    const bool has_green = std::any_of(
        points.begin(), points.end(),
        [](const BuildPoint& point) { return point.green.has_value(); });
    const bool has_blue = std::any_of(
        points.begin(), points.end(),
        [](const BuildPoint& point) { return point.blue.has_value(); });

    if (has_intensity) {
        add_attribute_if_missing(schema, "intensity", AttributeType::UInt16);
    }
    if (has_classification) {
        add_attribute_if_missing(schema, "classification",
                                 AttributeType::UInt8);
    }
    if (has_return_number) {
        add_attribute_if_missing(schema, "return_number",
                                 AttributeType::UInt8);
    }
    if (has_number_of_returns) {
        add_attribute_if_missing(schema, "number_of_returns",
                                 AttributeType::UInt8);
    }
    if (has_scan_angle_rank) {
        add_attribute_if_missing(schema, "scan_angle_rank",
                                 AttributeType::Int8);
    }
    if (has_user_data) {
        add_attribute_if_missing(schema, "user_data", AttributeType::UInt8);
    }
    if (has_point_source_id) {
        add_attribute_if_missing(schema, "point_source_id",
                                 AttributeType::UInt16);
    }
    if (has_gps_time) {
        add_attribute_if_missing(schema, "gps_time", AttributeType::Float64);
    }
    if (has_red) {
        add_attribute_if_missing(schema, "red", AttributeType::UInt16);
    }
    if (has_green) {
        add_attribute_if_missing(schema, "green", AttributeType::UInt16);
    }
    if (has_blue) {
        add_attribute_if_missing(schema, "blue", AttributeType::UInt16);
    }

    return schema;
}

PointTile make_point_tile_for_points(
    const std::vector<BuildPoint>& points,
    const AttributeSchema& schema,
    CompressionCodec attribute_compression) {
    if (points.empty()) {
        throw std::invalid_argument(
            "Cannot create a PointTile from an empty point batch.");
    }
    throw_if_invalid(validate_attribute_schema(schema));
    if (!is_codec_supported(attribute_compression)) {
        throw std::invalid_argument(
            "Requested unsupported PointTile compression codec: " +
            codec_name(attribute_compression) + ".");
    }
    std::vector<const BuildPoint*> pointers;
    pointers.reserve(points.size());
    for (const BuildPoint& point : points) {
        pointers.push_back(&point);
    }
    const PointBounds bounds = compute_bounds(pointers);
    PreparedTile prepared = make_prepared_tile(schema,
                                               pointers,
                                               bounds.min,
                                               1,
                                               0,
                                               0,
                                               attribute_compression);
    throw_if_invalid(validate_point_tile(prepared.tile));
    return std::move(prepared.tile);
}

} // namespace opx
