#include <opx/image.hpp>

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
            throw io::BinaryIoError("Truncated Image block payload.");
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
    output << "0x" << std::hex << std::setw(8) << std::setfill('0') << value;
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
    if (byte_length > kMaxImageStringBytes ||
        byte_length >
            static_cast<std::uint64_t>(
                std::numeric_limits<std::size_t>::max())) {
        throw OpxFormatError(single_error(
            ValidationCode::invalid_image_payload,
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

void write_scale(std::ostream& output, const RationalScale& scale) {
    io::write_i64_le(output, scale.numerator);
    io::write_i64_le(output, scale.denominator);
}

RationalScale read_scale(PayloadReader& reader) {
    RationalScale scale;
    scale.numerator = reader.read_i64();
    scale.denominator = reader.read_i64();
    return scale;
}

void write_vector3(std::ostream& output, const IntVector3& value) {
    io::write_i64_le(output, value.x);
    io::write_i64_le(output, value.y);
    io::write_i64_le(output, value.z);
}

IntVector3 read_vector3(PayloadReader& reader) {
    IntVector3 value;
    value.x = reader.read_i64();
    value.y = reader.read_i64();
    value.z = reader.read_i64();
    return value;
}

ImagePose read_pose(PayloadReader& reader) {
    ImagePose pose;
    pose.position = read_vector3(reader);
    for (double& component : pose.orientation_quaternion) {
        component = reader.read_f64();
    }
    return pose;
}

void write_pose(std::ostream& output, const ImagePose& pose) {
    write_vector3(output, pose.position);
    for (const double component : pose.orientation_quaternion) {
        io::write_f64_le(output, component);
    }
}

PerspectiveCameraIntrinsics read_intrinsics(PayloadReader& reader) {
    PerspectiveCameraIntrinsics intrinsics;
    intrinsics.width = reader.read_u64();
    intrinsics.height = reader.read_u64();
    intrinsics.focal_x = reader.read_f64();
    intrinsics.focal_y = reader.read_f64();
    intrinsics.principal_x = reader.read_f64();
    intrinsics.principal_y = reader.read_f64();
    intrinsics.distortion_model =
        read_string(reader, "image.distortion_model");

    const std::uint64_t parameter_count = reader.read_u64();
    if (parameter_count > kMaxImageDistortionParameters ||
        parameter_count >
            static_cast<std::uint64_t>(
                std::numeric_limits<std::size_t>::max())) {
        throw OpxFormatError(single_error(
            ValidationCode::invalid_image_payload,
            "Image distortion parameter count exceeds the reader limit."));
    }

    intrinsics.distortion_parameters.reserve(
        static_cast<std::size_t>(parameter_count));
    for (std::uint64_t i = 0; i < parameter_count; ++i) {
        intrinsics.distortion_parameters.push_back(reader.read_f64());
    }
    return intrinsics;
}

void write_intrinsics(std::ostream& output,
                      const PerspectiveCameraIntrinsics& intrinsics) {
    io::write_u64_le(output, intrinsics.width);
    io::write_u64_le(output, intrinsics.height);
    io::write_f64_le(output, intrinsics.focal_x);
    io::write_f64_le(output, intrinsics.focal_y);
    io::write_f64_le(output, intrinsics.principal_x);
    io::write_f64_le(output, intrinsics.principal_y);
    write_string(output, intrinsics.distortion_model);
    io::write_u64_le(
        output,
        static_cast<std::uint64_t>(
            intrinsics.distortion_parameters.size()));
    for (const double parameter : intrinsics.distortion_parameters) {
        io::write_f64_le(output, parameter);
    }
}

OrthoGeoreferencing read_georeferencing(PayloadReader& reader) {
    OrthoGeoreferencing georef;
    georef.crs_reference = read_string(reader, "image.georef.crs_reference");
    georef.origin = read_vector3(reader);
    georef.pixel_size_x = read_scale(reader);
    georef.pixel_size_y = read_scale(reader);
    georef.rotation = reader.read_f64();
    return georef;
}

void write_georeferencing(std::ostream& output,
                          const OrthoGeoreferencing& georef) {
    write_string(output, georef.crs_reference);
    write_vector3(output, georef.origin);
    write_scale(output, georef.pixel_size_x);
    write_scale(output, georef.pixel_size_y);
    io::write_f64_le(output, georef.rotation);
}

std::uint64_t add_or_max(std::uint64_t total,
                         std::uint64_t amount) noexcept {
    std::uint64_t next = 0;
    if (!checked_add(total, amount, next)) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return next;
}

std::uint64_t intrinsics_serialized_size(
    const PerspectiveCameraIntrinsics& intrinsics) noexcept {
    std::uint64_t total = 48;
    total = add_or_max(
        total,
        padded_string_size(
            static_cast<std::uint64_t>(intrinsics.distortion_model.size())));
    if (total == std::numeric_limits<std::uint64_t>::max()) {
        return total;
    }

    std::uint64_t parameters_size = 0;
    if (!checked_mul(static_cast<std::uint64_t>(
                         intrinsics.distortion_parameters.size()),
                     8, parameters_size)) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    total = add_or_max(total, 8);
    return add_or_max(total, parameters_size);
}

std::uint64_t georeferencing_serialized_size(
    const OrthoGeoreferencing& georef) noexcept {
    std::uint64_t total = padded_string_size(
        static_cast<std::uint64_t>(georef.crs_reference.size()));
    if (total == std::numeric_limits<std::uint64_t>::max()) {
        return total;
    }
    return add_or_max(total, 64);
}

} // namespace

std::uint32_t image_type_value(ImageType type) noexcept {
    return static_cast<std::uint32_t>(type);
}

bool is_known_image_type(std::uint32_t type) noexcept {
    switch (static_cast<ImageType>(type)) {
    case ImageType::Panorama:
    case ImageType::Perspective:
    case ImageType::Ortho:
        return true;
    }
    return false;
}

std::string image_type_name(ImageType type) {
    switch (type) {
    case ImageType::Panorama:
        return "Panorama";
    case ImageType::Perspective:
        return "Perspective";
    case ImageType::Ortho:
        return "Ortho";
    }
    return "Unknown(" + hex_u32(image_type_value(type)) + ")";
}

std::uint32_t image_encoding_value(ImageEncoding encoding) noexcept {
    return static_cast<std::uint32_t>(encoding);
}

bool is_known_image_encoding(std::uint32_t encoding) noexcept {
    switch (static_cast<ImageEncoding>(encoding)) {
    case ImageEncoding::Unknown:
    case ImageEncoding::JPEG:
    case ImageEncoding::PNG:
    case ImageEncoding::WEBP:
    case ImageEncoding::AVIF:
    case ImageEncoding::TIFF:
        return true;
    }
    return false;
}

std::string image_encoding_name(ImageEncoding encoding) {
    switch (encoding) {
    case ImageEncoding::Unknown:
        return "Unknown";
    case ImageEncoding::JPEG:
        return "JPEG";
    case ImageEncoding::PNG:
        return "PNG";
    case ImageEncoding::WEBP:
        return "WEBP";
    case ImageEncoding::AVIF:
        return "AVIF";
    case ImageEncoding::TIFF:
        return "TIFF";
    }
    return "Unknown(" + hex_u32(image_encoding_value(encoding)) + ")";
}

std::uint64_t image_block_serialized_size(const ImageBlock& image) noexcept {
    std::uint64_t total = kImageHeaderSize;
    std::uint64_t uuid_bytes = 0;
    if (!checked_mul(static_cast<std::uint64_t>(
                         image.linked_point_tile_uuids.size()),
                     16, uuid_bytes)) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    total = add_or_max(total, uuid_bytes);
    if (total == std::numeric_limits<std::uint64_t>::max()) {
        return total;
    }

    if (image.pose) {
        total = add_or_max(total, 56);
    }
    if (image.intrinsics) {
        total = add_or_max(total,
                           intrinsics_serialized_size(*image.intrinsics));
    }
    if (image.georeferencing) {
        total = add_or_max(
            total,
            georeferencing_serialized_size(*image.georeferencing));
    }
    if (total == std::numeric_limits<std::uint64_t>::max()) {
        return total;
    }

    total = add_or_max(total, 8);
    return add_or_max(
        total,
        padded_size(static_cast<std::uint64_t>(image.encoded_image.size())));
}

ImageBlock read_image_block(std::istream& input,
                            std::uint64_t payload_size) {
    if (payload_size != 0 && payload_size < kImageHeaderSize) {
        throw io::BinaryIoError("Truncated Image block payload.");
    }

    PayloadReader reader(input, payload_size);
    std::array<char, 4> magic{};
    reader.read(magic.data(), magic.size());

    ImageBlock image;
    image.version_major = reader.read_u16();
    image.version_minor = reader.read_u16();
    image.flags = reader.read_u64();
    const std::uint32_t image_type = reader.read_u32();
    const std::uint32_t encoding = reader.read_u32();
    image.width = reader.read_u64();
    image.height = reader.read_u64();
    const std::uint8_t pose_present = reader.read_u8();
    const std::uint8_t intrinsics_present = reader.read_u8();
    const std::uint8_t georef_present = reader.read_u8();
    std::array<char, 5> reserved{};
    reader.read(reserved.data(), reserved.size());
    const std::uint64_t linked_tile_count = reader.read_u64();

    ValidationResult result;
    if (std::memcmp(magic.data(), kImageBlockMagic, magic.size()) != 0) {
        result.add(ValidationCode::invalid_image_magic,
                   "Image block magic must be \"OPXG\".");
    }
    if (image.version_major != kImageBlockVersionMajor ||
        image.version_minor > kImageBlockVersionMinor) {
        result.add(ValidationCode::unsupported_version,
                   "Supported Image block version is 1.0.");
    }
    if ((image.flags & ~kKnownImageFlags) != 0) {
        result.add(ValidationCode::unsupported_image_flags,
                   "Unsupported Image block flag bits are set.");
    }
    if (!is_known_image_type(image_type)) {
        result.add(ValidationCode::invalid_image_payload,
                   "Image type " + hex_u32(image_type) + " is unsupported.");
    }
    if (!is_known_image_encoding(encoding)) {
        result.add(ValidationCode::invalid_image_payload,
                   "Image encoding " + hex_u32(encoding) +
                       " is unsupported.");
    }
    if (pose_present > 1U || intrinsics_present > 1U ||
        georef_present > 1U) {
        result.add(ValidationCode::invalid_image_payload,
                   "Image presence flags must be 0 or 1.");
    }
    if (!std::all_of(reserved.begin(), reserved.end(),
                     [](char value) { return value == '\0'; })) {
        result.add(ValidationCode::nonzero_reserved_bytes,
                   "Image header reserved bytes must be zero.");
    }
    if (linked_tile_count > kMaxImageLinkedTiles ||
        linked_tile_count >
            static_cast<std::uint64_t>(
                std::numeric_limits<std::size_t>::max())) {
        result.add(ValidationCode::invalid_image_payload,
                   "Image linked_tile_count exceeds the reader limit.");
    }
    throw_if_invalid(std::move(result));

    image.image_type = static_cast<ImageType>(image_type);
    image.encoding = static_cast<ImageEncoding>(encoding);
    image.linked_point_tile_uuids.reserve(
        static_cast<std::size_t>(linked_tile_count));
    for (std::uint64_t i = 0; i < linked_tile_count; ++i) {
        std::array<std::uint8_t, 16> uuid{};
        reader.read(uuid.data(), uuid.size());
        image.linked_point_tile_uuids.push_back(uuid);
    }

    if (pose_present != 0) {
        image.pose = read_pose(reader);
    }
    if (intrinsics_present != 0) {
        image.intrinsics = read_intrinsics(reader);
    }
    if (georef_present != 0) {
        image.georeferencing = read_georeferencing(reader);
    }

    const std::uint64_t image_byte_length = reader.read_u64();
    if (image_byte_length > kMaxEncodedImageBytes ||
        image_byte_length >
            static_cast<std::uint64_t>(
                std::numeric_limits<std::size_t>::max())) {
        throw OpxFormatError(single_error(
            ValidationCode::invalid_image_payload,
            "Encoded image byte length exceeds the reader limit."));
    }

    image.encoded_image.resize(static_cast<std::size_t>(image_byte_length));
    if (!image.encoded_image.empty()) {
        reader.read(image.encoded_image.data(), image.encoded_image.size());
    }
    read_zero_padding(reader, padded_size(image_byte_length) - image_byte_length,
                      "image.encoded_image");

    result = validate_image_block(image);
    if (payload_size != 0 && reader.remaining() != 0) {
        result.add(ValidationCode::invalid_image_payload,
                   "Image payload has trailing bytes.");
    }
    throw_if_invalid(std::move(result));

    return image;
}

void write_image_block(std::ostream& output, const ImageBlock& image) {
    throw_if_invalid(validate_image_block(image));

    io::write_bytes(output, kImageBlockMagic, sizeof(kImageBlockMagic));
    io::write_u16_le(output, image.version_major);
    io::write_u16_le(output, image.version_minor);
    io::write_u64_le(output, image.flags);
    io::write_u32_le(output, image_type_value(image.image_type));
    io::write_u32_le(output, image_encoding_value(image.encoding));
    io::write_u64_le(output, image.width);
    io::write_u64_le(output, image.height);

    const std::uint8_t pose_present = image.pose ? 1U : 0U;
    const std::uint8_t intrinsics_present = image.intrinsics ? 1U : 0U;
    const std::uint8_t georef_present = image.georeferencing ? 1U : 0U;
    io::write_bytes(output, &pose_present, sizeof(pose_present));
    io::write_bytes(output, &intrinsics_present, sizeof(intrinsics_present));
    io::write_bytes(output, &georef_present, sizeof(georef_present));

    const std::array<char, 5> reserved{};
    io::write_bytes(output, reserved.data(), reserved.size());
    io::write_u64_le(
        output,
        static_cast<std::uint64_t>(
            image.linked_point_tile_uuids.size()));

    for (const std::array<std::uint8_t, 16>& uuid :
         image.linked_point_tile_uuids) {
        io::write_bytes(output, uuid.data(), uuid.size());
    }
    if (image.pose) {
        write_pose(output, *image.pose);
    }
    if (image.intrinsics) {
        write_intrinsics(output, *image.intrinsics);
    }
    if (image.georeferencing) {
        write_georeferencing(output, *image.georeferencing);
    }

    io::write_u64_le(output,
                     static_cast<std::uint64_t>(image.encoded_image.size()));
    if (!image.encoded_image.empty()) {
        io::write_bytes(output,
                        image.encoded_image.data(),
                        image.encoded_image.size());
    }
    write_zero_padding(
        output,
        padded_size(static_cast<std::uint64_t>(image.encoded_image.size())) -
            static_cast<std::uint64_t>(image.encoded_image.size()));
}

ImageBlock read_image_block_file(const std::filesystem::path& path,
                                 std::uint64_t payload_offset,
                                 std::uint64_t payload_size) {
    if (payload_offset > static_cast<std::uint64_t>(
                             std::numeric_limits<std::streamoff>::max())) {
        throw io::BinaryIoError("Image payload offset is too large to seek.");
    }

    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw io::BinaryIoError("Failed to open OPX file for reading.");
    }

    input.seekg(static_cast<std::streamoff>(payload_offset));
    if (!input) {
        throw io::BinaryIoError("Failed to seek to Image block payload.");
    }

    return read_image_block(input, payload_size);
}

ImageBlock read_image_block_file(const std::filesystem::path& path,
                                 const BlockDescriptor& descriptor) {
    return read_image_block_file(path, descriptor.payload_offset,
                                 descriptor.payload_size);
}

} // namespace opx
