#pragma once

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace opx {

enum class CompressionCodec : std::uint32_t {
    None = 0,
    RleUInt8 = 1,
    Zstd = 2
};

class CompressionError final : public std::runtime_error {
public:
    explicit CompressionError(const std::string& message);
};

struct CompressionDescriptor {
    CompressionCodec codec = CompressionCodec::None;
    std::uint64_t uncompressed_size = 0;
    std::uint64_t compressed_size = 0;
    std::uint64_t flags = 0;
};

inline constexpr std::uint64_t kKnownCompressionDescriptorFlags = 0;
inline constexpr std::uint64_t kCompressionDescriptorSerializedSize = 32;

std::uint32_t compression_codec_value(CompressionCodec codec) noexcept;
bool is_known_compression_codec(std::uint32_t codec) noexcept;
bool is_codec_supported(CompressionCodec codec) noexcept;
bool zstd_support_built() noexcept;
std::string codec_name(CompressionCodec codec);

std::vector<std::uint8_t> compress_bytes(
    CompressionCodec codec,
    const std::vector<std::uint8_t>& input);

std::vector<std::uint8_t> decompress_bytes(
    CompressionCodec codec,
    const std::vector<std::uint8_t>& compressed,
    std::uint64_t expected_uncompressed_size);

void validate_compression_descriptor(
    const CompressionDescriptor& descriptor,
    std::uint64_t actual_compressed_size,
    std::uint64_t expected_uncompressed_size);

} // namespace opx
