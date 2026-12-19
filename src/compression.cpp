#include <opx/compression.hpp>

#include <iomanip>
#include <limits>
#include <sstream>

#if OPX_ENABLE_ZSTD
#include <zstd.h>
#endif

namespace opx {

CompressionError::CompressionError(const std::string& message)
    : std::runtime_error(message) {}

std::uint32_t compression_codec_value(CompressionCodec codec) noexcept {
    return static_cast<std::uint32_t>(codec);
}

bool is_known_compression_codec(std::uint32_t codec) noexcept {
    switch (static_cast<CompressionCodec>(codec)) {
    case CompressionCodec::None:
    case CompressionCodec::RleUInt8:
    case CompressionCodec::Zstd:
        return true;
    }
    return false;
}

bool is_codec_supported(CompressionCodec codec) noexcept {
    switch (codec) {
    case CompressionCodec::None:
    case CompressionCodec::RleUInt8:
        return true;
    case CompressionCodec::Zstd:
        return zstd_support_built();
    }
    return false;
}

bool zstd_support_built() noexcept {
#if OPX_ENABLE_ZSTD
    return true;
#else
    return false;
#endif
}

namespace {

std::string hex_codec(std::uint32_t codec) {
    std::ostringstream output;
    output << "0x" << std::hex << std::setw(8) << std::setfill('0') << codec;
    return output.str();
}

void throw_if_unsupported(CompressionCodec codec) {
    if (!is_codec_supported(codec)) {
        if (codec == CompressionCodec::Zstd && !zstd_support_built()) {
            throw CompressionError(
                "Zstd compression codec is not supported because this OPX "
                "build was not built with ZSTD support.");
        }
        throw CompressionError("Unsupported compression codec: " +
                               codec_name(codec) + ".");
    }
}

} // namespace

std::string codec_name(CompressionCodec codec) {
    switch (codec) {
    case CompressionCodec::None:
        return "None";
    case CompressionCodec::RleUInt8:
        return "RleUInt8";
    case CompressionCodec::Zstd:
        return "Zstd";
    }
    return "Unknown(" + hex_codec(compression_codec_value(codec)) + ")";
}

std::vector<std::uint8_t> compress_bytes(
    CompressionCodec codec,
    const std::vector<std::uint8_t>& input) {
    throw_if_unsupported(codec);

    if (codec == CompressionCodec::None || input.empty()) {
        return input;
    }

    if (codec == CompressionCodec::Zstd) {
#if OPX_ENABLE_ZSTD
        const std::size_t bound = ZSTD_compressBound(input.size());
        std::vector<std::uint8_t> output(bound);
        const std::size_t compressed_size =
            ZSTD_compress(output.data(), output.size(), input.data(),
                          input.size(), 3);
        if (ZSTD_isError(compressed_size)) {
            throw CompressionError(
                std::string("Zstd compression failed: ") +
                ZSTD_getErrorName(compressed_size) + ".");
        }
        output.resize(compressed_size);
        return output;
#else
        throw CompressionError(
            "Zstd compression requested but this OPX build was not built "
            "with ZSTD support.");
#endif
    }

    std::vector<std::uint8_t> output;
    output.reserve(input.size());
    std::uint8_t run_value = input.front();
    std::uint8_t run_count = 0;
    for (const std::uint8_t value : input) {
        if (value == run_value && run_count < 255U) {
            ++run_count;
            continue;
        }

        output.push_back(run_count);
        output.push_back(run_value);
        run_value = value;
        run_count = 1;
    }

    output.push_back(run_count);
    output.push_back(run_value);
    return output;
}

std::vector<std::uint8_t> decompress_bytes(
    CompressionCodec codec,
    const std::vector<std::uint8_t>& compressed,
    std::uint64_t expected_uncompressed_size) {
    throw_if_unsupported(codec);
    if (expected_uncompressed_size >
        static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max())) {
        throw CompressionError(
            "Expected uncompressed size is too large for this platform.");
    }

    if (codec == CompressionCodec::None) {
        if (compressed.size() !=
            static_cast<std::size_t>(expected_uncompressed_size)) {
            throw CompressionError(
                "None-compressed payload size does not match expected "
                "uncompressed size.");
        }
        return compressed;
    }

    if (codec == CompressionCodec::Zstd) {
#if OPX_ENABLE_ZSTD
        if (expected_uncompressed_size == 0) {
            if (!compressed.empty()) {
                throw CompressionError(
                    "Zstd payload is non-empty but expected size is zero.");
            }
            return {};
        }
        if (compressed.empty()) {
            throw CompressionError(
                "Zstd payload is empty but expected non-empty output.");
        }

        std::vector<std::uint8_t> output(
            static_cast<std::size_t>(expected_uncompressed_size));
        const std::size_t decompressed_size =
            ZSTD_decompress(output.data(), output.size(), compressed.data(),
                            compressed.size());
        if (ZSTD_isError(decompressed_size)) {
            throw CompressionError(
                std::string("Zstd decompression failed: ") +
                ZSTD_getErrorName(decompressed_size) + ".");
        }
        if (decompressed_size !=
            static_cast<std::size_t>(expected_uncompressed_size)) {
            throw CompressionError(
                "Zstd payload decompressed to an unexpected size.");
        }
        return output;
#else
        throw CompressionError(
            "Zstd decompression requested but this OPX build was not built "
            "with ZSTD support.");
#endif
    }

    if ((compressed.size() % 2U) != 0U) {
        throw CompressionError("Malformed RleUInt8 payload has odd length.");
    }

    std::vector<std::uint8_t> output;
    output.reserve(static_cast<std::size_t>(expected_uncompressed_size));
    for (std::size_t i = 0; i < compressed.size(); i += 2U) {
        const std::uint8_t count = compressed[i];
        const std::uint8_t value = compressed[i + 1U];
        if (count == 0U) {
            throw CompressionError(
                "Malformed RleUInt8 payload contains a zero-length run.");
        }
        const std::size_t expected_size =
            static_cast<std::size_t>(expected_uncompressed_size);
        if (output.size() > expected_size ||
            static_cast<std::size_t>(count) > expected_size - output.size()) {
            throw CompressionError(
                "RleUInt8 payload expands beyond the expected size.");
        }
        output.insert(output.end(), count, value);
    }

    if (output.size() !=
        static_cast<std::size_t>(expected_uncompressed_size)) {
        throw CompressionError(
            "RleUInt8 payload did not expand to the expected size.");
    }
    return output;
}

void validate_compression_descriptor(
    const CompressionDescriptor& descriptor,
    std::uint64_t actual_compressed_size,
    std::uint64_t expected_uncompressed_size) {
    if (descriptor.flags != 0) {
        throw CompressionError("Compression descriptor flags must be zero.");
    }
    if (!is_codec_supported(descriptor.codec)) {
        throw CompressionError("Unsupported compression codec: " +
                               codec_name(descriptor.codec) + ".");
    }
    if (descriptor.compressed_size != actual_compressed_size) {
        throw CompressionError(
            "Compression descriptor compressed_size does not match payload.");
    }
    if (descriptor.uncompressed_size != expected_uncompressed_size) {
        throw CompressionError(
            "Compression descriptor uncompressed_size does not match stream.");
    }
}

} // namespace opx
