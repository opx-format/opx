#pragma once

#include <opx/block_directory.hpp>
#include <opx/coordinate_model.hpp>
#include <opx/metadata.hpp>

#include <array>
#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <optional>
#include <string>
#include <vector>

namespace opx {

inline constexpr char kTransformBlockMagic[4] = {'O', 'P', 'X', 'F'};
inline constexpr std::uint16_t kTransformBlockVersionMajor = 1;
inline constexpr std::uint16_t kTransformBlockVersionMinor = 0;
inline constexpr std::uint64_t kKnownTransformFlags = 0;
inline constexpr std::uint64_t kTransformBlockHeaderSize = 24;
inline constexpr std::uint64_t kMaxTransformRecords = 1'000'000;
inline constexpr std::uint64_t kMaxTransformStringBytes =
    16ULL * 1024ULL * 1024ULL;
inline constexpr std::uint64_t kMaxTransformMetadataEntries = 1'000'000;

enum class TransformType : std::uint32_t {
    Matrix4x4 = 1,
    QuaternionTranslation = 2,
    Helmert7Parameter = 3,
    LocalEngineeringTransform = 4,
    StationPose = 5,
    SensorPose = 6
};

struct QuaternionTranslation {
    double qx = 0.0;
    double qy = 0.0;
    double qz = 0.0;
    double qw = 1.0;
    double tx = 0.0;
    double ty = 0.0;
    double tz = 0.0;
};

struct Helmert7Parameter {
    double tx = 0.0;
    double ty = 0.0;
    double tz = 0.0;
    double rx = 0.0;
    double ry = 0.0;
    double rz = 0.0;
    double scale_ppm = 0.0;
};

struct LocalEngineeringTransform {
    IntVector3 origin;
    std::array<double, 4> rotation_quaternion{0.0, 0.0, 0.0, 1.0};
    double scale = 1.0;
};

struct StationPose {
    std::uint64_t station_id = 0;
    IntVector3 position;
    std::array<double, 4> orientation_quaternion{0.0, 0.0, 0.0, 1.0};
};

struct SensorPose {
    std::uint64_t sensor_id = 0;
    std::uint64_t station_id = 0;
    IntVector3 position;
    std::array<double, 4> orientation_quaternion{0.0, 0.0, 0.0, 1.0};
};

struct TransformRecord {
    std::uint64_t transform_id = 0;
    std::array<std::uint8_t, 16> uuid{};
    std::string name;
    TransformType type = TransformType::Matrix4x4;
    std::string source_crs;
    std::string target_crs;
    std::optional<std::uint64_t> parent_transform_id;
    std::array<double, 16> matrix4x4{};
    QuaternionTranslation quaternion_translation;
    Helmert7Parameter helmert7;
    LocalEngineeringTransform local_engineering;
    StationPose station_pose;
    SensorPose sensor_pose;
    std::vector<MetadataEntry> metadata;
};

struct TransformBlock {
    std::uint16_t version_major = kTransformBlockVersionMajor;
    std::uint16_t version_minor = kTransformBlockVersionMinor;
    std::uint64_t flags = 0;
    std::vector<TransformRecord> transforms;
};

std::uint32_t transform_type_value(TransformType type) noexcept;
bool is_known_transform_type(std::uint32_t type) noexcept;
std::string transform_type_name(TransformType type);

std::uint64_t transform_block_serialized_size(
    const TransformBlock& block) noexcept;

TransformBlock read_transform_block(std::istream& input,
                                    std::uint64_t payload_size = 0);
void write_transform_block(std::ostream& output, const TransformBlock& block);

TransformBlock read_transform_block_file(const std::filesystem::path& path,
                                         std::uint64_t payload_offset,
                                         std::uint64_t payload_size);
TransformBlock read_transform_block_file(const std::filesystem::path& path,
                                         const BlockDescriptor& descriptor);

} // namespace opx
