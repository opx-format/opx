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

std::string serialize_image(const opx::ImageBlock& image) {
    std::ostringstream output(std::ios::out | std::ios::binary);
    opx::write_image_block(output, image);
    return output.str();
}

opx::ImageBlock deserialize_image(const std::string& bytes) {
    std::istringstream input(bytes, std::ios::in | std::ios::binary);
    return opx::read_image_block(input,
                                 static_cast<std::uint64_t>(bytes.size()));
}

opx::ImagePose make_pose() {
    opx::ImagePose pose;
    pose.position = opx::IntVector3{100, 200, 300};
    pose.orientation_quaternion = {0.0, 0.0, 0.0, 1.0};
    return pose;
}

opx::PerspectiveCameraIntrinsics make_intrinsics(std::uint64_t width,
                                                 std::uint64_t height) {
    opx::PerspectiveCameraIntrinsics intrinsics;
    intrinsics.width = width;
    intrinsics.height = height;
    intrinsics.focal_x = 800.0;
    intrinsics.focal_y = 801.0;
    intrinsics.principal_x = 320.0;
    intrinsics.principal_y = 240.0;
    intrinsics.distortion_model = "brown-conrady";
    intrinsics.distortion_parameters = {0.1, -0.01, 0.001};
    return intrinsics;
}

opx::OrthoGeoreferencing make_georeferencing() {
    opx::OrthoGeoreferencing georef;
    georef.crs_reference = "EPSG:32633";
    georef.origin = opx::IntVector3{500000000000LL, 5700000000000LL, 0};
    georef.pixel_size_x = opx::RationalScale{1, 1000};
    georef.pixel_size_y = opx::RationalScale{1, 1000};
    georef.rotation = 0.0;
    return georef;
}

opx::ImageBlock make_perspective_image() {
    opx::ImageBlock image;
    image.image_type = opx::ImageType::Perspective;
    image.encoding = opx::ImageEncoding::JPEG;
    image.width = 640;
    image.height = 480;
    image.pose = make_pose();
    image.intrinsics = make_intrinsics(image.width, image.height);
    image.encoded_image = {0xffU, 0xd8U, 0xffU, 0xd9U};
    return image;
}

opx::ImageBlock make_panorama_image() {
    opx::ImageBlock image;
    image.image_type = opx::ImageType::Panorama;
    image.encoding = opx::ImageEncoding::WEBP;
    image.width = 4096;
    image.height = 2048;
    image.pose = make_pose();
    image.encoded_image = {0x52U, 0x49U, 0x46U, 0x46U, 0x00U};
    return image;
}

opx::ImageBlock make_ortho_image() {
    opx::ImageBlock image;
    image.image_type = opx::ImageType::Ortho;
    image.encoding = opx::ImageEncoding::TIFF;
    image.width = 256;
    image.height = 128;
    image.georeferencing = make_georeferencing();
    image.encoded_image = {0x49U, 0x49U, 0x2aU, 0x00U};
    return image;
}

opx::CrsBlock make_test_crs() {
    opx::CrsBlock crs;
    crs.local_engineering_crs_name = "OPX image test CRS";
    crs.coordinate_model.unit_name = "integer_unit";
    crs.coordinate_model.scale_x = opx::RationalScale{1, 1};
    crs.coordinate_model.scale_y = opx::RationalScale{1, 1};
    crs.coordinate_model.scale_z = opx::RationalScale{1, 1};
    return crs;
}

opx::MetadataBlock make_metadata() {
    opx::MetadataBlock metadata;
    metadata.set_string("format.name", "OPX");
    metadata.set_string("test.name", "image");
    return metadata;
}

void assign_uuid(opx::BlockDescriptor& descriptor,
                 std::uint8_t prefix) noexcept {
    for (std::size_t i = 0; i < sizeof(descriptor.uuid); ++i) {
        descriptor.uuid[i] = static_cast<std::uint8_t>(prefix + i);
    }
}

void write_dataset_with_image(const std::filesystem::path& path) {
    std::filesystem::remove(path);

    const opx::CrsBlock crs = make_test_crs();
    const opx::MetadataBlock metadata = make_metadata();
    const opx::ImageBlock image = make_perspective_image();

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
    const std::uint64_t image_payload_offset =
        align_up_to_8(metadata_payload_offset + metadata_payload_size);
    const std::uint64_t image_payload_size =
        opx::image_block_serialized_size(image);
    const std::uint64_t file_size =
        align_up_to_8(image_payload_offset + image_payload_size);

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

    opx::BlockDescriptor image_descriptor = opx::make_block_descriptor(
        opx::BlockType::Image,
        image_payload_offset,
        image_payload_size);
    assign_uuid(image_descriptor, 0xC0U);
    directory.descriptors.push_back(image_descriptor);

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
                          image_payload_offset);
    opx::write_image_block(output, image);
    write_zero_padding_to(output,
                          image_payload_offset + image_payload_size,
                          file_size);
}

void test_perspective_image_roundtrip(TestContext& context) {
    const opx::ImageBlock decoded =
        deserialize_image(serialize_image(make_perspective_image()));
    context.expect(decoded.image_type == opx::ImageType::Perspective,
                   "perspective image type round-trips");
    context.expect(decoded.intrinsics.has_value(),
                   "perspective intrinsics round-trip");
    context.expect(decoded.intrinsics &&
                       decoded.intrinsics->distortion_parameters.size() == 3,
                   "perspective distortion parameters round-trip");
}

void test_panorama_image_roundtrip(TestContext& context) {
    const opx::ImageBlock decoded =
        deserialize_image(serialize_image(make_panorama_image()));
    context.expect(decoded.image_type == opx::ImageType::Panorama,
                   "panorama image type round-trips");
    context.expect(decoded.pose.has_value(), "panorama pose round-trips");
    context.expect(decoded.encoding == opx::ImageEncoding::WEBP,
                   "panorama encoding round-trips");
}

void test_ortho_image_roundtrip(TestContext& context) {
    const opx::ImageBlock decoded =
        deserialize_image(serialize_image(make_ortho_image()));
    context.expect(decoded.image_type == opx::ImageType::Ortho,
                   "ortho image type round-trips");
    context.expect(decoded.georeferencing.has_value(),
                   "ortho georeferencing round-trips");
    context.expect(decoded.georeferencing &&
                       decoded.georeferencing->crs_reference == "EPSG:32633",
                   "ortho CRS reference round-trips");
}

void test_image_with_linked_point_tile_uuid(TestContext& context) {
    opx::BlockDescriptor point_tile_descriptor = opx::make_block_descriptor(
        opx::BlockType::PointTile, 1024, 128);
    assign_uuid(point_tile_descriptor, 0xD0U);

    opx::RootDirectory directory;
    directory.descriptors.push_back(point_tile_descriptor);

    opx::ImageBlock image = make_perspective_image();
    std::array<std::uint8_t, 16> uuid{};
    std::copy(std::begin(point_tile_descriptor.uuid),
              std::end(point_tile_descriptor.uuid),
              uuid.begin());
    image.linked_point_tile_uuids.push_back(uuid);

    context.expect(opx::validate_image_block(image, &directory).ok(),
                   "image validates with linked PointTile UUID");
}

void test_invalid_zero_dimensions(TestContext& context) {
    opx::ImageBlock image = make_perspective_image();
    image.width = 0;
    context.expect(!opx::validate_image_block(image).ok(),
                   "zero image width fails validation");
}

void test_truncated_image_payload(TestContext& context) {
    std::string bytes = serialize_image(make_perspective_image());
    bytes.pop_back();

    bool threw = false;
    try {
        (void)deserialize_image(bytes);
    } catch (const std::exception&) {
        threw = true;
    }
    context.expect(threw, "truncated image payload fails to read");
}

void test_unsupported_flags(TestContext& context) {
    opx::ImageBlock image = make_perspective_image();
    image.flags = 1;
    context.expect(!opx::validate_image_block(image).ok(),
                   "unsupported image flags fail validation");
}

void test_perspective_without_intrinsics(TestContext& context) {
    opx::ImageBlock image = make_perspective_image();
    image.intrinsics.reset();
    context.expect(!opx::validate_image_block(image).ok(),
                   "perspective image without intrinsics fails validation");
}

void test_ortho_without_georef(TestContext& context) {
    opx::ImageBlock image = make_ortho_image();
    image.georeferencing.reset();
    context.expect(!opx::validate_image_block(image).ok(),
                   "ortho image without georef fails validation");
}

void test_dataset_reads_images(TestContext& context) {
    const std::filesystem::path path = test_path("opx-image-dataset.opx");
    write_dataset_with_image(path);

    const opx::Dataset dataset = opx::open_dataset(path);
    const std::vector<opx::ImageBlock> images = dataset.images();
    context.expect(images.size() == 1, "Dataset reads Image blocks");
    context.expect(!images.empty() &&
                       images.front().image_type ==
                           opx::ImageType::Perspective,
                   "Dataset exposes Image block contents");

    std::filesystem::remove(path);
}

} // namespace

int main() {
    TestContext context;

    try {
        test_perspective_image_roundtrip(context);
        test_panorama_image_roundtrip(context);
        test_ortho_image_roundtrip(context);
        test_image_with_linked_point_tile_uuid(context);
        test_invalid_zero_dimensions(context);
        test_truncated_image_payload(context);
        test_unsupported_flags(context);
        test_perspective_without_intrinsics(context);
        test_ortho_without_georef(context);
        test_dataset_reads_images(context);
    } catch (const std::exception& error) {
        std::cerr << "Unhandled exception: " << error.what() << '\n';
        return 1;
    }

    if (context.failures != 0) {
        std::cerr << context.failures << " test failure(s)\n";
        return 1;
    }

    std::cout << "All Image tests passed\n";
    return 0;
}
