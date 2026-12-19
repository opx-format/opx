#pragma once

#include <opx/block_directory.hpp>
#include <opx/compression.hpp>
#include <opx/coordinate_model.hpp>

#include <array>
#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <optional>
#include <string>
#include <vector>

namespace opx {

inline constexpr char kSensorObservationBlockMagic[4] = {'O', 'P', 'X', 'R'};
inline constexpr std::uint16_t kSensorObservationBlockVersionMajor = 1;
inline constexpr std::uint16_t kSensorObservationBlockVersionMinor = 0;
inline constexpr std::uint64_t kKnownSensorObservationFlags = 0;
inline constexpr std::uint64_t kSensorObservationBlockHeaderSize = 80;
inline constexpr std::uint64_t kSensorObservationStreamHeaderSize = 64;
inline constexpr std::uint64_t kMaxSensorObservationStreams = 1'000'000;
inline constexpr std::uint64_t kMaxSensorObservationBytes =
    512ULL * 1024ULL * 1024ULL;

enum class SensorRepresentation : std::uint32_t {
    Spherical = 1,
    SensorNative = 2
};

enum class SensorStreamKind : std::uint32_t {
    HorizontalAngle = 1,
    VerticalAngle = 2,
    SlopeDistance = 3,
    CorrectedDistance = 4,
    RawDistance = 5,
    Intensity = 6,
    Timestamp = 7,
    Row = 8,
    Column = 9,
    ReturnNumber = 10,
    AtmosphericCorrection = 11,
    EdmScaleCorrection = 12,
    EdmZeroPointCorrection = 13
};

enum class SensorStreamType : std::uint32_t {
    Float64 = 1,
    UInt8 = 2,
    UInt16 = 3,
    UInt32 = 4,
    Int32 = 5
};

struct SensorObservationStream {
    SensorStreamKind kind = SensorStreamKind::HorizontalAngle;
    SensorStreamType type = SensorStreamType::Float64;
    RationalScale scale{1, 1};
    double offset = 0.0;
    CompressionDescriptor compression;
    std::vector<std::uint8_t> data;
};

struct SensorObservationBlock {
    std::uint16_t version_major = kSensorObservationBlockVersionMajor;
    std::uint16_t version_minor = kSensorObservationBlockVersionMinor;
    std::uint64_t flags = 0;
    std::uint64_t sensor_id = 0;
    std::optional<std::uint64_t> station_id;
    std::optional<std::array<std::uint8_t, 16>> linked_point_tile_uuid;
    SensorRepresentation representation = SensorRepresentation::Spherical;
    std::uint64_t observation_count = 0;
    std::vector<SensorObservationStream> streams;
};

std::uint32_t sensor_representation_value(
    SensorRepresentation representation) noexcept;
bool is_known_sensor_representation(std::uint32_t representation) noexcept;
std::string sensor_representation_name(SensorRepresentation representation);

std::uint32_t sensor_stream_kind_value(SensorStreamKind kind) noexcept;
bool is_known_sensor_stream_kind(std::uint32_t kind) noexcept;
std::string sensor_stream_kind_name(SensorStreamKind kind);

std::uint32_t sensor_stream_type_value(SensorStreamType type) noexcept;
bool is_known_sensor_stream_type(std::uint32_t type) noexcept;
std::string sensor_stream_type_name(SensorStreamType type);
std::uint64_t sensor_stream_type_size(SensorStreamType type) noexcept;

std::uint64_t sensor_observation_stream_uncompressed_size(
    const SensorObservationBlock& block,
    const SensorObservationStream& stream) noexcept;
std::uint64_t sensor_observation_block_serialized_size(
    const SensorObservationBlock& block) noexcept;

SensorObservationBlock read_sensor_observation_block(
    std::istream& input,
    std::uint64_t payload_size = 0);
void write_sensor_observation_block(
    std::ostream& output,
    const SensorObservationBlock& block);

SensorObservationBlock read_sensor_observation_block_file(
    const std::filesystem::path& path,
    std::uint64_t payload_offset,
    std::uint64_t payload_size);
SensorObservationBlock read_sensor_observation_block_file(
    const std::filesystem::path& path,
    const BlockDescriptor& descriptor);

} // namespace opx
