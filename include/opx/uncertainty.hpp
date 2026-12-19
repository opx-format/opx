#pragma once

#include <opx/block_directory.hpp>
#include <opx/metadata.hpp>

#include <array>
#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <optional>
#include <string>
#include <vector>

namespace opx {

inline constexpr char kQualityBlockMagic[4] = {'O', 'P', 'X', 'U'};
inline constexpr std::uint16_t kQualityBlockVersionMajor = 1;
inline constexpr std::uint16_t kQualityBlockVersionMinor = 0;
inline constexpr std::uint64_t kKnownQualityFlags = 0;
inline constexpr std::uint64_t kQualityBlockHeaderSize = 24;
inline constexpr std::uint64_t kMaxQualityRecords = 1'000'000;
inline constexpr std::uint64_t kMaxQualityStringBytes =
    16ULL * 1024ULL * 1024ULL;
inline constexpr std::uint64_t kMaxQualityMetadataEntries = 1'000'000;

struct CovarianceMatrix3x3 {
    std::array<double, 9> values{};
};

struct CovarianceMatrix6x6 {
    std::array<double, 36> values{};
};

struct UncertaintyScalar {
    double value = 0.0;
    std::string unit;
};

struct UncertaintyEllipsoid {
    double semi_major = 0.0;
    double semi_intermediate = 0.0;
    double semi_minor = 0.0;
    std::array<double, 4> orientation_quaternion{0.0, 0.0, 0.0, 1.0};
    std::string unit;
};

struct QualityMetadata {
    std::vector<MetadataEntry> entries;
};

enum class QualityTargetKind : std::uint32_t {
    ControlPoint = 1,
    ScanSetup = 2,
    SurveyObservation = 3,
    Transform = 4,
    PointTile = 5,
    Dataset = 6
};

enum class CovarianceType : std::uint32_t {
    None = 0,
    Matrix3x3 = 1,
    Matrix6x6 = 2,
    Diagonal3 = 3,
    Scalar = 4
};

struct QualityRecord {
    QualityTargetKind target_kind = QualityTargetKind::Dataset;
    std::uint64_t target_id = 0;
    std::array<std::uint8_t, 16> target_uuid{};
    CovarianceType covariance_type = CovarianceType::None;
    std::vector<double> values;
    std::string unit;
    std::optional<double> confidence_level;
    std::vector<MetadataEntry> metadata;
};

struct QualityBlock {
    std::uint16_t version_major = kQualityBlockVersionMajor;
    std::uint16_t version_minor = kQualityBlockVersionMinor;
    std::uint64_t flags = 0;
    std::vector<QualityRecord> records;
};

std::uint32_t quality_target_kind_value(QualityTargetKind kind) noexcept;
bool is_known_quality_target_kind(std::uint32_t kind) noexcept;
std::string quality_target_kind_name(QualityTargetKind kind);

std::uint32_t covariance_type_value(CovarianceType type) noexcept;
bool is_known_covariance_type(std::uint32_t type) noexcept;
std::string covariance_type_name(CovarianceType type);
std::uint64_t covariance_value_count(CovarianceType type) noexcept;

std::uint64_t quality_block_serialized_size(
    const QualityBlock& block) noexcept;

QualityBlock read_quality_block(std::istream& input,
                                std::uint64_t payload_size = 0);
void write_quality_block(std::ostream& output, const QualityBlock& block);

QualityBlock read_quality_block_file(const std::filesystem::path& path,
                                     std::uint64_t payload_offset,
                                     std::uint64_t payload_size);
QualityBlock read_quality_block_file(const std::filesystem::path& path,
                                     const BlockDescriptor& descriptor);

} // namespace opx
