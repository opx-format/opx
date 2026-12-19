#include <opx/binary_io.hpp>

#include <array>
#include <bit>
#include <limits>
#include <istream>
#include <ostream>

namespace opx::io {

BinaryIoError::BinaryIoError(const std::string& message)
    : std::runtime_error(message) {}

void read_bytes(std::istream& input, void* data, std::size_t size) {
    if (size > static_cast<std::size_t>(
                   std::numeric_limits<std::streamsize>::max())) {
        throw BinaryIoError("Requested OPX read is too large.");
    }

    input.read(static_cast<char*>(data), static_cast<std::streamsize>(size));
    if (!input) {
        throw BinaryIoError("Unexpected end of file while reading OPX data.");
    }
}

void write_bytes(std::ostream& output, const void* data, std::size_t size) {
    if (size > static_cast<std::size_t>(
                   std::numeric_limits<std::streamsize>::max())) {
        throw BinaryIoError("Requested OPX write is too large.");
    }

    output.write(static_cast<const char*>(data),
                 static_cast<std::streamsize>(size));
    if (!output) {
        throw BinaryIoError("Failed to write OPX data.");
    }
}

std::uint16_t read_u16_le(std::istream& input) {
    std::array<std::uint8_t, 2> bytes{};
    read_bytes(input, bytes.data(), bytes.size());
    return static_cast<std::uint16_t>(bytes[0]) |
           (static_cast<std::uint16_t>(bytes[1]) << 8U);
}

std::uint32_t read_u32_le(std::istream& input) {
    std::array<std::uint8_t, 4> bytes{};
    read_bytes(input, bytes.data(), bytes.size());
    return static_cast<std::uint32_t>(bytes[0]) |
           (static_cast<std::uint32_t>(bytes[1]) << 8U) |
           (static_cast<std::uint32_t>(bytes[2]) << 16U) |
           (static_cast<std::uint32_t>(bytes[3]) << 24U);
}

std::uint64_t read_u64_le(std::istream& input) {
    std::array<std::uint8_t, 8> bytes{};
    read_bytes(input, bytes.data(), bytes.size());

    std::uint64_t value = 0;
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        value |= static_cast<std::uint64_t>(bytes[i]) << (i * 8U);
    }
    return value;
}

std::int64_t read_i64_le(std::istream& input) {
    return std::bit_cast<std::int64_t>(read_u64_le(input));
}

float read_f32_le(std::istream& input) {
    return std::bit_cast<float>(read_u32_le(input));
}

double read_f64_le(std::istream& input) {
    return std::bit_cast<double>(read_u64_le(input));
}

void write_u16_le(std::ostream& output, std::uint16_t value) {
    const std::array<std::uint8_t, 2> bytes{
        static_cast<std::uint8_t>(value & 0xffU),
        static_cast<std::uint8_t>((value >> 8U) & 0xffU)};
    write_bytes(output, bytes.data(), bytes.size());
}

void write_u32_le(std::ostream& output, std::uint32_t value) {
    const std::array<std::uint8_t, 4> bytes{
        static_cast<std::uint8_t>(value & 0xffU),
        static_cast<std::uint8_t>((value >> 8U) & 0xffU),
        static_cast<std::uint8_t>((value >> 16U) & 0xffU),
        static_cast<std::uint8_t>((value >> 24U) & 0xffU)};
    write_bytes(output, bytes.data(), bytes.size());
}

void write_u64_le(std::ostream& output, std::uint64_t value) {
    std::array<std::uint8_t, 8> bytes{};
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        bytes[i] = static_cast<std::uint8_t>((value >> (i * 8U)) & 0xffU);
    }
    write_bytes(output, bytes.data(), bytes.size());
}

void write_i64_le(std::ostream& output, std::int64_t value) {
    write_u64_le(output, std::bit_cast<std::uint64_t>(value));
}

void write_f32_le(std::ostream& output, float value) {
    write_u32_le(output, std::bit_cast<std::uint32_t>(value));
}

void write_f64_le(std::ostream& output, double value) {
    write_u64_le(output, std::bit_cast<std::uint64_t>(value));
}

} // namespace opx::io
