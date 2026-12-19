#pragma once

#include <opx/block_directory.hpp>
#include <opx/coordinate_model.hpp>

#include <array>
#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <optional>
#include <string>
#include <vector>

namespace opx {

inline constexpr char kImageBlockMagic[4] = {'O', 'P', 'X', 'G'};
inline constexpr std::uint16_t kImageBlockVersionMajor = 1;
inline constexpr std::uint16_t kImageBlockVersionMinor = 0;
inline constexpr std::uint64_t kKnownImageFlags = 0;
inline constexpr std::uint64_t kImageHeaderSize = 56;
inline constexpr std::uint64_t kMaxImageStringBytes =
    16ULL * 1024ULL * 1024ULL;
inline constexpr std::uint64_t kMaxImageLinkedTiles = 1'000'000;
inline constexpr std::uint64_t kMaxImageDistortionParameters = 4096;
inline constexpr std::uint64_t kMaxEncodedImageBytes =
    4ULL * 1024ULL * 1024ULL;

enum class ImageType : std::uint32_t {
    Panorama = 1,
    Perspective = 2,
    Ortho = 3
};

enum class ImageEncoding : std::uint32_t {
    Unknown = 0,
    JPEG = 1,
    PNG = 2,
    WEBP = 3,
    AVIF = 4,
    TIFF = 5
};

struct ImagePose {
    IntVector3 position;
    std::array<double, 4> orientation_quaternion{0.0, 0.0, 0.0, 1.0};
};

struct PerspectiveCameraIntrinsics {
    std::uint64_t width = 0;
    std::uint64_t height = 0;
    double focal_x = 0.0;
    double focal_y = 0.0;
    double principal_x = 0.0;
    double principal_y = 0.0;
    std::string distortion_model;
    std::vector<double> distortion_parameters;
};

struct OrthoGeoreferencing {
    std::string crs_reference;
    IntVector3 origin;
    RationalScale pixel_size_x;
    RationalScale pixel_size_y;
    double rotation = 0.0;
};

struct ImageBlock {
    std::uint16_t version_major = kImageBlockVersionMajor;
    std::uint16_t version_minor = kImageBlockVersionMinor;
    std::uint64_t flags = 0;
    ImageType image_type = ImageType::Perspective;
    ImageEncoding encoding = ImageEncoding::Unknown;
    std::uint64_t width = 0;
    std::uint64_t height = 0;
    std::optional<ImagePose> pose;
    std::optional<PerspectiveCameraIntrinsics> intrinsics;
    std::optional<OrthoGeoreferencing> georeferencing;
    std::vector<std::array<std::uint8_t, 16>> linked_point_tile_uuids;
    std::vector<std::uint8_t> encoded_image;
};

std::uint32_t image_type_value(ImageType type) noexcept;
bool is_known_image_type(std::uint32_t type) noexcept;
std::string image_type_name(ImageType type);

std::uint32_t image_encoding_value(ImageEncoding encoding) noexcept;
bool is_known_image_encoding(std::uint32_t encoding) noexcept;
std::string image_encoding_name(ImageEncoding encoding);

std::uint64_t image_block_serialized_size(
    const ImageBlock& image) noexcept;

ImageBlock read_image_block(std::istream& input,
                            std::uint64_t payload_size = 0);
void write_image_block(std::ostream& output, const ImageBlock& image);

ImageBlock read_image_block_file(const std::filesystem::path& path,
                                 std::uint64_t payload_offset,
                                 std::uint64_t payload_size);
ImageBlock read_image_block_file(const std::filesystem::path& path,
                                 const BlockDescriptor& descriptor);

} // namespace opx
