#pragma once

#include <cstddef>
#include <cstdint>
#include <iosfwd>
#include <stdexcept>
#include <string>

namespace opx::io {

class BinaryIoError final : public std::runtime_error {
public:
    explicit BinaryIoError(const std::string& message);
};

void read_bytes(std::istream& input, void* data, std::size_t size);
void write_bytes(std::ostream& output, const void* data, std::size_t size);

std::uint16_t read_u16_le(std::istream& input);
std::uint32_t read_u32_le(std::istream& input);
std::uint64_t read_u64_le(std::istream& input);
std::int64_t read_i64_le(std::istream& input);
float read_f32_le(std::istream& input);
double read_f64_le(std::istream& input);

void write_u16_le(std::ostream& output, std::uint16_t value);
void write_u32_le(std::ostream& output, std::uint32_t value);
void write_u64_le(std::ostream& output, std::uint64_t value);
void write_i64_le(std::ostream& output, std::int64_t value);
void write_f32_le(std::ostream& output, float value);
void write_f64_le(std::ostream& output, double value);

} // namespace opx::io
