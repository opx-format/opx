#include <opx/survey.hpp>

#include <opx/binary_io.hpp>
#include <opx/validation.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <ios>
#include <limits>
#include <sstream>
#include <string>
#include <utility>

namespace opx {

namespace {

std::uint64_t padded_size(std::uint64_t byte_size) noexcept {
    const std::uint64_t padding = (8U - (byte_size % 8U)) % 8U;
    if (byte_size > std::numeric_limits<std::uint64_t>::max() - padding) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return byte_size + padding;
}

std::uint64_t padded_string_size(std::uint64_t byte_size) noexcept {
    const std::uint64_t padded = padded_size(byte_size);
    if (padded == std::numeric_limits<std::uint64_t>::max() ||
        padded > std::numeric_limits<std::uint64_t>::max() - 8U) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return 8U + padded;
}

bool checked_add(std::uint64_t left,
                 std::uint64_t right,
                 std::uint64_t& result) noexcept {
    if (right > std::numeric_limits<std::uint64_t>::max() - left) {
        return false;
    }
    result = left + right;
    return true;
}

std::uint64_t add_or_max(std::uint64_t total,
                         std::uint64_t amount) noexcept {
    std::uint64_t next = 0;
    if (!checked_add(total, amount, next)) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return next;
}

ValidationResult single_error(ValidationCode code, std::string message) {
    ValidationResult result;
    result.add(code, std::move(message));
    return result;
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

    std::uint8_t read_u8() {
        std::uint8_t value = 0;
        read(&value, sizeof(value));
        return value;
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

    double read_f64() {
        require(8);
        const double value = io::read_f64_le(input_);
        consume(8);
        return value;
    }

private:
    void require(std::uint64_t size) const {
        if (bounded_ && size > remaining_) {
            throw io::BinaryIoError("Truncated Survey block payload.");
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

std::string hex_u32(std::uint32_t value) {
    std::ostringstream output;
    output << "0x" << std::hex << std::setw(8) << std::setfill('0')
           << value;
    return output.str();
}

std::string hex_u8(std::uint8_t value) {
    std::ostringstream output;
    output << "0x" << std::hex << std::setw(2) << std::setfill('0')
           << static_cast<unsigned int>(value);
    return output.str();
}

void read_zero_padding(PayloadReader& reader,
                       std::uint64_t byte_count,
                       const char* field_name) {
    if (byte_count == 0) {
        return;
    }

    std::array<char, 8> padding{};
    reader.read(padding.data(), static_cast<std::size_t>(byte_count));
    const bool all_zero = std::all_of(
        padding.begin(),
        padding.begin() + static_cast<std::ptrdiff_t>(byte_count),
        [](char value) { return value == '\0'; });
    if (!all_zero) {
        throw OpxFormatError(single_error(
            ValidationCode::nonzero_alignment_padding,
            std::string(field_name) + " padding must be zero."));
    }
}

std::string read_string(PayloadReader& reader, const char* field_name) {
    const std::uint64_t byte_length = reader.read_u64();
    if (byte_length > kMaxSurveyStringBytes ||
        byte_length >
            static_cast<std::uint64_t>(
                std::numeric_limits<std::size_t>::max())) {
        throw OpxFormatError(single_error(
            ValidationCode::invalid_survey_payload,
            std::string(field_name) + " string is too large."));
    }

    std::string value(static_cast<std::size_t>(byte_length), '\0');
    if (!value.empty()) {
        reader.read(value.data(), value.size());
    }
    read_zero_padding(reader, padded_size(byte_length) - byte_length,
                      field_name);
    return value;
}

void write_zero_padding(std::ostream& output, std::uint64_t byte_count) {
    const std::array<char, 8> padding{};
    if (byte_count != 0) {
        io::write_bytes(output,
                        padding.data(),
                        static_cast<std::size_t>(byte_count));
    }
}

void write_string(std::ostream& output, const std::string& value) {
    io::write_u64_le(output, static_cast<std::uint64_t>(value.size()));
    if (!value.empty()) {
        io::write_bytes(output, value.data(), value.size());
    }
    write_zero_padding(output,
                       padded_size(static_cast<std::uint64_t>(value.size())) -
                           static_cast<std::uint64_t>(value.size()));
}

std::uint64_t metadata_value_payload_size(
    const MetadataValue& value) noexcept {
    switch (value.type) {
    case MetadataValueType::Null:
        return 0;
    case MetadataValueType::String:
        return padded_string_size(
            static_cast<std::uint64_t>(value.string_value.size()));
    case MetadataValueType::Int64:
    case MetadataValueType::UInt64:
    case MetadataValueType::Float64:
    case MetadataValueType::Bool:
        return 8;
    }
    return std::numeric_limits<std::uint64_t>::max();
}

std::uint64_t metadata_entry_serialized_size(
    const MetadataEntry& entry) noexcept {
    std::uint64_t total = padded_string_size(
        static_cast<std::uint64_t>(entry.key.size()));
    if (total == std::numeric_limits<std::uint64_t>::max()) {
        return total;
    }
    total = add_or_max(total, 8);
    if (total == std::numeric_limits<std::uint64_t>::max()) {
        return total;
    }
    return add_or_max(total, metadata_value_payload_size(entry.value));
}

std::uint64_t attributes_serialized_size(
    const std::vector<MetadataEntry>& attributes) noexcept {
    std::uint64_t total = 8;
    for (const MetadataEntry& entry : attributes) {
        total = add_or_max(total, metadata_entry_serialized_size(entry));
        if (total == std::numeric_limits<std::uint64_t>::max()) {
            return total;
        }
    }
    return total;
}

MetadataEntry read_metadata_entry(PayloadReader& reader,
                                  const char* field_name) {
    MetadataEntry entry;
    entry.key = read_string(reader, field_name);

    const std::uint8_t type = reader.read_u8();
    read_zero_padding(reader, 7, field_name);
    if (!is_known_metadata_value_type(type)) {
        throw OpxFormatError(single_error(
            ValidationCode::invalid_survey_payload,
            std::string(field_name) + " metadata value type " +
                hex_u8(type) + " is unsupported."));
    }

    entry.value.type = static_cast<MetadataValueType>(type);
    switch (entry.value.type) {
    case MetadataValueType::Null:
        break;
    case MetadataValueType::String:
        entry.value.string_value = read_string(reader, field_name);
        break;
    case MetadataValueType::Int64:
        entry.value.int64_value = reader.read_i64();
        break;
    case MetadataValueType::UInt64:
        entry.value.uint64_value = reader.read_u64();
        break;
    case MetadataValueType::Float64:
        entry.value.float64_value = reader.read_f64();
        break;
    case MetadataValueType::Bool: {
        const std::uint8_t value = reader.read_u8();
        read_zero_padding(reader, 7, field_name);
        if (value > 1U) {
            throw OpxFormatError(single_error(
                ValidationCode::invalid_survey_payload,
                std::string(field_name) +
                    " bool values must be encoded as 0 or 1."));
        }
        entry.value.bool_value = value != 0;
        break;
    }
    }

    return entry;
}

std::vector<MetadataEntry> read_attributes(PayloadReader& reader,
                                           const char* field_name) {
    const std::uint64_t attribute_count = reader.read_u64();
    if (attribute_count > kMaxSurveyAttributes ||
        attribute_count >
            static_cast<std::uint64_t>(
                std::numeric_limits<std::size_t>::max())) {
        throw OpxFormatError(single_error(
            ValidationCode::invalid_survey_payload,
            std::string(field_name) +
                " attribute count exceeds the reader limit."));
    }

    std::vector<MetadataEntry> attributes;
    attributes.reserve(static_cast<std::size_t>(attribute_count));
    for (std::uint64_t i = 0; i < attribute_count; ++i) {
        attributes.push_back(read_metadata_entry(reader, field_name));
    }
    return attributes;
}

void write_metadata_value(std::ostream& output,
                          const MetadataValue& value) {
    const std::uint8_t type = metadata_value_type_value(value.type);
    io::write_bytes(output, &type, sizeof(type));
    write_zero_padding(output, 7);

    switch (value.type) {
    case MetadataValueType::Null:
        break;
    case MetadataValueType::String:
        write_string(output, value.string_value);
        break;
    case MetadataValueType::Int64:
        io::write_i64_le(output, value.int64_value);
        break;
    case MetadataValueType::UInt64:
        io::write_u64_le(output, value.uint64_value);
        break;
    case MetadataValueType::Float64:
        io::write_f64_le(output, value.float64_value);
        break;
    case MetadataValueType::Bool: {
        const std::uint8_t bool_value = value.bool_value ? 1U : 0U;
        io::write_bytes(output, &bool_value, sizeof(bool_value));
        write_zero_padding(output, 7);
        break;
    }
    }
}

void write_metadata_entry(std::ostream& output,
                          const MetadataEntry& entry) {
    write_string(output, entry.key);
    write_metadata_value(output, entry.value);
}

void write_attributes(std::ostream& output,
                      const std::vector<MetadataEntry>& attributes) {
    io::write_u64_le(output,
                     static_cast<std::uint64_t>(attributes.size()));
    for (const MetadataEntry& entry : attributes) {
        write_metadata_entry(output, entry);
    }
}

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

ControlPoint read_control_point(PayloadReader& reader) {
    ControlPoint point;
    point.id = reader.read_u64();
    point.position = read_vector3(reader);
    point.accuracy_x = reader.read_f64();
    point.accuracy_y = reader.read_f64();
    point.accuracy_z = reader.read_f64();
    const std::uint32_t point_type = reader.read_u32();
    const std::uint32_t reserved = reader.read_u32();

    ValidationResult result;
    if (!is_known_control_point_type(point_type)) {
        result.add(ValidationCode::invalid_survey_payload,
                   "ControlPoint point_type " + hex_u32(point_type) +
                       " is unsupported.");
    }
    if (reserved != 0) {
        result.add(ValidationCode::nonzero_reserved_bytes,
                   "ControlPoint reserved bytes must be zero.");
    }
    throw_if_invalid(std::move(result));

    point.point_type = static_cast<ControlPointType>(point_type);
    point.name = read_string(reader, "survey.control_point.name");
    point.attributes = read_attributes(reader, "survey.control_point");
    return point;
}

void write_control_point(std::ostream& output, const ControlPoint& point) {
    io::write_u64_le(output, point.id);
    write_vector3(output, point.position);
    io::write_f64_le(output, point.accuracy_x);
    io::write_f64_le(output, point.accuracy_y);
    io::write_f64_le(output, point.accuracy_z);
    io::write_u32_le(output, control_point_type_value(point.point_type));
    io::write_u32_le(output, 0);
    write_string(output, point.name);
    write_attributes(output, point.attributes);
}

ScanSetup read_scan_setup(PayloadReader& reader) {
    ScanSetup setup;
    setup.id = reader.read_u64();
    setup.position = read_vector3(reader);
    for (double& component : setup.orientation_quaternion) {
        component = reader.read_f64();
    }
    setup.name = read_string(reader, "survey.scan_setup.name");
    setup.timestamp = read_string(reader, "survey.scan_setup.timestamp");
    setup.instrument_name =
        read_string(reader, "survey.scan_setup.instrument_name");
    setup.serial_number =
        read_string(reader, "survey.scan_setup.serial_number");
    setup.attributes = read_attributes(reader, "survey.scan_setup");
    return setup;
}

void write_scan_setup(std::ostream& output, const ScanSetup& setup) {
    io::write_u64_le(output, setup.id);
    write_vector3(output, setup.position);
    for (const double component : setup.orientation_quaternion) {
        io::write_f64_le(output, component);
    }
    write_string(output, setup.name);
    write_string(output, setup.timestamp);
    write_string(output, setup.instrument_name);
    write_string(output, setup.serial_number);
    write_attributes(output, setup.attributes);
}

SurveyObservation read_observation(PayloadReader& reader) {
    SurveyObservation observation;
    observation.id = reader.read_u64();
    observation.setup_id = reader.read_u64();
    observation.target_control_point_id = reader.read_u64();
    observation.observed_position = read_vector3(reader);
    observation.residual_x = reader.read_f64();
    observation.residual_y = reader.read_f64();
    observation.residual_z = reader.read_f64();
    observation.sigma_x = reader.read_f64();
    observation.sigma_y = reader.read_f64();
    observation.sigma_z = reader.read_f64();
    observation.attributes = read_attributes(reader, "survey.observation");
    return observation;
}

void write_observation(std::ostream& output,
                       const SurveyObservation& observation) {
    io::write_u64_le(output, observation.id);
    io::write_u64_le(output, observation.setup_id);
    io::write_u64_le(output, observation.target_control_point_id);
    write_vector3(output, observation.observed_position);
    io::write_f64_le(output, observation.residual_x);
    io::write_f64_le(output, observation.residual_y);
    io::write_f64_le(output, observation.residual_z);
    io::write_f64_le(output, observation.sigma_x);
    io::write_f64_le(output, observation.sigma_y);
    io::write_f64_le(output, observation.sigma_z);
    write_attributes(output, observation.attributes);
}

std::uint64_t control_point_serialized_size(
    const ControlPoint& point) noexcept {
    std::uint64_t total = 64;
    total = add_or_max(
        total,
        padded_string_size(
            static_cast<std::uint64_t>(point.name.size())));
    if (total == std::numeric_limits<std::uint64_t>::max()) {
        return total;
    }
    return add_or_max(total, attributes_serialized_size(point.attributes));
}

std::uint64_t scan_setup_serialized_size(
    const ScanSetup& setup) noexcept {
    std::uint64_t total = 64;
    const std::uint64_t string_sizes[] = {
        padded_string_size(static_cast<std::uint64_t>(setup.name.size())),
        padded_string_size(static_cast<std::uint64_t>(setup.timestamp.size())),
        padded_string_size(
            static_cast<std::uint64_t>(setup.instrument_name.size())),
        padded_string_size(
            static_cast<std::uint64_t>(setup.serial_number.size()))};
    for (const std::uint64_t size : string_sizes) {
        total = add_or_max(total, size);
        if (total == std::numeric_limits<std::uint64_t>::max()) {
            return total;
        }
    }
    return add_or_max(total, attributes_serialized_size(setup.attributes));
}

std::uint64_t observation_serialized_size(
    const SurveyObservation& observation) noexcept {
    return add_or_max(96, attributes_serialized_size(observation.attributes));
}

} // namespace

std::uint32_t control_point_type_value(
    ControlPointType type) noexcept {
    return static_cast<std::uint32_t>(type);
}

bool is_known_control_point_type(std::uint32_t type) noexcept {
    switch (static_cast<ControlPointType>(type)) {
    case ControlPointType::Unknown:
    case ControlPointType::Control:
    case ControlPointType::Check:
    case ControlPointType::Tie:
    case ControlPointType::Temporary:
        return true;
    }
    return false;
}

std::string control_point_type_name(ControlPointType type) {
    switch (type) {
    case ControlPointType::Unknown:
        return "Unknown";
    case ControlPointType::Control:
        return "Control";
    case ControlPointType::Check:
        return "Check";
    case ControlPointType::Tie:
        return "Tie";
    case ControlPointType::Temporary:
        return "Temporary";
    }
    return "Unknown(" + hex_u32(control_point_type_value(type)) + ")";
}

std::uint64_t survey_block_serialized_size(
    const SurveyBlock& survey) noexcept {
    std::uint64_t total = kSurveyBlockHeaderSize;
    for (const ControlPoint& point : survey.network.control_points) {
        total = add_or_max(total, control_point_serialized_size(point));
        if (total == std::numeric_limits<std::uint64_t>::max()) {
            return total;
        }
    }
    for (const ScanSetup& setup : survey.network.scan_setups) {
        total = add_or_max(total, scan_setup_serialized_size(setup));
        if (total == std::numeric_limits<std::uint64_t>::max()) {
            return total;
        }
    }
    for (const SurveyObservation& observation :
         survey.network.observations) {
        total = add_or_max(total, observation_serialized_size(observation));
        if (total == std::numeric_limits<std::uint64_t>::max()) {
            return total;
        }
    }
    return total;
}

SurveyBlock read_survey_block(std::istream& input,
                              std::uint64_t payload_size) {
    if (payload_size != 0 && payload_size < kSurveyBlockHeaderSize) {
        throw io::BinaryIoError("Truncated Survey block payload.");
    }

    PayloadReader reader(input, payload_size);
    std::array<char, 4> magic{};
    reader.read(magic.data(), magic.size());

    SurveyBlock survey;
    survey.version_major = reader.read_u16();
    survey.version_minor = reader.read_u16();
    survey.flags = reader.read_u64();
    const std::uint64_t control_point_count = reader.read_u64();
    const std::uint64_t scan_setup_count = reader.read_u64();
    const std::uint64_t observation_count = reader.read_u64();

    ValidationResult result;
    if (std::memcmp(magic.data(), kSurveyBlockMagic, magic.size()) != 0) {
        result.add(ValidationCode::invalid_survey_magic,
                   "Survey block magic must be \"OPXS\".");
    }
    if (survey.version_major != kSurveyBlockVersionMajor ||
        survey.version_minor > kSurveyBlockVersionMinor) {
        result.add(ValidationCode::unsupported_version,
                   "Supported Survey block version is 1.0.");
    }
    if ((survey.flags & ~kKnownSurveyFlags) != 0) {
        result.add(ValidationCode::unsupported_survey_flags,
                   "Unsupported Survey block flag bits are set.");
    }
    if (control_point_count > kMaxSurveyControlPoints ||
        control_point_count >
            static_cast<std::uint64_t>(
                std::numeric_limits<std::size_t>::max())) {
        result.add(ValidationCode::invalid_survey_payload,
                   "Survey control_point_count exceeds the reader limit.");
    }
    if (scan_setup_count > kMaxSurveyScanSetups ||
        scan_setup_count >
            static_cast<std::uint64_t>(
                std::numeric_limits<std::size_t>::max())) {
        result.add(ValidationCode::invalid_survey_payload,
                   "Survey scan_setup_count exceeds the reader limit.");
    }
    if (observation_count > kMaxSurveyObservations ||
        observation_count >
            static_cast<std::uint64_t>(
                std::numeric_limits<std::size_t>::max())) {
        result.add(ValidationCode::invalid_survey_payload,
                   "Survey observation_count exceeds the reader limit.");
    }
    throw_if_invalid(std::move(result));

    survey.network.control_points.reserve(
        static_cast<std::size_t>(control_point_count));
    for (std::uint64_t i = 0; i < control_point_count; ++i) {
        survey.network.control_points.push_back(read_control_point(reader));
    }

    survey.network.scan_setups.reserve(
        static_cast<std::size_t>(scan_setup_count));
    for (std::uint64_t i = 0; i < scan_setup_count; ++i) {
        survey.network.scan_setups.push_back(read_scan_setup(reader));
    }

    survey.network.observations.reserve(
        static_cast<std::size_t>(observation_count));
    for (std::uint64_t i = 0; i < observation_count; ++i) {
        survey.network.observations.push_back(read_observation(reader));
    }

    result = validate_survey_block(survey);
    if (payload_size != 0 && reader.remaining() != 0) {
        result.add(ValidationCode::invalid_survey_payload,
                   "Survey payload has trailing bytes.");
    }
    throw_if_invalid(std::move(result));

    return survey;
}

void write_survey_block(std::ostream& output, const SurveyBlock& survey) {
    throw_if_invalid(validate_survey_block(survey));

    io::write_bytes(output, kSurveyBlockMagic, sizeof(kSurveyBlockMagic));
    io::write_u16_le(output, survey.version_major);
    io::write_u16_le(output, survey.version_minor);
    io::write_u64_le(output, survey.flags);
    io::write_u64_le(
        output,
        static_cast<std::uint64_t>(survey.network.control_points.size()));
    io::write_u64_le(
        output,
        static_cast<std::uint64_t>(survey.network.scan_setups.size()));
    io::write_u64_le(
        output,
        static_cast<std::uint64_t>(survey.network.observations.size()));

    for (const ControlPoint& point : survey.network.control_points) {
        write_control_point(output, point);
    }
    for (const ScanSetup& setup : survey.network.scan_setups) {
        write_scan_setup(output, setup);
    }
    for (const SurveyObservation& observation :
         survey.network.observations) {
        write_observation(output, observation);
    }
}

SurveyBlock read_survey_block_file(const std::filesystem::path& path,
                                   std::uint64_t payload_offset,
                                   std::uint64_t payload_size) {
    if (payload_offset > static_cast<std::uint64_t>(
                             std::numeric_limits<std::streamoff>::max())) {
        throw io::BinaryIoError("Survey payload offset is too large to seek.");
    }

    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw io::BinaryIoError("Failed to open OPX file for reading.");
    }

    input.seekg(static_cast<std::streamoff>(payload_offset));
    if (!input) {
        throw io::BinaryIoError("Failed to seek to Survey block payload.");
    }

    return read_survey_block(input, payload_size);
}

SurveyBlock read_survey_block_file(const std::filesystem::path& path,
                                   const BlockDescriptor& descriptor) {
    return read_survey_block_file(path, descriptor.payload_offset,
                                  descriptor.payload_size);
}

} // namespace opx
