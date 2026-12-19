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

std::string serialize_survey(const opx::SurveyBlock& survey) {
    std::ostringstream output(std::ios::out | std::ios::binary);
    opx::write_survey_block(output, survey);
    return output.str();
}

opx::SurveyBlock deserialize_survey(const std::string& bytes) {
    std::istringstream input(bytes, std::ios::in | std::ios::binary);
    return opx::read_survey_block(input,
                                  static_cast<std::uint64_t>(bytes.size()));
}

opx::MetadataValue metadata_string(std::string value) {
    opx::MetadataValue metadata_value;
    metadata_value.type = opx::MetadataValueType::String;
    metadata_value.string_value = std::move(value);
    return metadata_value;
}

opx::MetadataValue metadata_uint64(std::uint64_t value) {
    opx::MetadataValue metadata_value;
    metadata_value.type = opx::MetadataValueType::UInt64;
    metadata_value.uint64_value = value;
    return metadata_value;
}

opx::CrsBlock make_test_crs() {
    opx::CrsBlock crs;
    crs.local_engineering_crs_name = "OPX survey test CRS";
    crs.coordinate_model.unit_name = "integer_unit";
    crs.coordinate_model.scale_x = opx::RationalScale{1, 1};
    crs.coordinate_model.scale_y = opx::RationalScale{1, 1};
    crs.coordinate_model.scale_z = opx::RationalScale{1, 1};
    return crs;
}

opx::MetadataBlock make_metadata() {
    opx::MetadataBlock metadata;
    metadata.set_string("format.name", "OPX");
    metadata.set_string("test.name", "survey");
    return metadata;
}

void assign_uuid(opx::BlockDescriptor& descriptor,
                 std::uint8_t prefix) noexcept {
    for (std::size_t i = 0; i < sizeof(descriptor.uuid); ++i) {
        descriptor.uuid[i] = static_cast<std::uint8_t>(prefix + i);
    }
}

opx::SurveyBlock make_survey() {
    opx::SurveyBlock survey;

    opx::ControlPoint control;
    control.id = 1;
    control.name = "CP-001";
    control.position = opx::IntVector3{100, 200, 10};
    control.accuracy_x = 0.001;
    control.accuracy_y = 0.002;
    control.accuracy_z = 0.003;
    control.point_type = opx::ControlPointType::Control;
    control.attributes.push_back(
        opx::MetadataEntry{"marker.kind", metadata_string("brass-disc")});

    opx::ControlPoint check;
    check.id = 2;
    check.name = "CHK-001";
    check.position = opx::IntVector3{300, 400, 20};
    check.accuracy_x = 0.004;
    check.accuracy_y = 0.005;
    check.accuracy_z = 0.006;
    check.point_type = opx::ControlPointType::Check;

    survey.network.control_points.push_back(std::move(control));
    survey.network.control_points.push_back(std::move(check));

    opx::ScanSetup setup;
    setup.id = 10;
    setup.name = "SETUP-001";
    setup.position = opx::IntVector3{150, 250, 30};
    setup.orientation_quaternion = {0.0, 0.0, 0.0, 1.0};
    setup.timestamp = "2026-05-29T12:00:00Z";
    setup.instrument_name = "test scanner";
    setup.serial_number = "SN-123";
    setup.attributes.push_back(
        opx::MetadataEntry{"setup.index", metadata_uint64(1)});
    survey.network.scan_setups.push_back(std::move(setup));

    opx::SurveyObservation first;
    first.id = 100;
    first.setup_id = 10;
    first.target_control_point_id = 1;
    first.observed_position = opx::IntVector3{101, 201, 11};
    first.residual_x = 0.001;
    first.residual_y = -0.001;
    first.residual_z = 0.0;
    first.sigma_x = 0.002;
    first.sigma_y = 0.002;
    first.sigma_z = 0.003;
    first.attributes.push_back(
        opx::MetadataEntry{"observation.kind", metadata_string("target")});

    opx::SurveyObservation second;
    second.id = 101;
    second.setup_id = 10;
    second.target_control_point_id = 2;
    second.observed_position = opx::IntVector3{299, 399, 19};
    second.residual_x = -0.001;
    second.residual_y = 0.001;
    second.residual_z = -0.001;
    second.sigma_x = 0.003;
    second.sigma_y = 0.003;
    second.sigma_z = 0.004;

    survey.network.observations.push_back(std::move(first));
    survey.network.observations.push_back(std::move(second));
    return survey;
}

void write_dataset_with_survey(const std::filesystem::path& path) {
    std::filesystem::remove(path);

    const opx::CrsBlock crs = make_test_crs();
    const opx::MetadataBlock metadata = make_metadata();
    const opx::SurveyBlock survey = make_survey();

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
    const std::uint64_t survey_payload_offset =
        align_up_to_8(metadata_payload_offset + metadata_payload_size);
    const std::uint64_t survey_payload_size =
        opx::survey_block_serialized_size(survey);
    const std::uint64_t file_size =
        align_up_to_8(survey_payload_offset + survey_payload_size);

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

    opx::BlockDescriptor survey_descriptor = opx::make_block_descriptor(
        opx::BlockType::ControlPoints,
        survey_payload_offset,
        survey_payload_size);
    assign_uuid(survey_descriptor, 0xC0U);
    directory.descriptors.push_back(survey_descriptor);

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
                          survey_payload_offset);
    opx::write_survey_block(output, survey);
    write_zero_padding_to(output,
                          survey_payload_offset + survey_payload_size,
                          file_size);
}

void test_survey_roundtrip(TestContext& context) {
    const opx::SurveyBlock decoded =
        deserialize_survey(serialize_survey(make_survey()));
    context.expect(decoded.network.control_points.size() == 2,
                   "SurveyBlock control point count round-trips");
    context.expect(decoded.network.scan_setups.size() == 1,
                   "SurveyBlock scan setup count round-trips");
    context.expect(decoded.network.observations.size() == 2,
                   "SurveyBlock observation count round-trips");
}

void test_control_point_attributes_roundtrip(TestContext& context) {
    const opx::SurveyBlock decoded =
        deserialize_survey(serialize_survey(make_survey()));
    context.expect(!decoded.network.control_points.empty() &&
                       decoded.network.control_points.front()
                               .attributes.front()
                               .value.string_value == "brass-disc",
                   "ControlPoint attributes round-trip");
}

void test_scan_setup_roundtrip(TestContext& context) {
    const opx::SurveyBlock decoded =
        deserialize_survey(serialize_survey(make_survey()));
    context.expect(!decoded.network.scan_setups.empty() &&
                       decoded.network.scan_setups.front().name ==
                           "SETUP-001",
                   "ScanSetup name round-trips");
    context.expect(!decoded.network.scan_setups.empty() &&
                       decoded.network.scan_setups.front()
                               .orientation_quaternion[3] == 1.0,
                   "ScanSetup orientation round-trips");
}

void test_survey_observation_roundtrip(TestContext& context) {
    const opx::SurveyBlock decoded =
        deserialize_survey(serialize_survey(make_survey()));
    context.expect(!decoded.network.observations.empty() &&
                       decoded.network.observations.front().setup_id == 10,
                   "SurveyObservation setup reference round-trips");
    context.expect(!decoded.network.observations.empty() &&
                       decoded.network.observations.front().sigma_z == 0.003,
                   "SurveyObservation sigma round-trips");
}

void test_duplicate_control_point_id(TestContext& context) {
    opx::SurveyBlock survey = make_survey();
    survey.network.control_points.back().id =
        survey.network.control_points.front().id;
    context.expect(!opx::validate_survey_block(survey).ok(),
                   "duplicate control point id fails validation");
}

void test_empty_control_point_name(TestContext& context) {
    opx::SurveyBlock survey = make_survey();
    survey.network.control_points.front().name.clear();
    context.expect(!opx::validate_survey_block(survey).ok(),
                   "empty control point name fails validation");
}

void test_unsupported_flags(TestContext& context) {
    opx::SurveyBlock survey = make_survey();
    survey.flags = 1;
    context.expect(!opx::validate_survey_block(survey).ok(),
                   "unsupported Survey flags fail validation");
}

void test_duplicate_scan_setup_id(TestContext& context) {
    opx::SurveyBlock survey = make_survey();
    survey.network.scan_setups.push_back(survey.network.scan_setups.front());
    context.expect(!opx::validate_survey_block(survey).ok(),
                   "duplicate scan setup id fails validation");
}

void test_duplicate_observation_id(TestContext& context) {
    opx::SurveyBlock survey = make_survey();
    survey.network.observations.back().id =
        survey.network.observations.front().id;
    context.expect(!opx::validate_survey_block(survey).ok(),
                   "duplicate observation id fails validation");
}

void test_observation_missing_setup(TestContext& context) {
    opx::SurveyBlock survey = make_survey();
    survey.network.observations.front().setup_id = 999;
    context.expect(!opx::validate_survey_block(survey).ok(),
                   "observation referencing missing setup fails validation");
}

void test_observation_missing_control_point(TestContext& context) {
    opx::SurveyBlock survey = make_survey();
    survey.network.observations.front().target_control_point_id = 999;
    context.expect(
        !opx::validate_survey_block(survey).ok(),
        "observation referencing missing control point fails validation");
}

void test_negative_accuracy(TestContext& context) {
    opx::SurveyBlock survey = make_survey();
    survey.network.control_points.front().accuracy_x = -0.001;
    context.expect(!opx::validate_survey_block(survey).ok(),
                   "negative control point accuracy fails validation");
}

void test_negative_sigma(TestContext& context) {
    opx::SurveyBlock survey = make_survey();
    survey.network.observations.front().sigma_x = -0.001;
    context.expect(!opx::validate_survey_block(survey).ok(),
                   "negative observation sigma fails validation");
}

void test_truncated_payload(TestContext& context) {
    std::string bytes = serialize_survey(make_survey());
    bytes.pop_back();

    bool threw = false;
    try {
        (void)deserialize_survey(bytes);
    } catch (const std::exception&) {
        threw = true;
    }
    context.expect(threw, "truncated Survey payload fails to read");
}

void test_dataset_reads_survey_blocks(TestContext& context) {
    const std::filesystem::path path = test_path("opx-survey-dataset.opx");
    write_dataset_with_survey(path);

    const opx::Dataset dataset = opx::open_dataset(path);
    const std::vector<opx::SurveyBlock> surveys = dataset.survey_blocks();
    context.expect(surveys.size() == 1, "Dataset reads Survey blocks");
    context.expect(!surveys.empty() &&
                       surveys.front().network.control_points.size() == 2,
                   "Dataset exposes Survey block contents");

    std::filesystem::remove(path);
}

} // namespace

int main() {
    TestContext context;

    try {
        test_survey_roundtrip(context);
        test_control_point_attributes_roundtrip(context);
        test_scan_setup_roundtrip(context);
        test_survey_observation_roundtrip(context);
        test_duplicate_control_point_id(context);
        test_empty_control_point_name(context);
        test_unsupported_flags(context);
        test_duplicate_scan_setup_id(context);
        test_duplicate_observation_id(context);
        test_observation_missing_setup(context);
        test_observation_missing_control_point(context);
        test_negative_accuracy(context);
        test_negative_sigma(context);
        test_truncated_payload(context);
        test_dataset_reads_survey_blocks(context);
    } catch (const std::exception& error) {
        std::cerr << "Unhandled exception: " << error.what() << '\n';
        return 1;
    }

    if (context.failures != 0) {
        std::cerr << context.failures << " test failure(s)\n";
        return 1;
    }

    std::cout << "All Survey tests passed\n";
    return 0;
}
