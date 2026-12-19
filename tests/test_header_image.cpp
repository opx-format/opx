#include <opx/image.hpp>

bool test_image_header() {
    opx::ImageBlock image;
    image.image_type = opx::ImageType::Perspective;
    image.encoding = opx::ImageEncoding::JPEG;
    image.width = 1;
    image.height = 1;

    return opx::image_type_value(image.image_type) == 2 &&
           opx::image_encoding_value(image.encoding) == 1 &&
           image.width == 1 &&
           opx::is_known_image_type(opx::image_type_value(
               opx::ImageType::Ortho));
}
