#include <opx/compression.hpp>

#include <cstdint>
#include <exception>
#include <iostream>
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

bool throws_compression_error(auto&& callable) {
    try {
        callable();
    } catch (const opx::CompressionError&) {
        return true;
    }
    return false;
}

void test_none_roundtrip(TestContext& context) {
    const std::vector<std::uint8_t> input{1, 2, 3, 4, 5};
    const std::vector<std::uint8_t> compressed =
        opx::compress_bytes(opx::CompressionCodec::None, input);
    context.expect(compressed == input, "None codec leaves bytes unchanged");
    context.expect(opx::decompress_bytes(opx::CompressionCodec::None,
                                         compressed,
                                         input.size()) == input,
                   "None codec round-trips");
}

void test_rle_roundtrip(TestContext& context) {
    const std::vector<std::uint8_t> input{7, 7, 7, 2, 2, 9};
    const std::vector<std::uint8_t> compressed =
        opx::compress_bytes(opx::CompressionCodec::RleUInt8, input);
    context.expect(compressed == std::vector<std::uint8_t>({3, 7, 2, 2, 1, 9}),
                   "RleUInt8 emits count/value pairs");
    context.expect(opx::decompress_bytes(opx::CompressionCodec::RleUInt8,
                                         compressed,
                                         input.size()) == input,
                   "RleUInt8 round-trips");
}

void test_rle_split_runs(TestContext& context) {
    std::vector<std::uint8_t> input(300, 42);
    const std::vector<std::uint8_t> compressed =
        opx::compress_bytes(opx::CompressionCodec::RleUInt8, input);
    context.expect(compressed.size() == 4,
                   "RleUInt8 splits runs longer than 255");
    context.expect(compressed[0] == 255 && compressed[2] == 45,
                   "RleUInt8 run counts split correctly");
    context.expect(opx::decompress_bytes(opx::CompressionCodec::RleUInt8,
                                         compressed,
                                         input.size()) == input,
                   "split RLE stream round-trips");
}

void test_malformed_rle_fails(TestContext& context) {
    context.expect(throws_compression_error([] {
                       (void)opx::decompress_bytes(
                           opx::CompressionCodec::RleUInt8,
                           std::vector<std::uint8_t>{1, 2, 3},
                           2);
                   }),
                   "odd-length RLE payload fails");
    context.expect(throws_compression_error([] {
                       (void)opx::decompress_bytes(
                           opx::CompressionCodec::RleUInt8,
                           std::vector<std::uint8_t>{0, 2},
                           0);
                   }),
                   "zero-length RLE run fails");
}

void test_unsupported_codec_fails(TestContext& context) {
    if (opx::zstd_support_built()) {
        context.expect(opx::is_codec_supported(opx::CompressionCodec::Zstd),
                       "Zstd codec is supported when built in");
    } else {
        context.expect(!opx::is_codec_supported(opx::CompressionCodec::Zstd),
                       "Zstd codec is unsupported when not built in");
        context.expect(throws_compression_error([] {
                           (void)opx::compress_bytes(
                               opx::CompressionCodec::Zstd,
                               std::vector<std::uint8_t>{1});
                       }),
                       "Zstd compression fails clearly when disabled");
        context.expect(throws_compression_error([] {
                           (void)opx::decompress_bytes(
                               opx::CompressionCodec::Zstd,
                               std::vector<std::uint8_t>{1, 2, 3},
                               1);
                       }),
                       "Zstd decompression fails clearly when disabled");
    }
}

void test_zstd_roundtrip_when_available(TestContext& context) {
    if (!opx::zstd_support_built()) {
        return;
    }

    std::vector<std::uint8_t> input;
    for (int repeat = 0; repeat < 64; ++repeat) {
        input.insert(input.end(), {1, 2, 3, 4, 5, 5, 5, 5});
    }

    const std::vector<std::uint8_t> compressed =
        opx::compress_bytes(opx::CompressionCodec::Zstd, input);
    context.expect(!compressed.empty(), "Zstd emits a payload");
    context.expect(opx::decompress_bytes(opx::CompressionCodec::Zstd,
                                         compressed,
                                         input.size()) == input,
                   "Zstd round-trips");
    context.expect(throws_compression_error([&compressed, &input] {
                       (void)opx::decompress_bytes(
                           opx::CompressionCodec::Zstd,
                           compressed,
                           input.size() + 1U);
                   }),
                   "Zstd wrong expected size fails");
}

} // namespace

int main() {
    TestContext context;

    try {
        test_none_roundtrip(context);
        test_rle_roundtrip(context);
        test_rle_split_runs(context);
        test_malformed_rle_fails(context);
        test_unsupported_codec_fails(context);
        test_zstd_roundtrip_when_available(context);
    } catch (const std::exception& error) {
        std::cerr << "Unhandled exception: " << error.what() << '\n';
        return 1;
    }

    if (context.failures != 0) {
        std::cerr << context.failures << " test failure(s)\n";
        return 1;
    }

    std::cout << "All compression tests passed\n";
    return 0;
}
