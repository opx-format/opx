#pragma once

#include <opx/block_directory.hpp>
#include <opx/coordinate_model.hpp>
#include <opx/metadata.hpp>

#include <array>
#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <string>
#include <vector>

namespace opx {

inline constexpr char kSurveyBlockMagic[4] = {'O', 'P', 'X', 'S'};
inline constexpr std::uint16_t kSurveyBlockVersionMajor = 1;
inline constexpr std::uint16_t kSurveyBlockVersionMinor = 0;
inline constexpr std::uint64_t kKnownSurveyFlags = 0;
inline constexpr std::uint64_t kSurveyBlockHeaderSize = 40;
inline constexpr std::uint64_t kMaxSurveyStringBytes =
    16ULL * 1024ULL * 1024ULL;
inline constexpr std::uint64_t kMaxSurveyControlPoints = 1'000'000;
inline constexpr std::uint64_t kMaxSurveyScanSetups = 1'000'000;
inline constexpr std::uint64_t kMaxSurveyObservations = 1'000'000;
inline constexpr std::uint64_t kMaxSurveyAttributes = 1'000'000;

enum class ControlPointType : std::uint32_t {
    Unknown = 0,
    Control = 1,
    Check = 2,
    Tie = 3,
    Temporary = 4
};

struct ControlPoint {
    std::uint64_t id = 0;
    std::string name;
    IntVector3 position;
    double accuracy_x = 0.0;
    double accuracy_y = 0.0;
    double accuracy_z = 0.0;
    ControlPointType point_type = ControlPointType::Unknown;
    std::vector<MetadataEntry> attributes;
};

struct ScanSetup {
    std::uint64_t id = 0;
    std::string name;
    IntVector3 position;
    std::array<double, 4> orientation_quaternion{0.0, 0.0, 0.0, 1.0};
    std::string timestamp;
    std::string instrument_name;
    std::string serial_number;
    std::vector<MetadataEntry> attributes;
};

struct SurveyObservation {
    std::uint64_t id = 0;
    std::uint64_t setup_id = 0;
    std::uint64_t target_control_point_id = 0;
    IntVector3 observed_position;
    double residual_x = 0.0;
    double residual_y = 0.0;
    double residual_z = 0.0;
    double sigma_x = 0.0;
    double sigma_y = 0.0;
    double sigma_z = 0.0;
    std::vector<MetadataEntry> attributes;
};

struct SurveyNetwork {
    std::vector<ControlPoint> control_points;
    std::vector<ScanSetup> scan_setups;
    std::vector<SurveyObservation> observations;
};

struct SurveyBlock {
    std::uint16_t version_major = kSurveyBlockVersionMajor;
    std::uint16_t version_minor = kSurveyBlockVersionMinor;
    std::uint64_t flags = 0;
    SurveyNetwork network;
};

std::uint32_t control_point_type_value(ControlPointType type) noexcept;
bool is_known_control_point_type(std::uint32_t type) noexcept;
std::string control_point_type_name(ControlPointType type);

std::uint64_t survey_block_serialized_size(
    const SurveyBlock& survey) noexcept;

SurveyBlock read_survey_block(std::istream& input,
                              std::uint64_t payload_size = 0);
void write_survey_block(std::ostream& output, const SurveyBlock& survey);

SurveyBlock read_survey_block_file(const std::filesystem::path& path,
                                   std::uint64_t payload_offset,
                                   std::uint64_t payload_size);
SurveyBlock read_survey_block_file(const std::filesystem::path& path,
                                   const BlockDescriptor& descriptor);

} // namespace opx
