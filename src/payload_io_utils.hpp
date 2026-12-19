#pragma once

#include <opx/binary_io.hpp>
#include <opx/metadata.hpp>
#include <opx/validation.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <istream>
#include <limits>
#include <ostream>
#include <string>
#include <utility>
#include <vector>

namespace opx::detail {

inline std::uint64_t padded_size(std::uint64_t byte_size) noexcept {
    const std::uint64_t padding = (8U - (byte_size % 8U)) % 8U;
    if (byte_size > std::numeric_limits<std::uint64_t>::max() - padding) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return byte_size + padding;
}

inline std::uint64_t padded_string_size(std::uint64_t byte_size) noexcept {
    const std::uint64_t padded = padded_size(byte_size);
    if (padded == std::numeric_limits<std::uint64_t>::max() ||
        padded > std::numeric_limits<std::uint64_t>::max() - 8U) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return 8U + padded;
}

inline bool checked_add(std::uint64_t left,
                        std::uint64_t right,
                        std::uint64_t& result) noexcept {
    if (right > std::numeric_limits<std::uint64_t>::max() - left) {
        return false;
    }
    result = left + right;
    return true;
}

inline bool checked_mul(std::uint64_t left,
                        std::uint64_t right,
                        std::uint64_t& result) noexcept {
    if (left != 0 &&
        right > std::numeric_limits<std::uint64_t>::max() / left) {
        return false;
    }
    result = left * right;
    return true;
}

inline std::uint64_t add_or_max(std::uint64_t total,
                                std::uint64_t amount) noexcept {
    std::uint64_t next = 0;
    if (!checked_add(total, amount, next)) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return next;
}

inline ValidationResult single_error(ValidationCode code,
                                     std::string message) {
    ValidationResult result;
    result.add(code, std::move(message));
    return result;
}

inline void throw_if_invalid(ValidationResult result) {
    if (!result.ok()) {
        throw OpxFormatError(std::move(result));
    }
}

class PayloadReader {
public:
    PayloadReader(std::istream& input,
                  std::uint64_t remaining,
                  std::string truncated_message)
        : input_(input),
          bounded_(remaining != 0),
          remaining_(remaining),
          truncated_message_(std::move(truncated_message)) {}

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
            throw io::BinaryIoError(truncated_message_);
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
    std::string truncated_message_;
};

inline void write_zero_padding(std::ostream& output,
                               std::uint64_t byte_count) {
    const std::array<char, 8> padding{};
    if (byte_count != 0) {
        io::write_bytes(output,
                        padding.data(),
                        static_cast<std::size_t>(byte_count));
    }
}

inline void read_zero_padding(PayloadReader& reader,
                              std::uint64_t byte_count,
                              const char* field_name,
                              ValidationCode code) {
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
    (void)code;
}

inline std::string read_string(PayloadReader& reader,
                               std::uint64_t max_string_bytes,
                               const char* field_name,
                               ValidationCode code) {
    const std::uint64_t byte_length = reader.read_u64();
    if (byte_length > max_string_bytes ||
        byte_length >
            static_cast<std::uint64_t>(
                std::numeric_limits<std::size_t>::max())) {
        throw OpxFormatError(single_error(
            code,
            std::string(field_name) + " string is too large."));
    }

    std::string value(static_cast<std::size_t>(byte_length), '\0');
    if (!value.empty()) {
        reader.read(value.data(), value.size());
    }
    read_zero_padding(reader, padded_size(byte_length) - byte_length,
                      field_name, code);
    return value;
}

inline void write_string(std::ostream& output, const std::string& value) {
    io::write_u64_le(output, static_cast<std::uint64_t>(value.size()));
    if (!value.empty()) {
        io::write_bytes(output, value.data(), value.size());
    }
    write_zero_padding(output,
                       padded_size(static_cast<std::uint64_t>(value.size())) -
                           static_cast<std::uint64_t>(value.size()));
}

inline std::uint64_t metadata_value_payload_size(
    const MetadataValue& value) noexcept {
    switch (value.type) {
    case MetadataValueType::Null:
        return 0;
    case MetadataValueType::String:
        return padded_string_size(
            static_cast<std::uint64_t>(value.string_value.size()));
    case MetadataValueType::Int64:
    case MetadataValueType::UInt64:
    case MetadataValueType::Float64:
    case MetadataValueType::Bool:
        return 8;
    }
    return std::numeric_limits<std::uint64_t>::max();
}

inline std::uint64_t metadata_entry_serialized_size(
    const MetadataEntry& entry) noexcept {
    std::uint64_t total = padded_string_size(
        static_cast<std::uint64_t>(entry.key.size()));
    total = add_or_max(total, 8);
    return add_or_max(total, metadata_value_payload_size(entry.value));
}

inline std::uint64_t entries_serialized_size(
    const std::vector<MetadataEntry>& entries) noexcept {
    std::uint64_t total = 8;
    for (const MetadataEntry& entry : entries) {
        total = add_or_max(total, metadata_entry_serialized_size(entry));
        if (total == std::numeric_limits<std::uint64_t>::max()) {
            return total;
        }
    }
    return total;
}

inline MetadataEntry read_metadata_entry(PayloadReader& reader,
                                         std::uint64_t max_string_bytes,
                                         const char* field_name,
                                         ValidationCode code) {
    MetadataEntry entry;
    entry.key = read_string(reader, max_string_bytes, field_name, code);

    const std::uint8_t type = reader.read_u8();
    read_zero_padding(reader, 7, field_name, code);
    if (!is_known_metadata_value_type(type)) {
        throw OpxFormatError(single_error(
            code,
            std::string(field_name) + " metadata value type is unsupported."));
    }

    entry.value.type = static_cast<MetadataValueType>(type);
    switch (entry.value.type) {
    case MetadataValueType::Null:
        break;
    case MetadataValueType::String:
        entry.value.string_value =
            read_string(reader, max_string_bytes, field_name, code);
        break;
    case MetadataValueType::Int64:
        entry.value.int64_value = reader.read_i64();
        break;
    case MetadataValueType::UInt64:
        entry.value.uint64_value = reader.read_u64();
        break;
    case MetadataValueType::Float64:
        entry.value.float64_value = reader.read_f64();
        break;
    case MetadataValueType::Bool: {
        const std::uint8_t value = reader.read_u8();
        read_zero_padding(reader, 7, field_name, code);
        if (value > 1U) {
            throw OpxFormatError(single_error(
                code,
                std::string(field_name) +
                    " bool values must be encoded as 0 or 1."));
        }
        entry.value.bool_value = value != 0;
        break;
    }
    }
    return entry;
}

inline std::vector<MetadataEntry> read_entries(
    PayloadReader& reader,
    std::uint64_t max_entries,
    std::uint64_t max_string_bytes,
    const char* field_name,
    ValidationCode code) {
    const std::uint64_t entry_count = reader.read_u64();
    if (entry_count > max_entries ||
        entry_count >
            static_cast<std::uint64_t>(
                std::numeric_limits<std::size_t>::max())) {
        throw OpxFormatError(single_error(
            code,
            std::string(field_name) + " entry count exceeds the reader "
                                      "limit."));
    }

    std::vector<MetadataEntry> entries;
    entries.reserve(static_cast<std::size_t>(entry_count));
    for (std::uint64_t i = 0; i < entry_count; ++i) {
        entries.push_back(read_metadata_entry(reader, max_string_bytes,
                                              field_name, code));
    }
    return entries;
}

inline void write_metadata_value(std::ostream& output,
                                 const MetadataValue& value) {
    const std::uint8_t type = metadata_value_type_value(value.type);
    io::write_bytes(output, &type, sizeof(type));
    write_zero_padding(output, 7);

    switch (value.type) {
    case MetadataValueType::Null:
        break;
    case MetadataValueType::String:
        write_string(output, value.string_value);
        break;
    case MetadataValueType::Int64:
        io::write_i64_le(output, value.int64_value);
        break;
    case MetadataValueType::UInt64:
        io::write_u64_le(output, value.uint64_value);
        break;
    case MetadataValueType::Float64:
        io::write_f64_le(output, value.float64_value);
        break;
    case MetadataValueType::Bool: {
        const std::uint8_t bool_value = value.bool_value ? 1U : 0U;
        io::write_bytes(output, &bool_value, sizeof(bool_value));
        write_zero_padding(output, 7);
        break;
    }
    }
}

inline void write_metadata_entry(std::ostream& output,
                                 const MetadataEntry& entry) {
    write_string(output, entry.key);
    write_metadata_value(output, entry.value);
}

inline void write_entries(std::ostream& output,
                          const std::vector<MetadataEntry>& entries) {
    io::write_u64_le(output, static_cast<std::uint64_t>(entries.size()));
    for (const MetadataEntry& entry : entries) {
        write_metadata_entry(output, entry);
    }
}

inline bool uuid_is_zero(const std::array<std::uint8_t, 16>& uuid) noexcept {
    return std::all_of(uuid.begin(), uuid.end(), [](std::uint8_t value) {
        return value == 0;
    });
}

inline void write_uuid(std::ostream& output,
                       const std::array<std::uint8_t, 16>& uuid) {
    io::write_bytes(output, uuid.data(), uuid.size());
}

inline std::array<std::uint8_t, 16> read_uuid(PayloadReader& reader) {
    std::array<std::uint8_t, 16> uuid{};
    reader.read(uuid.data(), uuid.size());
    return uuid;
}

} // namespace opx::detail
