#include <opx/compression.hpp>

bool test_compression_header() {
    opx::CompressionDescriptor descriptor;
    descriptor.codec = opx::CompressionCodec::None;
    return opx::is_codec_supported(descriptor.codec);
}
