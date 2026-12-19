#pragma once

#include <opx/attribute_schema.hpp>
#include <opx/block_directory.hpp>
#include <opx/compression.hpp>
#include <opx/coordinate_model.hpp>

#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace opx {

inline constexpr char kPointTileMagic[4] = {'O', 'P', 'X', 'T'};
inline constexpr std::uint16_t kPointTileVersionMajor = 1;
inline constexpr std::uint16_t kPointTileVersionMinor = 1;
inline constexpr std::uint64_t kKnownPointTileFlags = 0;
inline constexpr std::uint32_t kPointTileHeaderSize = 112;

enum class PositionDeltaType : std::uint32_t {
    Int32 = 1,
    Int64 = 2
};

struct PointTileHeader {
    std::uint16_t version_major = kPointTileVersionMajor;
    std::uint16_t version_minor = kPointTileVersionMinor;
    std::uint64_t flags = 0;
    std::uint64_t point_count = 0;
    std::uint32_t schema_id = 1;
    PositionDeltaType position_delta_type = PositionDeltaType::Int32;
    std::uint32_t stream_count = 0;
    std::uint32_t reserved = 0;
    IntVector3 tile_origin;
    IntVector3 tile_bbox_min_delta;
    IntVector3 tile_bbox_max_delta;
};

struct PointPositionStreams {
    std::vector<std::int32_t> x_i32;
    std::vector<std::int32_t> y_i32;
    std::vector<std::int32_t> z_i32;
    std::vector<std::int64_t> x_i64;
    std::vector<std::int64_t> y_i64;
    std::vector<std::int64_t> z_i64;
};

struct AttributeValueStream {
    std::string attribute_name;
    std::uint16_t component_index = 0;
    AttributeType type = AttributeType::UInt8;
    std::vector<std::int64_t> signed_values;
    std::vector<std::uint64_t> unsigned_values;
    std::vector<double> float_values;
};

struct PointTile {
    std::uint16_t version_major = kPointTileVersionMajor;
    std::uint16_t version_minor = kPointTileVersionMinor;
    std::uint64_t flags = 0;
    std::uint64_t point_count = 0;
    AttributeSchema schema;
    IntVector3 tile_origin;
    IntVector3 tile_bbox_min_delta;
    IntVector3 tile_bbox_max_delta;
    PositionDeltaType position_delta_type = PositionDeltaType::Int32;
    std::uint32_t declared_stream_count = 0;
    PointPositionStreams positions;
    std::vector<AttributeValueStream> attribute_streams;
    std::vector<CompressionDescriptor> stream_compression;

    template <typename T>
    void set_attribute(const std::string& name, const std::vector<T>& values);
};

std::uint32_t position_delta_type_value(PositionDeltaType type) noexcept;
bool is_known_position_delta_type(std::uint32_t type) noexcept;
std::string position_delta_type_name(PositionDeltaType type);

std::uint32_t point_tile_stream_count(const PointTile& tile) noexcept;
std::uint64_t point_tile_serialized_size(const PointTile& tile) noexcept;
std::uint32_t point_tile_attribute_stream_index(
    const PointTile& tile,
    const std::string& attribute_name,
    std::uint16_t component_index = 0);
void set_point_tile_stream_compression(PointTile& tile,
                                       std::uint32_t stream_index,
                                       CompressionCodec codec);
void set_point_tile_attribute_compression(
    PointTile& tile,
    const std::string& attribute_name,
    CompressionCodec codec,
    std::uint16_t component_index = 0);

PointTile read_point_tile(std::istream& input,
                          std::uint64_t payload_size = 0);
PointTile read_point_tile_metadata(std::istream& input,
                                   std::uint64_t payload_size = 0);
void write_point_tile(std::ostream& output, const PointTile& tile);

PointTile read_point_tile_file(const std::filesystem::path& path,
                               std::uint64_t payload_offset,
                               std::uint64_t payload_size);
PointTile read_point_tile_file(const std::filesystem::path& path,
                               const BlockDescriptor& descriptor);

template <typename T>
AttributeType attribute_type_for();

template <>
inline AttributeType attribute_type_for<std::int8_t>() {
    return AttributeType::Int8;
}

template <>
inline AttributeType attribute_type_for<std::uint8_t>() {
    return AttributeType::UInt8;
}

template <>
inline AttributeType attribute_type_for<std::int16_t>() {
    return AttributeType::Int16;
}

template <>
inline AttributeType attribute_type_for<std::uint16_t>() {
    return AttributeType::UInt16;
}

template <>
inline AttributeType attribute_type_for<std::int32_t>() {
    return AttributeType::Int32;
}

template <>
inline AttributeType attribute_type_for<std::uint32_t>() {
    return AttributeType::UInt32;
}

template <>
inline AttributeType attribute_type_for<std::int64_t>() {
    return AttributeType::Int64;
}

template <>
inline AttributeType attribute_type_for<std::uint64_t>() {
    return AttributeType::UInt64;
}

template <>
inline AttributeType attribute_type_for<float>() {
    return AttributeType::Float32;
}

template <>
inline AttributeType attribute_type_for<double>() {
    return AttributeType::Float64;
}

template <typename T>
void PointTile::set_attribute(const std::string& name,
                              const std::vector<T>& values) {
    AttributeValueStream stream;
    stream.attribute_name = name;
    stream.component_index = 0;
    stream.type = attribute_type_for<T>();

    if constexpr (std::is_floating_point_v<T>) {
        stream.float_values.reserve(values.size());
        for (const T value : values) {
            stream.float_values.push_back(static_cast<double>(value));
        }
    } else if constexpr (std::is_signed_v<T>) {
        stream.signed_values.reserve(values.size());
        for (const T value : values) {
            stream.signed_values.push_back(static_cast<std::int64_t>(value));
        }
    } else {
        stream.unsigned_values.reserve(values.size());
        for (const T value : values) {
            stream.unsigned_values.push_back(static_cast<std::uint64_t>(value));
        }
    }

    for (AttributeValueStream& existing : attribute_streams) {
        if (existing.attribute_name == name && existing.component_index == 0) {
            existing = std::move(stream);
            return;
        }
    }
    attribute_streams.push_back(std::move(stream));
}

} // namespace opx
