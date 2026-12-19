#include <opx/las.hpp>

#include "las_io_internal.hpp"

#include <opx/binary_io.hpp>
#include <opx/dataset.hpp>
#include <opx/metadata.hpp>
#include <opx/point_tile.hpp>
#include <opx/validation.hpp>

#include "las_import_internal.hpp"
#include "import_storage_internal.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <ios>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace opx {

namespace {

std::uint8_t read_u8(std::istream& input) {
    std::uint8_t value = 0;
    io::read_bytes(input, &value, sizeof(value));
    return value;
}

std::int8_t read_i8(std::istream& input) {
    return std::bit_cast<std::int8_t>(read_u8(input));
}

std::int32_t read_i32(std::istream& input) {
    return std::bit_cast<std::int32_t>(io::read_u32_le(input));
}

void write_u8(std::ostream& output, std::uint8_t value) {
    io::write_bytes(output, &value, sizeof(value));
}

void write_i8(std::ostream& output, std::int8_t value) {
    write_u8(output, std::bit_cast<std::uint8_t>(value));
}

void write_i32(std::ostream& output, std::int32_t value) {
    io::write_u32_le(output, std::bit_cast<std::uint32_t>(value));
}

std::string read_fixed_string(std::istream& input, std::size_t byte_count) {
    std::string value(byte_count, '\0');
    if (!value.empty()) {
        io::read_bytes(input, value.data(), value.size());
    }
    const std::size_t terminator = value.find('\0');
    if (terminator != std::string::npos) {
        value.resize(terminator);
    }
    while (!value.empty() && value.back() == ' ') {
        value.pop_back();
    }
    return value;
}

void write_fixed_string(std::ostream& output,
                        const std::string& value,
                        std::size_t byte_count) {
    std::string bytes(byte_count, '\0');
    const std::size_t copy_size = std::min(byte_count, value.size());
    std::copy_n(value.data(), copy_size, bytes.data());
    io::write_bytes(output, bytes.data(), bytes.size());
}

std::uint16_t read_u16_from_payload(const std::vector<std::uint8_t>& payload,
                                    std::size_t byte_offset) {
    if (byte_offset + 2U > payload.size()) {
        throw LasError("GeoTIFF VLR payload is truncated.");
    }
    return static_cast<std::uint16_t>(payload[byte_offset]) |
           static_cast<std::uint16_t>(payload[byte_offset + 1U] << 8U);
}

std::uint32_t read_u32_from_payload(const std::vector<std::uint8_t>& payload,
                                    std::size_t byte_offset) {
    if (byte_offset + 4U > payload.size()) {
        throw LasError("LAS payload is truncated.");
    }
    return static_cast<std::uint32_t>(payload[byte_offset]) |
           (static_cast<std::uint32_t>(payload[byte_offset + 1U]) << 8U) |
           (static_cast<std::uint32_t>(payload[byte_offset + 2U]) << 16U) |
           (static_cast<std::uint32_t>(payload[byte_offset + 3U]) << 24U);
}

double read_f64_from_payload(const std::vector<std::uint8_t>& payload,
                             std::size_t byte_offset) {
    if (byte_offset + 8U > payload.size()) {
        throw LasError("GeoTIFF double VLR payload is truncated.");
    }
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < 8U; ++i) {
        value |= static_cast<std::uint64_t>(payload[byte_offset + i])
                 << (i * 8U);
    }
    return std::bit_cast<double>(value);
}

float read_f32_from_payload(const std::vector<std::uint8_t>& payload,
                            std::size_t byte_offset) {
    const std::uint32_t value = read_u32_from_payload(payload, byte_offset);
    return std::bit_cast<float>(value);
}

void append_u16(std::vector<std::uint8_t>& bytes, std::uint16_t value) {
    bytes.push_back(static_cast<std::uint8_t>(value & 0xffU));
    bytes.push_back(static_cast<std::uint8_t>((value >> 8U) & 0xffU));
}

void append_u32(std::vector<std::uint8_t>& bytes, std::uint32_t value) {
    bytes.push_back(static_cast<std::uint8_t>(value & 0xffU));
    bytes.push_back(static_cast<std::uint8_t>((value >> 8U) & 0xffU));
    bytes.push_back(static_cast<std::uint8_t>((value >> 16U) & 0xffU));
    bytes.push_back(static_cast<std::uint8_t>((value >> 24U) & 0xffU));
}

void append_f32(std::vector<std::uint8_t>& bytes, float value) {
    append_u32(bytes, std::bit_cast<std::uint32_t>(value));
}

void append_f64(std::vector<std::uint8_t>& bytes, double value) {
    const std::uint64_t raw = std::bit_cast<std::uint64_t>(value);
    for (std::size_t i = 0; i < 8U; ++i) {
        bytes.push_back(static_cast<std::uint8_t>((raw >> (i * 8U)) & 0xffU));
    }
}

const LasVlr* find_vlr(const std::vector<LasVlr>& vlrs,
                       const std::string& user_id,
                       std::uint16_t record_id) noexcept {
    const auto found = std::find_if(
        vlrs.begin(), vlrs.end(),
        [&](const LasVlr& vlr) {
            return vlr.user_id == user_id && vlr.record_id == record_id;
        });
    return found == vlrs.end() ? nullptr : &*found;
}

const LasEvlr* find_evlr(const std::vector<LasEvlr>& evlrs,
                         const std::string& user_id,
                         std::uint16_t record_id) noexcept {
    const auto found = std::find_if(
        evlrs.begin(), evlrs.end(),
        [&](const LasEvlr& evlr) {
            return evlr.user_id == user_id && evlr.record_id == record_id;
        });
    return found == evlrs.end() ? nullptr : &*found;
}

std::string payload_fixed_string(const std::vector<std::uint8_t>& payload,
                                 std::size_t byte_offset,
                                 std::size_t byte_count) {
    if (byte_offset + byte_count > payload.size()) {
        throw LasError("LAS payload string is truncated.");
    }
    std::string value(payload.begin() + static_cast<std::ptrdiff_t>(byte_offset),
                      payload.begin() + static_cast<std::ptrdiff_t>(
                          byte_offset + byte_count));
    const std::size_t terminator = value.find('\0');
    if (terminator != std::string::npos) {
        value.resize(terminator);
    }
    while (!value.empty() &&
           (value.back() == ' ' || value.back() == '\0')) {
        value.pop_back();
    }
    return value;
}

std::string ascii_slice(const std::string& ascii,
                        std::uint16_t offset,
                        std::uint16_t count) {
    if (offset >= ascii.size()) {
        return {};
    }
    const std::size_t max_count =
        std::min<std::size_t>(count, ascii.size() - offset);
    std::string value = ascii.substr(offset, max_count);
    while (!value.empty() && value.back() == '\0') {
        value.pop_back();
    }
    while (!value.empty() && value.back() == '|') {
        value.pop_back();
    }
    return value;
}

bool is_valid_utf8(const std::vector<std::uint8_t>& bytes) noexcept {
    std::size_t i = 0;
    while (i < bytes.size()) {
        const std::uint8_t byte = bytes[i];
        if (byte <= 0x7fU) {
            ++i;
            continue;
        }

        std::size_t continuation_count = 0;
        std::uint8_t minimum_first_continuation = 0x80U;
        if (byte >= 0xc2U && byte <= 0xdfU) {
            continuation_count = 1;
        } else if (byte == 0xe0U) {
            continuation_count = 2;
            minimum_first_continuation = 0xa0U;
        } else if ((byte >= 0xe1U && byte <= 0xecU) ||
                   (byte >= 0xeeU && byte <= 0xefU)) {
            continuation_count = 2;
        } else if (byte == 0xedU) {
            continuation_count = 2;
            if (i + 1 >= bytes.size() || bytes[i + 1] > 0x9fU) {
                return false;
            }
        } else if (byte == 0xf0U) {
            continuation_count = 3;
            minimum_first_continuation = 0x90U;
        } else if (byte >= 0xf1U && byte <= 0xf3U) {
            continuation_count = 3;
        } else if (byte == 0xf4U) {
            continuation_count = 3;
            if (i + 1 >= bytes.size() || bytes[i + 1] > 0x8fU) {
                return false;
            }
        } else {
            return false;
        }

        if (i + continuation_count >= bytes.size()) {
            return false;
        }
        for (std::size_t j = 1; j <= continuation_count; ++j) {
            const std::uint8_t continuation = bytes[i + j];
            if (j == 1 && continuation < minimum_first_continuation) {
                return false;
            }
            if ((continuation & 0xc0U) != 0x80U) {
                return false;
            }
        }
        i += continuation_count + 1U;
    }
    return true;
}

std::string wkt_payload_to_string(const std::vector<std::uint8_t>& payload) {
    std::string wkt(payload.begin(), payload.end());
    while (!wkt.empty() &&
           (wkt.back() == '\0' ||
            std::isspace(static_cast<unsigned char>(wkt.back())) != 0)) {
        wkt.pop_back();
    }
    return wkt;
}

std::string uppercase_ascii(std::string value) {
    for (char& ch : value) {
        ch = static_cast<char>(
            std::toupper(static_cast<unsigned char>(ch)));
    }
    return value;
}

std::vector<std::uint32_t> detect_wkt_epsg_authorities(
    const std::string& wkt) {
    std::vector<std::uint32_t> codes;
    const std::string upper = uppercase_ascii(wkt);
    std::size_t position = 0;
    while ((position = upper.find("EPSG", position)) != std::string::npos) {
        const std::size_t search_end = std::min(upper.size(), position + 96U);
        std::size_t digit = position + 4U;
        while (digit < search_end &&
               std::isdigit(static_cast<unsigned char>(upper[digit])) == 0) {
            ++digit;
        }
        if (digit < search_end) {
            std::uint64_t value = 0;
            while (digit < search_end &&
                   std::isdigit(static_cast<unsigned char>(upper[digit])) !=
                       0) {
                value = value * 10U +
                        static_cast<std::uint64_t>(upper[digit] - '0');
                if (value > std::numeric_limits<std::uint32_t>::max()) {
                    break;
                }
                ++digit;
            }
            if (value <= std::numeric_limits<std::uint32_t>::max()) {
                codes.push_back(static_cast<std::uint32_t>(value));
            }
        }
        position += 4U;
    }
    return codes;
}

void append_warning(std::string& target, const std::string& warning) {
    if (warning.empty()) {
        return;
    }
    if (!target.empty()) {
        target += "; ";
    }
    target += warning;
}

struct ExtraBytesTypeInfo {
    LasExtraBytesType type = LasExtraBytesType::Unknown;
    AttributeType attribute_type = AttributeType::UInt8;
    std::uint16_t component_count = 0;
    std::uint16_t component_size = 0;
    bool supported = false;
};

struct ExportExtraAttribute {
    AttributeDescriptor descriptor;
};

ExtraBytesTypeInfo extra_bytes_type_info(std::uint8_t data_type_code) {
    ExtraBytesTypeInfo info;
    if (data_type_code == 0 || data_type_code > 30) {
        return info;
    }

    std::uint8_t base_code = data_type_code;
    info.component_count = 1;
    if (data_type_code >= 21) {
        base_code = static_cast<std::uint8_t>(data_type_code - 20U);
        info.component_count = 3;
    } else if (data_type_code >= 11) {
        base_code = static_cast<std::uint8_t>(data_type_code - 10U);
        info.component_count = 2;
    }

    switch (base_code) {
    case 1:
        info.type = LasExtraBytesType::UInt8;
        info.attribute_type = AttributeType::UInt8;
        info.component_size = 1;
        info.supported = true;
        break;
    case 2:
        info.type = LasExtraBytesType::Int8;
        info.attribute_type = AttributeType::Int8;
        info.component_size = 1;
        info.supported = true;
        break;
    case 3:
        info.type = LasExtraBytesType::UInt16;
        info.attribute_type = AttributeType::UInt16;
        info.component_size = 2;
        info.supported = true;
        break;
    case 4:
        info.type = LasExtraBytesType::Int16;
        info.attribute_type = AttributeType::Int16;
        info.component_size = 2;
        info.supported = true;
        break;
    case 5:
        info.type = LasExtraBytesType::UInt32;
        info.attribute_type = AttributeType::UInt32;
        info.component_size = 4;
        info.supported = true;
        break;
    case 6:
        info.type = LasExtraBytesType::Int32;
        info.attribute_type = AttributeType::Int32;
        info.component_size = 4;
        info.supported = true;
        break;
    case 7:
    case 8:
        info.component_size = 8;
        break;
    case 9:
        info.type = LasExtraBytesType::Float32;
        info.attribute_type = AttributeType::Float32;
        info.component_size = 4;
        info.supported = true;
        break;
    case 10:
        info.type = LasExtraBytesType::Float64;
        info.attribute_type = AttributeType::Float64;
        info.component_size = 8;
        info.supported = true;
        break;
    default:
        break;
    }

    return info;
}

std::uint16_t extra_bytes_type_byte_size(std::uint8_t data_type_code) {
    const ExtraBytesTypeInfo info = extra_bytes_type_info(data_type_code);
    return static_cast<std::uint16_t>(info.component_size *
                                      info.component_count);
}

std::string sanitize_extra_bytes_name(const std::string& raw_name,
                                      std::size_t descriptor_index,
                                      const std::vector<std::string>& used) {
    std::string name;
    for (const char ch : raw_name) {
        const unsigned char byte = static_cast<unsigned char>(ch);
        if (std::isalnum(byte) != 0 || ch == '_') {
            name.push_back(static_cast<char>(std::tolower(byte)));
        } else if (ch == ' ' || ch == '-' || ch == '.') {
            name.push_back('_');
        }
    }
    while (!name.empty() && name.front() == '_') {
        name.erase(name.begin());
    }
    while (!name.empty() && name.back() == '_') {
        name.pop_back();
    }
    if (name.empty()) {
        name = "extra_" + std::to_string(descriptor_index);
    }
    if (std::isdigit(static_cast<unsigned char>(name.front())) != 0) {
        name = "extra_" + name;
    }

    const std::string base = name;
    std::size_t suffix = 1;
    auto is_standard = [](const std::string& value) {
        return value == "intensity" || value == "classification" ||
               value == "return_number" ||
               value == "number_of_returns" ||
               value == "scan_angle_rank" || value == "user_data" ||
               value == "point_source_id" || value == "gps_time" ||
               value == "red" || value == "green" || value == "blue";
    };
    while (is_standard(name) ||
           std::find(used.begin(), used.end(), name) != used.end()) {
        name = base + "_" + std::to_string(suffix++);
    }
    return name;
}

AttributeType extra_bytes_attribute_type(const LasExtraBytesDescriptor& desc) {
    return extra_bytes_type_info(desc.data_type_code).attribute_type;
}

std::int64_t read_extra_signed_value(const std::vector<std::uint8_t>& bytes,
                                     std::size_t offset,
                                     LasExtraBytesType type) {
    switch (type) {
    case LasExtraBytesType::Int8:
        if (offset + 1U > bytes.size()) {
            throw LasError("LAS Extra Bytes point payload is truncated.");
        }
        return std::bit_cast<std::int8_t>(bytes[offset]);
    case LasExtraBytesType::Int16:
        return std::bit_cast<std::int16_t>(
            read_u16_from_payload(bytes, offset));
    case LasExtraBytesType::Int32:
        return std::bit_cast<std::int32_t>(
            read_u32_from_payload(bytes, offset));
    default:
        return 0;
    }
}

std::uint64_t read_extra_unsigned_value(const std::vector<std::uint8_t>& bytes,
                                        std::size_t offset,
                                        LasExtraBytesType type) {
    switch (type) {
    case LasExtraBytesType::UInt8:
        if (offset + 1U > bytes.size()) {
            throw LasError("LAS Extra Bytes point payload is truncated.");
        }
        return bytes[offset];
    case LasExtraBytesType::UInt16:
        return read_u16_from_payload(bytes, offset);
    case LasExtraBytesType::UInt32:
        return read_u32_from_payload(bytes, offset);
    default:
        return 0;
    }
}

double read_extra_float_value(const std::vector<std::uint8_t>& bytes,
                              std::size_t offset,
                              LasExtraBytesType type) {
    switch (type) {
    case LasExtraBytesType::Float32:
        return read_f32_from_payload(bytes, offset);
    case LasExtraBytesType::Float64:
        return read_f64_from_payload(bytes, offset);
    default:
        return 0.0;
    }
}

void append_extra_unsigned_value(std::vector<std::uint8_t>& bytes,
                                 AttributeType type,
                                 std::uint64_t value) {
    switch (type) {
    case AttributeType::UInt8:
        bytes.push_back(static_cast<std::uint8_t>(value));
        break;
    case AttributeType::UInt16:
        append_u16(bytes, static_cast<std::uint16_t>(value));
        break;
    case AttributeType::UInt32:
        append_u32(bytes, static_cast<std::uint32_t>(value));
        break;
    default:
        break;
    }
}

void append_extra_signed_value(std::vector<std::uint8_t>& bytes,
                               AttributeType type,
                               std::int64_t value) {
    switch (type) {
    case AttributeType::Int8:
        bytes.push_back(std::bit_cast<std::uint8_t>(
            static_cast<std::int8_t>(value)));
        break;
    case AttributeType::Int16:
        append_u16(bytes, std::bit_cast<std::uint16_t>(
                              static_cast<std::int16_t>(value)));
        break;
    case AttributeType::Int32:
        append_u32(bytes, std::bit_cast<std::uint32_t>(
                              static_cast<std::int32_t>(value)));
        break;
    default:
        break;
    }
}

void append_extra_float_value(std::vector<std::uint8_t>& bytes,
                              AttributeType type,
                              double value) {
    if (type == AttributeType::Float32) {
        append_f32(bytes, static_cast<float>(value));
    } else if (type == AttributeType::Float64) {
        append_f64(bytes, value);
    }
}

bool is_las_standard_attribute(const std::string& name) {
    return name == "intensity" || name == "classification" ||
           name == "return_number" || name == "number_of_returns" ||
           name == "scan_angle_rank" || name == "user_data" ||
           name == "point_source_id" || name == "gps_time" ||
           name == "red" || name == "green" || name == "blue";
}

std::string las_extra_bytes_type_name(LasExtraBytesType type) {
    switch (type) {
    case LasExtraBytesType::UInt8:
        return "uint8";
    case LasExtraBytesType::Int8:
        return "int8";
    case LasExtraBytesType::UInt16:
        return "uint16";
    case LasExtraBytesType::Int16:
        return "int16";
    case LasExtraBytesType::UInt32:
        return "uint32";
    case LasExtraBytesType::Int32:
        return "int32";
    case LasExtraBytesType::Float32:
        return "float32";
    case LasExtraBytesType::Float64:
        return "float64";
    case LasExtraBytesType::Unknown:
        break;
    }
    return "unknown";
}

std::uint8_t las_extra_data_type_code(AttributeType type,
                                      std::uint16_t component_count);

void append_unique(std::vector<std::string>& values, std::string value) {
    if (value.empty()) {
        return;
    }
    if (std::find(values.begin(), values.end(), value) == values.end()) {
        values.push_back(std::move(value));
    }
}

std::string crs_source_name(const LasCrsMetadata& metadata) {
    const bool has_valid_wkt = metadata.has_wkt && metadata.wkt_metadata.valid;
    const bool has_valid_geotiff =
        metadata.has_geotiff && metadata.geotiff_keys.valid;
    if (has_valid_wkt && has_valid_geotiff) {
        return "both";
    }
    if (has_valid_wkt) {
        return "wkt";
    }
    if (has_valid_geotiff) {
        return "geotiff";
    }
    return "none";
}

std::vector<std::string> standard_attributes_for_las_format(
    LasPointFormat format) {
    std::vector<std::string> attributes{
        "intensity",
        "return_number",
        "number_of_returns",
        "classification",
        "scan_angle_rank",
        "user_data",
        "point_source_id"};
    if (format == LasPointFormat::Format1 ||
        format == LasPointFormat::Format3) {
        attributes.push_back("gps_time");
    }
    if (format == LasPointFormat::Format2 ||
        format == LasPointFormat::Format3) {
        attributes.push_back("red");
        attributes.push_back("green");
        attributes.push_back("blue");
    }
    return attributes;
}

bool can_export_extra_attribute(const AttributeDescriptor& descriptor) {
    return !is_las_standard_attribute(descriptor.name) &&
           descriptor.component_count > 0 && descriptor.component_count <= 3 &&
           las_extra_data_type_code(descriptor.type,
                                    descriptor.component_count) != 0;
}

constexpr std::uint64_t kApproxLasImportBytesPerPoint =
    sizeof(BuildPoint) + 384U;

std::uint64_t estimate_las_import_memory_bytes_impl(
    std::uint64_t point_count) noexcept {
    if (point_count >
        std::numeric_limits<std::uint64_t>::max() /
            kApproxLasImportBytesPerPoint) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return point_count * kApproxLasImportBytesPerPoint;
}

std::uint64_t las_memory_limit_bytes(std::uint64_t max_memory_mb) noexcept {
    if (max_memory_mb >
        std::numeric_limits<std::uint64_t>::max() / (1024ULL * 1024ULL)) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return max_memory_mb * 1024ULL * 1024ULL;
}

std::string las_memory_guard_message(std::uint64_t estimate,
                                     std::uint64_t limit) {
    std::ostringstream message;
    message << "LAS import memory estimate " << estimate
            << " bytes exceeds --max-memory-mb limit " << limit
            << " bytes before point data loading.";
    return message.str();
}

std::string json_escape(const std::string& value) {
    std::ostringstream out;
    for (const unsigned char ch : value) {
        switch (ch) {
        case '"':
            out << "\\\"";
            break;
        case '\\':
            out << "\\\\";
            break;
        case '\b':
            out << "\\b";
            break;
        case '\f':
            out << "\\f";
            break;
        case '\n':
            out << "\\n";
            break;
        case '\r':
            out << "\\r";
            break;
        case '\t':
            out << "\\t";
            break;
        default:
            if (ch < 0x20U) {
                static constexpr char digits[] = "0123456789abcdef";
                out << "\\u00" << digits[(ch >> 4U) & 0x0fU]
                    << digits[ch & 0x0fU];
            } else {
                out << static_cast<char>(ch);
            }
            break;
        }
    }
    return out.str();
}

void write_json_string_array(std::ostream& out,
                             const std::vector<std::string>& values,
                             bool pretty,
                             const std::string& indent) {
    out << '[';
    if (pretty && !values.empty()) {
        out << '\n';
    }
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (pretty) {
            out << indent << "  ";
        }
        out << '"' << json_escape(values[i]) << '"';
        if (i + 1U != values.size()) {
            out << ',';
        }
        if (pretty) {
            out << '\n';
        }
    }
    if (pretty && !values.empty()) {
        out << indent;
    }
    out << ']';
}

std::optional<std::uint16_t> geokey_short_value(
    const LasGeoTiffKeyEntry& entry) {
    if (entry.tiff_tag_location == 0 && entry.count == 1) {
        return entry.value_offset;
    }
    return std::nullopt;
}

void set_geokey_summary(LasGeoTiffKeys& keys,
                        const LasGeoTiffKeyEntry& entry) {
    constexpr std::uint16_t gt_citation_key = 1026;
    constexpr std::uint16_t geographic_type_key = 2048;
    constexpr std::uint16_t geographic_citation_key = 2049;
    constexpr std::uint16_t projected_cs_key = 3072;
    constexpr std::uint16_t projected_citation_key = 3073;
    constexpr std::uint16_t vertical_cs_key = 4096;
    constexpr std::uint16_t vertical_citation_key = 4097;
    constexpr std::uint16_t geo_ascii_params_tag = 34737;

    if (entry.key_id == projected_cs_key) {
        keys.projected_cs_epsg = geokey_short_value(entry);
    } else if (entry.key_id == geographic_type_key) {
        keys.geographic_type_epsg = geokey_short_value(entry);
    } else if (entry.key_id == vertical_cs_key) {
        keys.vertical_cs_epsg = geokey_short_value(entry);
    }

    if (entry.tiff_tag_location == geo_ascii_params_tag) {
        const std::string value =
            ascii_slice(keys.ascii_params, entry.value_offset, entry.count);
        if (value.empty()) {
            return;
        }
        if (entry.key_id == gt_citation_key) {
            keys.citation = value;
        } else if (entry.key_id == geographic_citation_key) {
            keys.geographic_citation = value;
        } else if (entry.key_id == projected_citation_key) {
            keys.projected_citation = value;
        } else if (entry.key_id == vertical_citation_key) {
            keys.vertical_citation = value;
        }
    }
}

LasVlr read_las_vlr(std::istream& input,
                    std::uint64_t current_offset,
                    std::uint64_t point_data_offset) {
    if (current_offset > point_data_offset ||
        point_data_offset - current_offset < 54U) {
        throw LasError("LAS VLR header is truncated.");
    }

    LasVlr vlr;
    vlr.reserved = io::read_u16_le(input);
    vlr.user_id = read_fixed_string(input, 16);
    vlr.record_id = io::read_u16_le(input);
    const std::uint16_t payload_size = io::read_u16_le(input);
    vlr.description = read_fixed_string(input, 32);
    if (point_data_offset - current_offset - 54U < payload_size) {
        throw LasError("LAS VLR payload is truncated.");
    }
    vlr.payload.resize(payload_size);
    if (!vlr.payload.empty()) {
        io::read_bytes(input, vlr.payload.data(), vlr.payload.size());
    }
    return vlr;
}

void write_las_vlr(std::ostream& output, const LasVlr& vlr) {
    if (vlr.payload.size() >
        static_cast<std::size_t>(std::numeric_limits<std::uint16_t>::max())) {
        throw LasError("LAS VLR payload exceeds the LAS 1.2 uint16 length "
                       "limit.");
    }
    io::write_u16_le(output, vlr.reserved);
    write_fixed_string(output, vlr.user_id, 16);
    io::write_u16_le(output, vlr.record_id);
    io::write_u16_le(output, static_cast<std::uint16_t>(vlr.payload.size()));
    write_fixed_string(output, vlr.description, 32);
    if (!vlr.payload.empty()) {
        io::write_bytes(output, vlr.payload.data(), vlr.payload.size());
    }
}

std::uint64_t vlr_serialized_size(const LasVlr& vlr) {
    if (vlr.payload.size() >
        static_cast<std::size_t>(std::numeric_limits<std::uint16_t>::max())) {
        throw LasError("LAS VLR payload exceeds the LAS 1.2 uint16 length "
                       "limit.");
    }
    return 54U + static_cast<std::uint64_t>(vlr.payload.size());
}

LasEvlr read_las_evlr(std::istream& input,
                      std::uint64_t current_offset,
                      std::uint64_t file_size) {
    constexpr std::uint64_t evlr_header_size = 60;
    if (file_size != 0 &&
        (current_offset > file_size ||
         file_size - current_offset < evlr_header_size)) {
        throw LasError("LAS EVLR header is truncated.");
    }

    LasEvlr evlr;
    evlr.reserved = io::read_u16_le(input);
    evlr.user_id = read_fixed_string(input, 16);
    evlr.record_id = io::read_u16_le(input);
    const std::uint64_t payload_size = io::read_u64_le(input);
    evlr.description = read_fixed_string(input, 32);
    if (file_size != 0 &&
        file_size - current_offset - evlr_header_size < payload_size) {
        throw LasError("LAS EVLR payload is truncated.");
    }
    if (payload_size >
        static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max())) {
        throw LasError("LAS EVLR payload is too large to read.");
    }
    evlr.payload.resize(static_cast<std::size_t>(payload_size));
    if (!evlr.payload.empty()) {
        io::read_bytes(input, evlr.payload.data(), evlr.payload.size());
    }
    return evlr;
}

void write_las_evlr(std::ostream& output, const LasEvlr& evlr) {
    io::write_u16_le(output, evlr.reserved);
    write_fixed_string(output, evlr.user_id, 16);
    io::write_u16_le(output, evlr.record_id);
    io::write_u64_le(output, static_cast<std::uint64_t>(evlr.payload.size()));
    write_fixed_string(output, evlr.description, 32);
    if (!evlr.payload.empty()) {
        io::write_bytes(output, evlr.payload.data(), evlr.payload.size());
    }
}

std::uint64_t evlr_serialized_size(const LasEvlr& evlr) {
    return 60U + static_cast<std::uint64_t>(evlr.payload.size());
}

std::uint64_t checked_add_u64(std::uint64_t left, std::uint64_t right) {
    if (left > std::numeric_limits<std::uint64_t>::max() - right) {
        throw LasError("LAS byte offset overflows uint64.");
    }
    return left + right;
}

bool is_projection_wkt_record(const std::string& user_id,
                              std::uint16_t record_id) noexcept {
    return user_id == "LASF_Projection" && record_id == 2112U;
}

std::uint16_t expected_record_length(LasPointFormat format) noexcept {
    switch (format) {
    case LasPointFormat::Format0:
        return 20;
    case LasPointFormat::Format1:
        return 28;
    case LasPointFormat::Format2:
        return 26;
    case LasPointFormat::Format3:
        return 34;
    case LasPointFormat::Format6:
    case LasPointFormat::Format7:
    case LasPointFormat::Format8:
    case LasPointFormat::Format9:
    case LasPointFormat::Format10:
        break;
    }
    return 0;
}

bool format_has_gps_time(LasPointFormat format) noexcept {
    return format == LasPointFormat::Format1 ||
           format == LasPointFormat::Format3;
}

bool format_has_rgb(LasPointFormat format) noexcept {
    return format == LasPointFormat::Format2 ||
           format == LasPointFormat::Format3;
}

bool is_las14_header(const LasPublicHeader& header) noexcept {
    return header.version_major == kSupportedLasVersionMajor &&
           header.version_minor == kSupportedLas14VersionMinor;
}

std::uint16_t parsed_header_size(const LasPublicHeader& header) noexcept {
    return is_las14_header(header) ? kLas14HeaderSize : kLas12HeaderSize;
}

std::uint64_t effective_point_count(const LasPublicHeader& header) noexcept {
    if (is_las14_header(header) &&
        header.extended_number_of_point_records != 0) {
        return header.extended_number_of_point_records;
    }
    return header.point_count;
}

bool is_recognized_las14_point_format(std::uint8_t format) noexcept {
    return format >= 6U && format <= 10U;
}

double real_coordinate(std::int32_t value, double scale, double offset) {
    return static_cast<double>(value) * scale + offset;
}

void skip_bytes(std::istream& input, std::uint64_t byte_count) {
    if (byte_count == 0) {
        return;
    }
    if (byte_count >
        static_cast<std::uint64_t>(
            std::numeric_limits<std::streamsize>::max())) {
        throw LasError("LAS skip size is too large.");
    }
    input.ignore(static_cast<std::streamsize>(byte_count));
    if (!input) {
        throw io::BinaryIoError("Unexpected end of file while skipping LAS "
                                "data.");
    }
}

LasPoint read_las_point_record(std::istream& input, LasPointFormat format) {
    LasPoint point;
    point.x = read_i32(input);
    point.y = read_i32(input);
    point.z = read_i32(input);
    point.intensity = io::read_u16_le(input);

    const std::uint8_t return_bits = read_u8(input);
    point.return_number = static_cast<std::uint8_t>(return_bits & 0x07U);
    point.number_of_returns =
        static_cast<std::uint8_t>((return_bits >> 3U) & 0x07U);
    point.classification = read_u8(input);
    point.scan_angle_rank = read_i8(input);
    point.user_data = read_u8(input);
    point.point_source_id = io::read_u16_le(input);

    if (format_has_gps_time(format)) {
        point.gps_time = io::read_f64_le(input);
    }
    if (format_has_rgb(format)) {
        point.rgb = std::array<std::uint16_t, 3>{
            io::read_u16_le(input),
            io::read_u16_le(input),
            io::read_u16_le(input)};
    }
    return point;
}

void write_las_point_record(std::ostream& output,
                            const LasPoint& point,
                            LasPointFormat format) {
    if (point.return_number > 7U || point.number_of_returns > 7U) {
        throw LasError("LAS return_number and number_of_returns must fit in "
                       "three bits.");
    }

    write_i32(output, point.x);
    write_i32(output, point.y);
    write_i32(output, point.z);
    io::write_u16_le(output, point.intensity);
    const std::uint8_t return_bits = static_cast<std::uint8_t>(
        (point.return_number & 0x07U) |
        ((point.number_of_returns & 0x07U) << 3U));
    write_u8(output, return_bits);
    write_u8(output, point.classification);
    write_i8(output, point.scan_angle_rank);
    write_u8(output, point.user_data);
    io::write_u16_le(output, point.point_source_id);

    if (format_has_gps_time(format)) {
        io::write_f64_le(output, point.gps_time.value_or(0.0));
    }
    if (format_has_rgb(format)) {
        const std::array<std::uint16_t, 3> rgb =
            point.rgb.value_or(std::array<std::uint16_t, 3>{0, 0, 0});
        io::write_u16_le(output, rgb[0]);
        io::write_u16_le(output, rgb[1]);
        io::write_u16_le(output, rgb[2]);
    }
}

void update_header_from_points(LasFile& las) {
    LasPublicHeader& header = las.header;
    const bool write_las14 =
        header.version_minor == kSupportedLas14VersionMinor;
    if (header.version_minor != kSupportedLasVersionMinor && !write_las14) {
        throw LasError("LAS writer supports output versions 1.2 and 1.4.");
    }
    if (!write_las14 && !las.evlrs.empty()) {
        throw LasError("LAS EVLR output requires LAS version 1.4.");
    }
    if (!write_las14 &&
        las.points.size() >
            static_cast<std::size_t>(
                std::numeric_limits<std::uint32_t>::max())) {
        throw LasError("LAS 1.2 point_count exceeds uint32 range.");
    }

    header.version_major = kSupportedLasVersionMajor;
    header.version_minor =
        write_las14 ? kSupportedLas14VersionMinor : kSupportedLasVersionMinor;
    header.header_size = write_las14 ? kLas14HeaderSize : kLas12HeaderSize;
    if (las.vlrs.size() >
        static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max())) {
        throw LasError("LAS VLR count exceeds uint32 range.");
    }
    if (write_las14 &&
        las.evlrs.size() >
            static_cast<std::size_t>(
                std::numeric_limits<std::uint32_t>::max())) {
        throw LasError("LAS EVLR count exceeds uint32 range.");
    }
    std::uint64_t point_data_offset = header.header_size;
    for (const LasVlr& vlr : las.vlrs) {
        const std::uint64_t vlr_size = vlr_serialized_size(vlr);
        if (point_data_offset >
            std::numeric_limits<std::uint32_t>::max() - vlr_size) {
            throw LasError("LAS VLR data pushes point_data_offset beyond "
                           "uint32 range.");
        }
        point_data_offset += vlr_size;
    }
    header.point_data_offset = static_cast<std::uint32_t>(point_data_offset);
    header.variable_length_record_count =
        static_cast<std::uint32_t>(las.vlrs.size());
    const std::uint16_t base_record_length =
        las_point_record_length(header.point_data_format);
    std::size_t extra_record_length = 0;
    for (const LasPoint& point : las.points) {
        extra_record_length = std::max(extra_record_length,
                                       point.extra_bytes.size());
    }
    if (extra_record_length >
        static_cast<std::size_t>(
            std::numeric_limits<std::uint16_t>::max() -
            base_record_length)) {
        throw LasError("LAS Extra Bytes point data exceeds uint16 point "
                       "record length.");
    }
    header.point_data_record_length = static_cast<std::uint16_t>(
        base_record_length + extra_record_length);
    header.points_by_return.fill(0);
    header.extended_number_of_points_by_return.fill(0);
    header.extended_number_of_point_records =
        write_las14 ? static_cast<std::uint64_t>(las.points.size()) : 0;
    header.point_count =
        las.points.size() <=
                static_cast<std::size_t>(
                    std::numeric_limits<std::uint32_t>::max())
            ? static_cast<std::uint32_t>(las.points.size())
            : 0;
    header.number_of_extended_variable_length_records =
        write_las14 ? static_cast<std::uint32_t>(las.evlrs.size()) : 0;
    header.start_of_waveform_data_packet_record = 0;
    header.start_of_first_extended_variable_length_record = 0;

    if (las.points.empty()) {
        header.min_x = header.max_x = 0.0;
        header.min_y = header.max_y = 0.0;
        header.min_z = header.max_z = 0.0;
        if (write_las14 && !las.evlrs.empty()) {
            header.start_of_first_extended_variable_length_record =
                point_data_offset;
        }
        return;
    }

    header.min_x = header.max_x =
        real_coordinate(las.points.front().x, header.scale_x, header.offset_x);
    header.min_y = header.max_y =
        real_coordinate(las.points.front().y, header.scale_y, header.offset_y);
    header.min_z = header.max_z =
        real_coordinate(las.points.front().z, header.scale_z, header.offset_z);

    for (const LasPoint& point : las.points) {
        const double x = real_coordinate(point.x, header.scale_x,
                                         header.offset_x);
        const double y = real_coordinate(point.y, header.scale_y,
                                         header.offset_y);
        const double z = real_coordinate(point.z, header.scale_z,
                                         header.offset_z);
        header.min_x = std::min(header.min_x, x);
        header.max_x = std::max(header.max_x, x);
        header.min_y = std::min(header.min_y, y);
        header.max_y = std::max(header.max_y, y);
        header.min_z = std::min(header.min_z, z);
        header.max_z = std::max(header.max_z, z);

        if (point.return_number >= 1U && point.return_number <= 5U) {
            ++header.points_by_return[point.return_number - 1U];
        }
        if (write_las14 && point.return_number >= 1U &&
            point.return_number <= 15U) {
            ++header.extended_number_of_points_by_return
                  [point.return_number - 1U];
        }
    }

    if (write_las14 && !las.evlrs.empty()) {
        const std::uint64_t point_count =
            static_cast<std::uint64_t>(las.points.size());
        if (header.point_data_record_length != 0 &&
            point_count >
                (std::numeric_limits<std::uint64_t>::max() -
                 point_data_offset) /
                    header.point_data_record_length) {
            throw LasError("LAS point data byte size overflows uint64.");
        }
        header.start_of_first_extended_variable_length_record =
            point_data_offset +
            point_count * header.point_data_record_length;
    }
}

void write_las_header(std::ostream& output, const LasPublicHeader& header) {
    io::write_bytes(output, kLasFileSignature, sizeof(kLasFileSignature));
    io::write_u16_le(output, header.file_source_id);
    io::write_u16_le(output, header.global_encoding);
    io::write_bytes(output, header.project_id.data(),
                    header.project_id.size());
    write_u8(output, header.version_major);
    write_u8(output, header.version_minor);
    write_fixed_string(output, header.system_identifier, 32);
    write_fixed_string(output, header.generating_software, 32);
    io::write_u16_le(output, header.file_creation_day_of_year);
    io::write_u16_le(output, header.file_creation_year);
    io::write_u16_le(output, header.header_size);
    io::write_u32_le(output, header.point_data_offset);
    io::write_u32_le(output, header.variable_length_record_count);
    write_u8(output, las_point_format_value(header.point_data_format));
    io::write_u16_le(output, header.point_data_record_length);
    io::write_u32_le(output, header.point_count);
    for (const std::uint32_t count : header.points_by_return) {
        io::write_u32_le(output, count);
    }
    io::write_f64_le(output, header.scale_x);
    io::write_f64_le(output, header.scale_y);
    io::write_f64_le(output, header.scale_z);
    io::write_f64_le(output, header.offset_x);
    io::write_f64_le(output, header.offset_y);
    io::write_f64_le(output, header.offset_z);
    io::write_f64_le(output, header.max_x);
    io::write_f64_le(output, header.min_x);
    io::write_f64_le(output, header.max_y);
    io::write_f64_le(output, header.min_y);
    io::write_f64_le(output, header.max_z);
    io::write_f64_le(output, header.min_z);
    if (header.version_minor == kSupportedLas14VersionMinor) {
        io::write_u64_le(output, header.start_of_waveform_data_packet_record);
        io::write_u64_le(
            output, header.start_of_first_extended_variable_length_record);
        io::write_u32_le(output,
                         header.number_of_extended_variable_length_records);
        io::write_u64_le(output, header.extended_number_of_point_records);
        for (const std::uint64_t count :
             header.extended_number_of_points_by_return) {
            io::write_u64_le(output, count);
        }
    }
}

std::array<std::uint8_t, 16> descriptor_uuid(
    const BlockDescriptor& descriptor) noexcept {
    std::array<std::uint8_t, 16> uuid{};
    std::copy(descriptor.uuid, descriptor.uuid + uuid.size(), uuid.begin());
    return uuid;
}

std::int64_t checked_add(std::int64_t left, std::int64_t right) {
    if (right > 0 &&
        left > std::numeric_limits<std::int64_t>::max() - right) {
        throw LasError("OPX point coordinate overflows int64.");
    }
    if (right < 0 &&
        left < std::numeric_limits<std::int64_t>::lowest() - right) {
        throw LasError("OPX point coordinate overflows int64.");
    }
    return left + right;
}

std::int32_t checked_i32(std::int64_t value, const char* field_name) {
    if (value < std::numeric_limits<std::int32_t>::lowest() ||
        value > std::numeric_limits<std::int32_t>::max()) {
        throw LasError(std::string(field_name) +
                       " is outside the LAS int32 coordinate range.");
    }
    return static_cast<std::int32_t>(value);
}

const AttributeValueStream* find_stream(const PointTile& tile,
                                        const std::string& name,
                                        std::uint16_t component_index = 0)
    noexcept {
    const auto found = std::find_if(
        tile.attribute_streams.begin(),
        tile.attribute_streams.end(),
        [&](const AttributeValueStream& stream) {
            return stream.attribute_name == name &&
                   stream.component_index == component_index;
        });
    return found == tile.attribute_streams.end() ? nullptr : &*found;
}

std::uint64_t unsigned_attribute_at(const PointTile& tile,
                                    const std::string& name,
                                    std::size_t index,
                                    std::uint64_t fallback) {
    const AttributeValueStream* stream = find_stream(tile, name);
    if (stream == nullptr || index >= stream->unsigned_values.size()) {
        return fallback;
    }
    return stream->unsigned_values[index];
}

std::int64_t signed_attribute_at(const PointTile& tile,
                                 const std::string& name,
                                 std::size_t index,
                                 std::int64_t fallback) {
    const AttributeValueStream* stream = find_stream(tile, name);
    if (stream == nullptr || index >= stream->signed_values.size()) {
        return fallback;
    }
    return stream->signed_values[index];
}

double float_attribute_at(const PointTile& tile,
                          const std::string& name,
                          std::size_t index,
                          double fallback) {
    const AttributeValueStream* stream = find_stream(tile, name);
    if (stream == nullptr || index >= stream->float_values.size()) {
        return fallback;
    }
    return stream->float_values[index];
}

bool tile_has_attribute(const PointTile& tile, const std::string& name) {
    return tile.schema.find(name) != nullptr && find_stream(tile, name) != nullptr;
}

void collect_export_extra_attributes(
    const PointTile& tile,
    std::vector<ExportExtraAttribute>& attributes) {
    for (const AttributeDescriptor& descriptor : tile.schema.attributes) {
        if (!can_export_extra_attribute(descriptor)) {
            continue;
        }
        const auto existing = std::find_if(
            attributes.begin(),
            attributes.end(),
            [&](const ExportExtraAttribute& attribute) {
                return attribute.descriptor.name == descriptor.name;
            });
        if (existing == attributes.end()) {
            attributes.push_back(ExportExtraAttribute{descriptor});
        }
    }
}

void append_extra_attribute_value(std::vector<std::uint8_t>& bytes,
                                  const PointTile& tile,
                                  const AttributeDescriptor& descriptor,
                                  std::size_t point_index) {
    for (std::uint16_t component = 0; component < descriptor.component_count;
         ++component) {
        const AttributeValueStream* stream =
            find_stream(tile, descriptor.name, component);
        if (attribute_type_is_float(descriptor.type)) {
            double value = 0.0;
            if (stream != nullptr && point_index < stream->float_values.size()) {
                value = stream->float_values[point_index];
            }
            append_extra_float_value(bytes, descriptor.type, value);
        } else if (attribute_type_is_signed_integer(descriptor.type)) {
            std::int64_t value = 0;
            if (stream != nullptr &&
                point_index < stream->signed_values.size()) {
                value = stream->signed_values[point_index];
            }
            append_extra_signed_value(bytes, descriptor.type, value);
        } else {
            std::uint64_t value = 0;
            if (stream != nullptr &&
                point_index < stream->unsigned_values.size()) {
                value = stream->unsigned_values[point_index];
            }
            append_extra_unsigned_value(bytes, descriptor.type, value);
        }
    }
}

double metadata_float_or(const std::optional<MetadataBlock>& metadata,
                         const std::string& key,
                         double fallback) {
    if (!metadata) {
        return fallback;
    }
    const MetadataValue* value = metadata->find(key);
    if (value == nullptr) {
        return fallback;
    }
    if (value->type == MetadataValueType::Float64) {
        return value->float64_value;
    }
    if (value->type == MetadataValueType::Int64) {
        return static_cast<double>(value->int64_value);
    }
    if (value->type == MetadataValueType::UInt64) {
        return static_cast<double>(value->uint64_value);
    }
    return fallback;
}

std::uint64_t metadata_uint_or(const std::optional<MetadataBlock>& metadata,
                               const std::string& key,
                               std::uint64_t fallback) {
    if (!metadata) {
        return fallback;
    }
    const MetadataValue* value = metadata->find(key);
    if (value == nullptr) {
        return fallback;
    }
    if (value->type == MetadataValueType::UInt64) {
        return value->uint64_value;
    }
    if (value->type == MetadataValueType::Int64 && value->int64_value >= 0) {
        return static_cast<std::uint64_t>(value->int64_value);
    }
    return fallback;
}

std::uint16_t metadata_u16_or(const std::optional<MetadataBlock>& metadata,
                              const std::string& key,
                              std::uint16_t fallback) {
    const std::uint64_t value = metadata_uint_or(metadata, key, fallback);
    if (value > std::numeric_limits<std::uint16_t>::max()) {
        return fallback;
    }
    return static_cast<std::uint16_t>(value);
}

std::string metadata_string_or(const std::optional<MetadataBlock>& metadata,
                               const std::string& key,
                               const std::string& fallback) {
    if (!metadata) {
        return fallback;
    }
    const MetadataValue* value = metadata->find(key);
    if (value == nullptr || value->type != MetadataValueType::String) {
        return fallback;
    }
    return value->string_value;
}

void store_las_header_metadata(MetadataBlock& metadata,
                               const LasPublicHeader& header) {
    metadata.set_uint64("las.version_major", header.version_major);
    metadata.set_uint64("las.version_minor", header.version_minor);
    metadata.set_uint64("las.file_source_id", header.file_source_id);
    metadata.set_uint64("las.global_encoding", header.global_encoding);
    metadata.set_string("las.system_identifier", header.system_identifier);
    metadata.set_string("las.generating_software",
                        header.generating_software);
    metadata.set_uint64("las.creation_day_of_year",
                        header.file_creation_day_of_year);
    metadata.set_uint64("las.creation_year", header.file_creation_year);
    metadata.set_uint64("las.header_size", header.header_size);
    metadata.set_uint64("las.point_data_offset", header.point_data_offset);
    metadata.set_uint64("las.variable_length_record_count",
                        header.variable_length_record_count);
    metadata.set_uint64(
        "las.point_data_format",
        las_point_format_value(header.point_data_format));
    // Keep the original short key for compatibility with the first LAS
    // interop milestone.
    metadata.set_uint64(
        "las.point_format",
        las_point_format_value(header.point_data_format));
    metadata.set_uint64("las.point_data_record_length",
                        header.point_data_record_length);
    metadata.set_uint64("las.point_count", header.point_count);
    metadata.set_float64("las.scale_x", header.scale_x);
    metadata.set_float64("las.scale_y", header.scale_y);
    metadata.set_float64("las.scale_z", header.scale_z);
    metadata.set_float64("las.offset_x", header.offset_x);
    metadata.set_float64("las.offset_y", header.offset_y);
    metadata.set_float64("las.offset_z", header.offset_z);
    metadata.set_float64("las.bounds.min_x", header.min_x);
    metadata.set_float64("las.bounds.min_y", header.min_y);
    metadata.set_float64("las.bounds.min_z", header.min_z);
    metadata.set_float64("las.bounds.max_x", header.max_x);
    metadata.set_float64("las.bounds.max_y", header.max_y);
    metadata.set_float64("las.bounds.max_z", header.max_z);
    if (is_las14_header(header)) {
        metadata.set_uint64("las.waveform_data_packet_record_offset",
                            header.start_of_waveform_data_packet_record);
        metadata.set_uint64(
            "las.first_extended_variable_length_record_offset",
            header.start_of_first_extended_variable_length_record);
        metadata.set_uint64("las.extended_variable_length_record_count",
                            header.number_of_extended_variable_length_records);
        metadata.set_uint64("las.extended_point_count",
                            header.extended_number_of_point_records);
    }
}

void store_las_extra_bytes_metadata(
    MetadataBlock& metadata,
    const LasExtraBytesMetadata& extra_metadata,
    std::size_t imported_count) {
    metadata.set_uint64("las.extra_bytes.count",
                        extra_metadata.descriptors.size());
    metadata.set_uint64("las.extra_bytes.imported_count", imported_count);
    metadata.set_uint64("las.extra_bytes.total_size",
                        extra_metadata.total_extra_bytes);
    if (!extra_metadata.warning.empty()) {
        metadata.set_string("las.extra_bytes.warning",
                            extra_metadata.warning);
    }
    for (std::size_t i = 0; i < extra_metadata.descriptors.size(); ++i) {
        const LasExtraBytesDescriptor& descriptor =
            extra_metadata.descriptors[i];
        const std::string prefix =
            "las.extra_bytes." + std::to_string(i) + ".";
        metadata.set_string(prefix + "name", descriptor.name);
        metadata.set_uint64(prefix + "data_type_code",
                            descriptor.data_type_code);
        metadata.set_string(prefix + "type",
                            las_extra_bytes_type_name(descriptor.type));
        metadata.set_uint64(prefix + "component_count",
                            descriptor.component_count);
        metadata.set_uint64(prefix + "byte_size", descriptor.byte_size);
        metadata.set_bool(prefix + "supported", descriptor.supported);
        metadata.set_bool(prefix + "no_data_present",
                          descriptor.no_data_present);
        if (!descriptor.description.empty()) {
            metadata.set_string(prefix + "description",
                                descriptor.description);
        }
        for (std::size_t component = 0; component < 3U; ++component) {
            const std::string component_prefix =
                prefix + std::to_string(component) + ".";
            metadata.set_float64(component_prefix + "scale",
                                 descriptor.scale[component]);
            metadata.set_float64(component_prefix + "offset",
                                 descriptor.offset[component]);
            if (descriptor.no_data_present) {
                metadata.set_float64(component_prefix + "no_data",
                                     descriptor.no_data[component]);
            }
        }
    }
}

void add_extra_bytes_attributes(BuildPoint& point,
                                const LasPoint& las_point,
                                const LasExtraBytesMetadata& metadata) {
    std::size_t byte_offset = 0;
    for (const LasExtraBytesDescriptor& descriptor : metadata.descriptors) {
        if (descriptor.byte_size == 0) {
            continue;
        }
        if (byte_offset + descriptor.byte_size > las_point.extra_bytes.size()) {
            throw LasError("LAS Extra Bytes point payload is truncated.");
        }
        if (descriptor.supported) {
            const ExtraBytesTypeInfo info =
                extra_bytes_type_info(descriptor.data_type_code);
            for (std::uint16_t component = 0;
                 component < descriptor.component_count;
                 ++component) {
                AttributeValueStream stream;
                stream.attribute_name = descriptor.name;
                stream.component_index = component;
                stream.type = info.attribute_type;
                const std::size_t component_offset =
                    byte_offset +
                    static_cast<std::size_t>(component) *
                        info.component_size;
                if (attribute_type_is_float(info.attribute_type)) {
                    stream.float_values.push_back(read_extra_float_value(
                        las_point.extra_bytes, component_offset,
                        descriptor.type));
                } else if (attribute_type_is_signed_integer(
                               info.attribute_type)) {
                    stream.signed_values.push_back(read_extra_signed_value(
                        las_point.extra_bytes, component_offset,
                        descriptor.type));
                } else {
                    stream.unsigned_values.push_back(read_extra_unsigned_value(
                        las_point.extra_bytes, component_offset,
                        descriptor.type));
                }
                point.custom_attributes.push_back(std::move(stream));
            }
        }
        byte_offset += descriptor.byte_size;
    }
}

BuildPoint make_build_point_from_las_point(
    const LasPoint& las_point,
    const LasExtraBytesMetadata& extra_metadata,
    bool include_extra_bytes) {
    BuildPoint point;
    point.x = las_point.x;
    point.y = las_point.y;
    point.z = las_point.z;
    point.intensity = las_point.intensity;
    point.classification = las_point.classification;
    point.return_number = las_point.return_number;
    point.number_of_returns = las_point.number_of_returns;
    point.scan_angle_rank = las_point.scan_angle_rank;
    point.user_data = las_point.user_data;
    point.point_source_id = las_point.point_source_id;
    point.gps_time = las_point.gps_time;
    if (las_point.rgb) {
        point.red = (*las_point.rgb)[0];
        point.green = (*las_point.rgb)[1];
        point.blue = (*las_point.rgb)[2];
    }
    if (include_extra_bytes && extra_metadata.present) {
        add_extra_bytes_attributes(point, las_point, extra_metadata);
    }
    return point;
}

AttributeSchema make_las_import_attribute_schema(
    const LasPublicHeader& header,
    const LasExtraBytesMetadata& extra_metadata,
    bool include_extra_bytes) {
    AttributeSchema schema;
    schema.add_uint16("intensity");
    schema.add_uint8("classification");
    schema.add_uint8("return_number");
    schema.add_uint8("number_of_returns");
    schema.add_int8("scan_angle_rank");
    schema.add_uint8("user_data");
    schema.add_uint16("point_source_id");
    if (header.point_data_format == LasPointFormat::Format1 ||
        header.point_data_format == LasPointFormat::Format3) {
        schema.add_float64("gps_time");
    }
    if (header.point_data_format == LasPointFormat::Format2 ||
        header.point_data_format == LasPointFormat::Format3) {
        schema.add_uint16("red");
        schema.add_uint16("green");
        schema.add_uint16("blue");
    }
    if (include_extra_bytes) {
        for (const LasExtraBytesDescriptor& descriptor :
             extra_metadata.descriptors) {
            if (!descriptor.supported) {
                continue;
            }
            AttributeDescriptor& attribute = schema.add_attribute(
                descriptor.name,
                extra_bytes_attribute_type(descriptor),
                descriptor.component_count);
            attribute.no_data_present = descriptor.no_data_present;
            if (attribute.no_data_present) {
                attribute.no_data_f64 = descriptor.no_data[0];
            }
        }
    }
    const ValidationResult validation = validate_attribute_schema(schema);
    if (!validation.ok()) {
        throw OpxFormatError(validation);
    }
    return schema;
}

std::uint64_t estimate_las_staging_bytes(const LasPublicHeader& header,
                                         std::uint64_t point_count) noexcept {
    const std::uint64_t approximate_bytes_per_point =
        static_cast<std::uint64_t>(header.point_data_record_length) + 40U;
    if (point_count > std::numeric_limits<std::uint64_t>::max() /
                          approximate_bytes_per_point) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return point_count * approximate_bytes_per_point;
}

class ScopedLasTileDirectory {
public:
    ScopedLasTileDirectory(const std::filesystem::path& output_path,
                           const std::filesystem::path& requested_temp_dir) {
        std::filesystem::path base = requested_temp_dir;
        if (base.empty()) {
            base = output_path.parent_path();
        }
        if (base.empty()) {
            base = std::filesystem::temp_directory_path();
        }
        std::error_code create_error;
        std::filesystem::create_directories(base, create_error);
        if (create_error) {
            throw LasError("Failed to create LAS staging base directory: " +
                           base.string() + ".");
        }
        const auto stamp =
            std::chrono::steady_clock::now().time_since_epoch().count();
        for (std::uint32_t attempt = 0; attempt < 1'000U; ++attempt) {
            const std::filesystem::path candidate =
                base / ("opx-las-tiles-" + std::to_string(stamp) + "-" +
                        std::to_string(attempt));
            if (std::filesystem::create_directory(candidate)) {
                path_ = candidate;
                break;
            }
        }
        if (path_.empty()) {
            throw LasError("Failed to create a unique LAS staging directory.");
        }
    }

    ~ScopedLasTileDirectory() {
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }

    ScopedLasTileDirectory(const ScopedLasTileDirectory&) = delete;
    ScopedLasTileDirectory& operator=(const ScopedLasTileDirectory&) = delete;

    [[nodiscard]] const std::filesystem::path& path() const noexcept {
        return path_;
    }

private:
    std::filesystem::path path_;
};

StagedPointTilePayload write_staged_las_point_tile(
    const std::filesystem::path& path,
    const std::vector<BuildPoint>& points,
    const AttributeSchema& schema,
    CompressionCodec compression) {
    const PointTile tile =
        make_point_tile_for_points(points, schema, compression);
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        throw LasError("Failed to stage LAS PointTile payload.");
    }
    write_point_tile(output, tile);
    output.close();
    if (!output) {
        throw LasError("Failed while staging LAS PointTile payload.");
    }
    return StagedPointTilePayload{
        path,
        tile.point_count,
        IntVector3{tile.tile_origin.x + tile.tile_bbox_min_delta.x,
                   tile.tile_origin.y + tile.tile_bbox_min_delta.y,
                   tile.tile_origin.z + tile.tile_bbox_min_delta.z},
        IntVector3{tile.tile_origin.x + tile.tile_bbox_max_delta.x,
                   tile.tile_origin.y + tile.tile_bbox_max_delta.y,
                   tile.tile_origin.z + tile.tile_bbox_max_delta.z},
        0};
}

std::vector<StagedPointTilePayload> stage_las_point_tiles_file(
    const std::filesystem::path& input_path,
    const LasPublicHeader& header,
    const LasExtraBytesMetadata& extra_metadata,
    const LasImportOptions& options,
    const AttributeSchema& schema,
    const std::filesystem::path& staging_directory) {
    if (options.chunk_size == 0) {
        throw LasError("LAS import chunk size must be greater than zero.");
    }
    if (options.max_points_per_tile == 0) {
        throw LasError("LAS import max_points_per_tile must be greater than zero.");
    }
    const std::uint64_t point_count = effective_point_count(header);
    const std::uint64_t batch_limit_u64 =
        std::min(options.chunk_size, options.max_points_per_tile);
    if (batch_limit_u64 >
        static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max())) {
        throw LasError("LAS import chunk size is too large on this platform.");
    }
    const std::size_t batch_limit =
        static_cast<std::size_t>(batch_limit_u64);

    std::ifstream input(input_path, std::ios::binary);
    if (!input) {
        throw LasError("Failed to open LAS file for point import: " +
                       input_path.string());
    }
    input.seekg(static_cast<std::streamoff>(header.point_data_offset),
                std::ios::beg);
    if (!input) {
        throw io::BinaryIoError("Failed to seek to LAS point data.");
    }
    const std::uint16_t known_length =
        expected_record_length(header.point_data_format);
    const std::uint16_t extra_length =
        static_cast<std::uint16_t>(header.point_data_record_length -
                                   known_length);

    std::vector<StagedPointTilePayload> staged_tiles;
    const std::uint64_t expected_tiles =
        point_count / batch_limit_u64 +
        (point_count % batch_limit_u64 == 0 ? 0U : 1U);
    if (expected_tiles <=
        static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max())) {
        staged_tiles.reserve(static_cast<std::size_t>(expected_tiles));
    }
    std::vector<BuildPoint> batch;
    batch.reserve(batch_limit);
    for (std::uint64_t i = 0; i < point_count; ++i) {
        detail::poll_las_import_cancellation(options, i);
        LasPoint las_point =
            read_las_point_record(input, header.point_data_format);
        las_point.extra_bytes.resize(extra_length);
        if (extra_length != 0) {
            io::read_bytes(input,
                           las_point.extra_bytes.data(),
                           las_point.extra_bytes.size());
        }
        batch.push_back(make_build_point_from_las_point(
            las_point, extra_metadata, options.include_extra_bytes));
        if (batch.size() == batch_limit) {
            const std::uint64_t tile_index = staged_tiles.size() + 1U;
            staged_tiles.push_back(write_staged_las_point_tile(
                staging_directory /
                    ("las-point-tile-" + std::to_string(tile_index) +
                     ".opxtile"),
                batch,
                schema,
                options.point_tile_attribute_compression));
            batch.clear();
            detail::notify_las_import_progress(options, i + 1U, point_count);
        }
    }
    if (!batch.empty()) {
        const std::uint64_t tile_index = staged_tiles.size() + 1U;
        staged_tiles.push_back(write_staged_las_point_tile(
            staging_directory /
                ("las-point-tile-" + std::to_string(tile_index) +
                 ".opxtile"),
            batch,
            schema,
            options.point_tile_attribute_compression));
        detail::notify_las_import_progress(options,
                                           point_count,
                                           point_count);
    }
    return staged_tiles;
}

detail::LasSpatialStagingResult stage_las_spatial_point_tiles_file(
    const std::filesystem::path& input_path,
    const LasPublicHeader& header,
    const LasExtraBytesMetadata& extra_metadata,
    const LasImportOptions& options,
    const AttributeSchema& schema,
    const std::filesystem::path& staging_directory) {
    std::ifstream input(input_path, std::ios::binary);
    if (!input) {
        throw LasError("Failed to open LAS file for spatial point import: " +
                       input_path.string());
    }
    input.seekg(static_cast<std::streamoff>(header.point_data_offset),
                std::ios::beg);
    if (!input) {
        throw io::BinaryIoError("Failed to seek to LAS point data.");
    }
    detail::LasSpatialTileStager stager(staging_directory,
                                        header,
                                        extra_metadata,
                                        options,
                                        schema);
    const std::uint64_t point_count = effective_point_count(header);
    std::vector<std::uint8_t> record(header.point_data_record_length);
    for (std::uint64_t i = 0; i < point_count; ++i) {
        detail::poll_las_import_cancellation(options, i);
        // Keep the validated LAS bytes intact until PointTile materialization;
        // this also preserves padding and Extra Bytes exactly.
        io::read_bytes(input, record.data(), record.size());
        stager.push_raw_record(record);
    }
    detail::LasSpatialStagingResult result = stager.finish();
    if (result.point_count != point_count) {
        throw LasError("LAS spatial staging point count does not match the "
                       "header point_count.");
    }
    return result;
}

LasVlr make_vlr(std::uint16_t record_id,
                std::string description,
                std::vector<std::uint8_t> payload) {
    LasVlr vlr;
    vlr.user_id = "LASF_Projection";
    vlr.record_id = record_id;
    vlr.description = std::move(description);
    vlr.payload = std::move(payload);
    return vlr;
}

LasVlr make_wkt_vlr(const std::string& wkt) {
    return make_vlr(
        2112,
        "OGC WKT CRS",
        std::vector<std::uint8_t>(wkt.begin(), wkt.end()));
}

LasEvlr make_wkt_evlr(const std::string& wkt) {
    LasEvlr evlr;
    evlr.user_id = "LASF_Projection";
    evlr.record_id = 2112;
    evlr.description = "OGC WKT CRS";
    evlr.payload.assign(wkt.begin(), wkt.end());
    return evlr;
}

std::uint8_t las_extra_data_type_code(AttributeType type,
                                      std::uint16_t component_count) {
    if (component_count == 0 || component_count > 3) {
        return 0;
    }
    std::uint8_t base = 0;
    switch (type) {
    case AttributeType::UInt8:
        base = 1;
        break;
    case AttributeType::Int8:
        base = 2;
        break;
    case AttributeType::UInt16:
        base = 3;
        break;
    case AttributeType::Int16:
        base = 4;
        break;
    case AttributeType::UInt32:
        base = 5;
        break;
    case AttributeType::Int32:
        base = 6;
        break;
    case AttributeType::Float32:
        base = 9;
        break;
    case AttributeType::Float64:
        base = 10;
        break;
    case AttributeType::UInt64:
    case AttributeType::Int64:
        return 0;
    }
    if (component_count == 2) {
        return static_cast<std::uint8_t>(base + 10U);
    }
    if (component_count == 3) {
        return static_cast<std::uint8_t>(base + 20U);
    }
    return base;
}

void append_fixed_payload_string(std::vector<std::uint8_t>& bytes,
                                 const std::string& text,
                                 std::size_t byte_count) {
    const std::size_t copy_count = std::min(text.size(), byte_count);
    bytes.insert(bytes.end(), text.begin(),
                 text.begin() + static_cast<std::ptrdiff_t>(copy_count));
    bytes.resize(bytes.size() + (byte_count - copy_count), 0);
}

LasVlr make_extra_bytes_vlr(
    const std::vector<AttributeDescriptor>& descriptors) {
    LasVlr vlr;
    vlr.user_id = "LASF_Spec";
    vlr.record_id = 4;
    vlr.description = "LAS Extra Bytes";
    for (const AttributeDescriptor& descriptor : descriptors) {
        const std::uint8_t data_type_code =
            las_extra_data_type_code(descriptor.type,
                                     descriptor.component_count);
        if (data_type_code == 0) {
            continue;
        }
        vlr.payload.push_back(0);
        vlr.payload.push_back(0);
        vlr.payload.push_back(data_type_code);
        vlr.payload.push_back(descriptor.no_data_present ? 0x01U : 0x00U);
        append_fixed_payload_string(vlr.payload, descriptor.name, 32);
        vlr.payload.resize(vlr.payload.size() + 4U, 0);
        for (std::size_t i = 0; i < 3U; ++i) {
            append_f64(vlr.payload,
                       descriptor.no_data_present
                           ? descriptor.no_data_f64
                           : 0.0);
        }
        for (std::size_t i = 0; i < 3U; ++i) {
            append_f64(vlr.payload, 0.0);
        }
        for (std::size_t i = 0; i < 3U; ++i) {
            append_f64(vlr.payload, 0.0);
        }
        for (std::size_t i = 0; i < 3U; ++i) {
            append_f64(vlr.payload, 0.0);
        }
        for (std::size_t i = 0; i < 3U; ++i) {
            append_f64(vlr.payload,
                       i == 0
                           ? static_cast<double>(descriptor.offset)
                           : 0.0);
        }
        append_fixed_payload_string(vlr.payload, descriptor.name, 32);
    }
    return vlr;
}

std::vector<LasVlr> make_geotiff_crs_vlrs(
    std::optional<std::uint32_t> projected_epsg,
    std::optional<std::uint32_t> geographic_epsg,
    std::optional<std::uint32_t> vertical_epsg,
    const std::string& citation) {
    constexpr std::uint16_t gt_model_type_key = 1024;
    constexpr std::uint16_t gt_citation_key = 1026;
    constexpr std::uint16_t geographic_type_key = 2048;
    constexpr std::uint16_t projected_cs_key = 3072;
    constexpr std::uint16_t vertical_cs_key = 4096;
    constexpr std::uint16_t geo_ascii_params_tag = 34737;

    struct Entry {
        std::uint16_t key_id = 0;
        std::uint16_t location = 0;
        std::uint16_t count = 0;
        std::uint16_t value_offset = 0;
    };

    std::vector<Entry> entries;
    if (projected_epsg) {
        if (*projected_epsg > std::numeric_limits<std::uint16_t>::max()) {
            throw LasError("Projected EPSG code is too large for minimal "
                           "GeoTIFF GeoKey storage.");
        }
        entries.push_back(Entry{gt_model_type_key, 0, 1, 1});
        entries.push_back(Entry{projected_cs_key,
                                0,
                                1,
                                static_cast<std::uint16_t>(*projected_epsg)});
    } else if (geographic_epsg) {
        if (*geographic_epsg > std::numeric_limits<std::uint16_t>::max()) {
            throw LasError("Geographic EPSG code is too large for minimal "
                           "GeoTIFF GeoKey storage.");
        }
        entries.push_back(Entry{gt_model_type_key, 0, 1, 2});
        entries.push_back(
            Entry{geographic_type_key,
                  0,
                  1,
                  static_cast<std::uint16_t>(*geographic_epsg)});
    }
    if (vertical_epsg) {
        if (*vertical_epsg > std::numeric_limits<std::uint16_t>::max()) {
            throw LasError("Vertical EPSG code is too large for minimal "
                           "GeoTIFF GeoKey storage.");
        }
        entries.push_back(Entry{vertical_cs_key,
                                0,
                                1,
                                static_cast<std::uint16_t>(*vertical_epsg)});
    }

    std::string ascii = citation.empty() ? std::string{} : citation + "|";
    if (!ascii.empty()) {
        if (ascii.size() >
            static_cast<std::size_t>(
                std::numeric_limits<std::uint16_t>::max())) {
            throw LasError("GeoTIFF citation is too large for a LAS VLR.");
        }
        entries.push_back(Entry{gt_citation_key,
                                geo_ascii_params_tag,
                                static_cast<std::uint16_t>(ascii.size()),
                                0});
    }

    if (entries.empty()) {
        return {};
    }
    if (entries.size() >
        static_cast<std::size_t>(std::numeric_limits<std::uint16_t>::max())) {
        throw LasError("Too many GeoTIFF GeoKeys for LAS VLR.");
    }

    std::vector<std::uint8_t> key_payload;
    append_u16(key_payload, 1);
    append_u16(key_payload, 1);
    append_u16(key_payload, 0);
    append_u16(key_payload, static_cast<std::uint16_t>(entries.size()));
    for (const Entry& entry : entries) {
        append_u16(key_payload, entry.key_id);
        append_u16(key_payload, entry.location);
        append_u16(key_payload, entry.count);
        append_u16(key_payload, entry.value_offset);
    }

    std::vector<LasVlr> vlrs;
    vlrs.push_back(make_vlr(34735, "GeoTIFF GeoKeyDirectoryTag",
                            std::move(key_payload)));
    if (!ascii.empty()) {
        vlrs.push_back(make_vlr(
            34737,
            "GeoTIFF GeoAsciiParamsTag",
            std::vector<std::uint8_t>(ascii.begin(), ascii.end())));
    }
    return vlrs;
}

std::size_t checked_point_count(const PointTile& tile) {
    if (tile.point_count >
        static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max())) {
        throw LasError("PointTile point_count is too large for LAS export.");
    }
    return static_cast<std::size_t>(tile.point_count);
}

std::int64_t tile_x_at(const PointTile& tile, std::size_t index) {
    if (tile.position_delta_type == PositionDeltaType::Int32) {
        return checked_add(tile.tile_origin.x, tile.positions.x_i32[index]);
    }
    return checked_add(tile.tile_origin.x, tile.positions.x_i64[index]);
}

std::int64_t tile_y_at(const PointTile& tile, std::size_t index) {
    if (tile.position_delta_type == PositionDeltaType::Int32) {
        return checked_add(tile.tile_origin.y, tile.positions.y_i32[index]);
    }
    return checked_add(tile.tile_origin.y, tile.positions.y_i64[index]);
}

std::int64_t tile_z_at(const PointTile& tile, std::size_t index) {
    if (tile.position_delta_type == PositionDeltaType::Int32) {
        return checked_add(tile.tile_origin.z, tile.positions.z_i32[index]);
    }
    return checked_add(tile.tile_origin.z, tile.positions.z_i64[index]);
}

CrsBlock make_las_placeholder_crs() {
    CrsBlock crs;
    crs.local_engineering_crs_name = "LAS integer coordinate space";
    crs.coordinate_model.unit_name = "las_integer_unit";
    crs.coordinate_model.scale_x = RationalScale{1, 1};
    crs.coordinate_model.scale_y = RationalScale{1, 1};
    crs.coordinate_model.scale_z = RationalScale{1, 1};
    return crs;
}

} // namespace

LasError::LasError(const std::string& message)
    : std::runtime_error(message) {}

std::uint64_t estimate_las_import_memory_bytes(
    std::uint64_t point_count) noexcept {
    return estimate_las_import_memory_bytes_impl(point_count);
}

std::uint64_t las_import_memory_limit_bytes(
    std::uint64_t max_memory_mb) noexcept {
    return las_memory_limit_bytes(max_memory_mb);
}

std::string las_import_memory_guard_message(std::uint64_t estimate,
                                            std::uint64_t limit) {
    return las_memory_guard_message(estimate, limit);
}

BuildPoint build_point_from_las_point(
    const LasPoint& las_point,
    const LasExtraBytesMetadata& extra_metadata,
    bool include_extra_bytes) {
    return make_build_point_from_las_point(las_point,
                                           extra_metadata,
                                           include_extra_bytes);
}

std::uint8_t las_point_format_value(LasPointFormat format) noexcept {
    return static_cast<std::uint8_t>(format);
}

bool las_point_format_is_supported(std::uint8_t format) noexcept {
    return format <= 3U;
}

std::uint16_t las_point_record_length(LasPointFormat format) noexcept {
    return expected_record_length(format);
}

std::string las_point_format_name(LasPointFormat format) {
    switch (format) {
    case LasPointFormat::Format0:
        return "Format0";
    case LasPointFormat::Format1:
        return "Format1";
    case LasPointFormat::Format2:
        return "Format2";
    case LasPointFormat::Format3:
        return "Format3";
    case LasPointFormat::Format6:
        return "Format6";
    case LasPointFormat::Format7:
        return "Format7";
    case LasPointFormat::Format8:
        return "Format8";
    case LasPointFormat::Format9:
        return "Format9";
    case LasPointFormat::Format10:
        return "Format10";
    }
    return "Unknown";
}

bool las_vlrs_contain_copc(const std::vector<LasVlr>& vlrs) noexcept {
    constexpr std::array<char, 4> copc_user_id{'c', 'o', 'p', 'c'};
    for (const LasVlr& vlr : vlrs) {
        if (vlr.record_id != 1U) {
            continue;
        }

        std::size_t begin = 0;
        std::size_t end = vlr.user_id.size();
        while (begin < end &&
               (vlr.user_id[begin] == ' ' || vlr.user_id[begin] == '\0')) {
            ++begin;
        }
        while (end > begin &&
               (vlr.user_id[end - 1U] == ' ' ||
                vlr.user_id[end - 1U] == '\0')) {
            --end;
        }
        if (end - begin != copc_user_id.size()) {
            continue;
        }

        bool matches = true;
        for (std::size_t i = 0; i < copc_user_id.size(); ++i) {
            char value = vlr.user_id[begin + i];
            if (value >= 'A' && value <= 'Z') {
                value = static_cast<char>(value - 'A' + 'a');
            }
            if (value != copc_user_id[i]) {
                matches = false;
                break;
            }
        }
        if (matches) {
            return true;
        }
    }
    return false;
}

std::string las_import_report_to_json(const LasImportReport& report,
                                      bool pretty) {
    const std::string nl = pretty ? "\n" : "";
    const std::string i1 = pretty ? "  " : "";
    std::ostringstream out;
    out << "{" << nl;
    out << i1 << "\"crs_source\":\"" << json_escape(report.crs_source)
        << "\"," << nl;
    out << i1 << "\"imported_extra_attributes\":";
    write_json_string_array(out, report.imported_extra_attributes, pretty, i1);
    out << "," << nl;
    out << i1 << "\"imported_standard_attributes\":";
    write_json_string_array(out, report.imported_standard_attributes, pretty,
                            i1);
    out << "," << nl;
    out << i1 << "\"input_point_count\":" << report.input_point_count << ","
        << nl;
    out << i1 << "\"estimated_import_memory_bytes\":"
        << report.estimated_import_memory_bytes << "," << nl;
    out << i1 << "\"estimated_temp_storage_bytes\":"
        << report.estimated_temp_storage_bytes << "," << nl;
    out << i1 << "\"available_temp_storage_bytes\":"
        << report.available_temp_storage_bytes << "," << nl;
    out << i1 << "\"memory_guard_limit_bytes\":"
        << report.memory_guard_limit_bytes << "," << nl;
    out << i1 << "\"memory_guard_source\":\""
        << json_escape(report.memory_guard_source) << "\"," << nl;
    out << i1 << "\"streaming_status\":\""
        << json_escape(report.streaming_status) << "\"," << nl;
    out << i1 << "\"tile_strategy\":\""
        << json_escape(report.tile_strategy) << "\"," << nl;
    out << i1 << "\"chunk_size\":" << report.chunk_size << "," << nl;
    out << i1 << "\"point_tile_chunk_count\":"
        << report.point_tile_chunk_count << "," << nl;
    out << i1 << "\"spatial_grid_cells_per_axis\":"
        << report.spatial_grid_cells_per_axis << "," << nl;
    out << i1 << "\"spatial_grid_nominal_cell_count\":"
        << report.spatial_grid_nominal_cell_count << "," << nl;
    out << i1 << "\"spatial_grid_non_empty_cells\":"
        << report.spatial_grid_non_empty_cells << "," << nl;
    out << i1 << "\"output_point_count\":" << report.output_point_count
        << "," << nl;
    out << i1 << "\"point_format\":\""
        << json_escape(las_point_format_name(report.point_format)) << "\","
        << nl;
    out << i1 << "\"skipped_attributes\":";
    write_json_string_array(out, report.skipped_attributes, pretty, i1);
    out << "," << nl;
    out << i1 << "\"warnings\":";
    write_json_string_array(out, report.warnings, pretty, i1);
    out << nl << "}" << nl;
    return out.str();
}

std::string las_export_report_to_json(const LasExportReport& report,
                                      bool pretty) {
    const std::string nl = pretty ? "\n" : "";
    const std::string i1 = pretty ? "  " : "";
    std::ostringstream out;
    out << "{" << nl;
    out << i1 << "\"crs_source\":\"" << json_escape(report.crs_source)
        << "\"," << nl;
    out << i1 << "\"exported_extra_attributes\":";
    write_json_string_array(out, report.exported_extra_attributes, pretty, i1);
    out << "," << nl;
    out << i1 << "\"exported_standard_attributes\":";
    write_json_string_array(out, report.exported_standard_attributes, pretty,
                            i1);
    out << "," << nl;
    out << i1 << "\"input_point_count\":" << report.input_point_count << ","
        << nl;
    out << i1 << "\"output_point_count\":" << report.output_point_count
        << "," << nl;
    out << i1 << "\"point_format\":\""
        << json_escape(las_point_format_name(report.point_format)) << "\","
        << nl;
    out << i1 << "\"skipped_attributes\":";
    write_json_string_array(out, report.skipped_attributes, pretty, i1);
    out << "," << nl;
    out << i1 << "\"warnings\":";
    write_json_string_array(out, report.warnings, pretty, i1);
    out << nl << "}" << nl;
    return out.str();
}

void write_las_import_report_file(const std::filesystem::path& path,
                                  const LasImportReport& report) {
    const std::filesystem::path parent = path.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent);
    }
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        throw LasError("Failed to open LAS import report for writing: " +
                       path.string());
    }
    output << las_import_report_to_json(report, true);
}

void write_las_export_report_file(const std::filesystem::path& path,
                                  const LasExportReport& report) {
    const std::filesystem::path parent = path.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent);
    }
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        throw LasError("Failed to open LAS export report for writing: " +
                       path.string());
    }
    output << las_export_report_to_json(report, true);
}

LasGeoTiffKeys parse_las_geotiff_keys(const std::vector<LasVlr>& vlrs) {
    LasGeoTiffKeys keys;
    const LasVlr* key_directory =
        find_vlr(vlrs, "LASF_Projection", 34735);
    if (key_directory == nullptr) {
        return keys;
    }

    keys.present = true;
    try {
        if (key_directory->payload.size() < 8U ||
            key_directory->payload.size() % 2U != 0) {
            keys.warning = "GeoKeyDirectoryTag payload has invalid size.";
            return keys;
        }

        keys.key_directory_version =
            read_u16_from_payload(key_directory->payload, 0);
        keys.key_revision = read_u16_from_payload(key_directory->payload, 2);
        keys.minor_revision = read_u16_from_payload(key_directory->payload, 4);
        const std::uint16_t key_count =
            read_u16_from_payload(key_directory->payload, 6);
        const std::uint64_t expected_size =
            8ULL + static_cast<std::uint64_t>(key_count) * 8ULL;
        if (expected_size > key_directory->payload.size()) {
            keys.warning = "GeoKeyDirectoryTag key entries are truncated.";
            return keys;
        }

        if (const LasVlr* doubles =
                find_vlr(vlrs, "LASF_Projection", 34736)) {
            if (doubles->payload.size() % 8U != 0) {
                keys.warning = "GeoDoubleParamsTag payload has invalid size.";
                return keys;
            }
            for (std::size_t offset = 0; offset < doubles->payload.size();
                 offset += 8U) {
                keys.double_params.push_back(
                    read_f64_from_payload(doubles->payload, offset));
            }
        }
        if (const LasVlr* ascii =
                find_vlr(vlrs, "LASF_Projection", 34737)) {
            keys.ascii_params.assign(ascii->payload.begin(),
                                     ascii->payload.end());
        }

        keys.entries.reserve(key_count);
        for (std::uint16_t i = 0; i < key_count; ++i) {
            const std::size_t offset = 8U + static_cast<std::size_t>(i) * 8U;
            LasGeoTiffKeyEntry entry;
            entry.key_id = read_u16_from_payload(key_directory->payload,
                                                 offset);
            entry.tiff_tag_location = read_u16_from_payload(
                key_directory->payload, offset + 2U);
            entry.count = read_u16_from_payload(key_directory->payload,
                                                offset + 4U);
            entry.value_offset = read_u16_from_payload(key_directory->payload,
                                                       offset + 6U);
            keys.entries.push_back(entry);
            set_geokey_summary(keys, entry);
        }

        keys.valid = true;
    } catch (const std::exception& error) {
        keys.warning = error.what();
    }

    return keys;
}

LasWktMetadata parse_las_wkt_payload(const std::vector<std::uint8_t>& payload,
                                     const char* payload_name) {
    LasWktMetadata metadata;
    metadata.present = true;
    if (!is_valid_utf8(payload)) {
        metadata.warning = std::string(payload_name) +
                           " payload is not valid UTF-8.";
        return metadata;
    }

    metadata.wkt = wkt_payload_to_string(payload);
    if (metadata.wkt.empty()) {
        metadata.warning = std::string(payload_name) + " payload is empty.";
        return metadata;
    }

    metadata.authority_epsg_codes =
        detect_wkt_epsg_authorities(metadata.wkt);
    if (!metadata.authority_epsg_codes.empty()) {
        // WKT commonly includes nested geographic authorities before the
        // projected CRS authority. The last EPSG authority is the best minimal
        // signal until OPX grows a real WKT parser.
        metadata.epsg_code = metadata.authority_epsg_codes.back();
    }
    metadata.valid = true;
    return metadata;
}

LasWktMetadata parse_las_wkt_metadata(const std::vector<LasVlr>& vlrs) {
    const LasVlr* wkt_vlr = find_vlr(vlrs, "LASF_Projection", 2112);
    if (wkt_vlr == nullptr) {
        return {};
    }
    return parse_las_wkt_payload(wkt_vlr->payload, "LAS WKT VLR");
}

LasWktMetadata parse_las_wkt_metadata(const std::vector<LasVlr>& vlrs,
                                      const std::vector<LasEvlr>& evlrs) {
    LasWktMetadata metadata = parse_las_wkt_metadata(vlrs);
    if (metadata.present) {
        return metadata;
    }
    const LasEvlr* wkt_evlr = find_evlr(evlrs, "LASF_Projection", 2112);
    if (wkt_evlr == nullptr) {
        return {};
    }
    return parse_las_wkt_payload(wkt_evlr->payload, "LAS WKT EVLR");
}

LasExtraBytesMetadata parse_las_extra_bytes_metadata(
    const std::vector<LasVlr>& vlrs) {
    LasExtraBytesMetadata metadata;
    const LasVlr* extra_vlr = find_vlr(vlrs, "LASF_Spec", 4);
    if (extra_vlr == nullptr) {
        return metadata;
    }

    constexpr std::size_t descriptor_size = 192;
    metadata.present = true;
    if (extra_vlr->payload.empty()) {
        metadata.warning = "LAS Extra Bytes VLR is empty.";
        return metadata;
    }
    if (extra_vlr->payload.size() % descriptor_size != 0) {
        metadata.warning =
            "LAS Extra Bytes VLR size is not a multiple of 192 bytes; "
            "trailing bytes were ignored.";
    }

    const std::size_t descriptor_count =
        extra_vlr->payload.size() / descriptor_size;
    std::vector<std::string> used_names;
    metadata.descriptors.reserve(descriptor_count);
    for (std::size_t i = 0; i < descriptor_count; ++i) {
        const std::size_t base = i * descriptor_size;
        const std::uint8_t data_type_code = extra_vlr->payload[base + 2U];
        const std::uint8_t options = extra_vlr->payload[base + 3U];
        const ExtraBytesTypeInfo type_info =
            extra_bytes_type_info(data_type_code);

        LasExtraBytesDescriptor descriptor;
        descriptor.data_type_code = data_type_code;
        descriptor.type = type_info.type;
        descriptor.component_count = type_info.component_count;
        descriptor.byte_size = extra_bytes_type_byte_size(data_type_code);
        descriptor.name = sanitize_extra_bytes_name(
            payload_fixed_string(extra_vlr->payload, base + 4U, 32U),
            i,
            used_names);
        used_names.push_back(descriptor.name);
        descriptor.description =
            payload_fixed_string(extra_vlr->payload, base + 160U, 32U);
        descriptor.supported =
            type_info.supported && descriptor.component_count > 0 &&
            descriptor.byte_size > 0;
        descriptor.no_data_present = (options & 0x01U) != 0;
        for (std::size_t component = 0; component < 3U; ++component) {
            descriptor.no_data[component] =
                read_f64_from_payload(extra_vlr->payload,
                                      base + 40U + component * 8U);
            descriptor.scale[component] =
                read_f64_from_payload(extra_vlr->payload,
                                      base + 112U + component * 8U);
            descriptor.offset[component] =
                read_f64_from_payload(extra_vlr->payload,
                                      base + 136U + component * 8U);
        }
        metadata.total_extra_bytes = static_cast<std::uint16_t>(
            metadata.total_extra_bytes + descriptor.byte_size);
        if (descriptor.supported) {
            metadata.supported_extra_bytes = static_cast<std::uint16_t>(
                metadata.supported_extra_bytes + descriptor.byte_size);
        } else {
            append_warning(metadata.warning,
                           "Unsupported LAS Extra Bytes descriptor: " +
                               descriptor.name);
        }
        metadata.descriptors.push_back(std::move(descriptor));
    }

    metadata.valid = true;
    return metadata;
}

LasCrsMetadata extract_las_crs_metadata(const LasFile& las) {
    LasCrsMetadata metadata;
    metadata.geotiff_keys = parse_las_geotiff_keys(las.vlrs);
    metadata.wkt_metadata = parse_las_wkt_metadata(las.vlrs, las.evlrs);
    metadata.has_geotiff = metadata.geotiff_keys.present;
    metadata.has_wkt = metadata.wkt_metadata.present;
    append_warning(metadata.warning, metadata.geotiff_keys.warning);
    append_warning(metadata.warning, metadata.wkt_metadata.warning);

    if (metadata.geotiff_keys.valid &&
        metadata.geotiff_keys.projected_cs_epsg) {
        metadata.projected_epsg_code =
            *metadata.geotiff_keys.projected_cs_epsg;
        metadata.epsg_code = metadata.projected_epsg_code;
    }
    if (metadata.geotiff_keys.valid &&
        metadata.geotiff_keys.geographic_type_epsg) {
        metadata.geographic_epsg_code =
            *metadata.geotiff_keys.geographic_type_epsg;
        if (!metadata.epsg_code) {
            metadata.epsg_code = metadata.geographic_epsg_code;
        }
    }
    if (metadata.geotiff_keys.valid &&
        metadata.geotiff_keys.vertical_cs_epsg) {
        metadata.vertical_epsg_code =
            *metadata.geotiff_keys.vertical_cs_epsg;
    }

    if (metadata.geotiff_keys.valid &&
        metadata.geotiff_keys.projected_citation) {
        metadata.citation = *metadata.geotiff_keys.projected_citation;
    } else if (metadata.geotiff_keys.valid &&
               metadata.geotiff_keys.geographic_citation) {
        metadata.citation = *metadata.geotiff_keys.geographic_citation;
    } else if (metadata.geotiff_keys.valid &&
               metadata.geotiff_keys.citation) {
        metadata.citation = *metadata.geotiff_keys.citation;
    } else if (metadata.geotiff_keys.valid &&
               metadata.geotiff_keys.vertical_citation) {
        metadata.citation = *metadata.geotiff_keys.vertical_citation;
    }

    if (metadata.wkt_metadata.valid && metadata.wkt_metadata.epsg_code) {
        metadata.epsg_code = metadata.wkt_metadata.epsg_code;
    }
    return metadata;
}

LasHeaderMetadata extract_las_header_metadata(
    const LasPublicHeader& header) {
    LasHeaderMetadata metadata;
    metadata.file_source_id = header.file_source_id;
    metadata.global_encoding = header.global_encoding;
    metadata.system_identifier = header.system_identifier;
    metadata.generating_software = header.generating_software;
    metadata.creation_day_of_year = header.file_creation_day_of_year;
    metadata.creation_year = header.file_creation_year;
    metadata.header_size = header.header_size;
    metadata.point_data_offset = header.point_data_offset;
    metadata.variable_length_record_count = header.variable_length_record_count;
    metadata.point_data_format = header.point_data_format;
    metadata.point_data_record_length = header.point_data_record_length;
    metadata.point_count = header.point_count;
    metadata.start_of_waveform_data_packet_record =
        header.start_of_waveform_data_packet_record;
    metadata.start_of_first_extended_variable_length_record =
        header.start_of_first_extended_variable_length_record;
    metadata.number_of_extended_variable_length_records =
        header.number_of_extended_variable_length_records;
    metadata.extended_number_of_point_records =
        header.extended_number_of_point_records;
    metadata.extended_number_of_points_by_return =
        header.extended_number_of_points_by_return;
    metadata.scale_x = header.scale_x;
    metadata.scale_y = header.scale_y;
    metadata.scale_z = header.scale_z;
    metadata.offset_x = header.offset_x;
    metadata.offset_y = header.offset_y;
    metadata.offset_z = header.offset_z;
    metadata.min_x = header.min_x;
    metadata.min_y = header.min_y;
    metadata.min_z = header.min_z;
    metadata.max_x = header.max_x;
    metadata.max_y = header.max_y;
    metadata.max_z = header.max_z;
    return metadata;
}

void validate_las_header(const LasPublicHeader& header,
                         std::uint64_t file_size) {
    if (header.version_major != kSupportedLasVersionMajor ||
        (header.version_minor != kSupportedLasVersionMinor &&
         header.version_minor != kSupportedLas14VersionMinor)) {
        throw LasError("Only LAS versions 1.2 and 1.4 are supported.");
    }
    if (!las_point_format_is_supported(
            las_point_format_value(header.point_data_format))) {
        if (is_recognized_las14_point_format(
                las_point_format_value(header.point_data_format))) {
            throw LasError("LAS 1.4 point formats 6-10 are recognized but "
                           "not yet supported.");
        }
        throw LasError("Unsupported LAS point data format.");
    }
    const std::uint16_t minimum_header_size =
        header.version_minor == kSupportedLas14VersionMinor ? kLas14HeaderSize
                                                            : kLas12HeaderSize;
    if (header.header_size < minimum_header_size) {
        throw LasError("LAS header_size is smaller than the supported "
                       "version's fixed header size.");
    }
    if (header.point_data_offset < header.header_size) {
        throw LasError("LAS point_data_offset is before the header end.");
    }

    const std::uint16_t minimum_record_length =
        expected_record_length(header.point_data_format);
    if (header.point_data_record_length < minimum_record_length) {
        throw LasError("LAS point_data_record_length is too small for the "
                       "point format.");
    }

    if (file_size != 0) {
        if (header.point_data_offset > file_size) {
            throw LasError("LAS point_data_offset is beyond EOF.");
        }
        const std::uint64_t bytes_per_point =
            header.point_data_record_length;
        const std::uint64_t point_count = effective_point_count(header);
        if (point_count != 0 &&
            bytes_per_point >
                (std::numeric_limits<std::uint64_t>::max() -
                 header.point_data_offset) /
                    point_count) {
            throw LasError("LAS point data byte size overflows uint64.");
        }
        const std::uint64_t end = header.point_data_offset +
                                  bytes_per_point * point_count;
        if (end > file_size) {
            throw LasError("LAS point data is truncated.");
        }
        if (is_las14_header(header) &&
            header.number_of_extended_variable_length_records != 0) {
            if (header.start_of_first_extended_variable_length_record == 0) {
                throw LasError("LAS 1.4 EVLR count is non-zero but the first "
                               "EVLR offset is zero.");
            }
            if (header.start_of_first_extended_variable_length_record < end) {
                throw LasError("LAS 1.4 first EVLR offset overlaps point "
                               "data.");
            }
            if (header.start_of_first_extended_variable_length_record >
                file_size) {
                throw LasError("LAS 1.4 first EVLR offset is beyond EOF.");
            }
        }
    }
}

void validate_las_file(const LasFile& las) {
    validate_las_header(las.header);
    if (las.points.size() != effective_point_count(las.header)) {
        throw LasError("LAS header point_count does not match point vector.");
    }
    if (is_las14_header(las.header) &&
        las.evlrs.size() !=
            las.header.number_of_extended_variable_length_records) {
        throw LasError("LAS header EVLR count does not match EVLR vector.");
    }
}

LasPublicHeader read_las_header(std::istream& input,
                                std::uint64_t file_size) {
    std::array<char, 4> signature{};
    io::read_bytes(input, signature.data(), signature.size());
    if (!std::equal(signature.begin(), signature.end(), kLasFileSignature)) {
        throw LasError("LAS file signature must be \"LASF\".");
    }

    LasPublicHeader header;
    header.file_source_id = io::read_u16_le(input);
    header.global_encoding = io::read_u16_le(input);
    io::read_bytes(input, header.project_id.data(), header.project_id.size());
    header.version_major = read_u8(input);
    header.version_minor = read_u8(input);
    header.system_identifier = read_fixed_string(input, 32);
    header.generating_software = read_fixed_string(input, 32);
    header.file_creation_day_of_year = io::read_u16_le(input);
    header.file_creation_year = io::read_u16_le(input);
    header.header_size = io::read_u16_le(input);
    header.point_data_offset = io::read_u32_le(input);
    header.variable_length_record_count = io::read_u32_le(input);

    const std::uint8_t raw_format = read_u8(input);
    if ((raw_format & 0x80U) != 0) {
        throw LasError("LAZ/LASzip compressed LAS point data is not "
                       "supported.");
    }
    if (!las_point_format_is_supported(raw_format)) {
        if (is_recognized_las14_point_format(raw_format)) {
            throw LasError("LAS 1.4 point formats 6-10 are recognized but "
                           "not yet supported.");
        }
        throw LasError("Only LAS point formats 0, 1, 2 and 3 are "
                       "supported.");
    }
    header.point_data_format = static_cast<LasPointFormat>(raw_format);
    header.point_data_record_length = io::read_u16_le(input);
    header.point_count = io::read_u32_le(input);
    for (std::uint32_t& count : header.points_by_return) {
        count = io::read_u32_le(input);
    }
    header.scale_x = io::read_f64_le(input);
    header.scale_y = io::read_f64_le(input);
    header.scale_z = io::read_f64_le(input);
    header.offset_x = io::read_f64_le(input);
    header.offset_y = io::read_f64_le(input);
    header.offset_z = io::read_f64_le(input);
    header.max_x = io::read_f64_le(input);
    header.min_x = io::read_f64_le(input);
    header.max_y = io::read_f64_le(input);
    header.min_y = io::read_f64_le(input);
    header.max_z = io::read_f64_le(input);
    header.min_z = io::read_f64_le(input);

    if (header.version_major == kSupportedLasVersionMajor &&
        header.version_minor == kSupportedLas14VersionMinor) {
        if (header.header_size < kLas14HeaderSize) {
            throw LasError("LAS 1.4 header_size is smaller than 375 bytes.");
        }
        header.start_of_waveform_data_packet_record =
            io::read_u64_le(input);
        header.start_of_first_extended_variable_length_record =
            io::read_u64_le(input);
        header.number_of_extended_variable_length_records =
            io::read_u32_le(input);
        header.extended_number_of_point_records = io::read_u64_le(input);
        for (std::uint64_t& count :
             header.extended_number_of_points_by_return) {
            count = io::read_u64_le(input);
        }
    }

    validate_las_header(header, file_size);
    return header;
}

LasFile read_las_metadata_impl(std::istream& input,
                               std::uint64_t file_size,
                               bool include_projection_evlrs) {
    LasFile las;
    las.header = read_las_header(input, file_size);

    const std::uint16_t parsed_size = parsed_header_size(las.header);
    if (las.header.header_size > parsed_size) {
        skip_bytes(input, las.header.header_size - parsed_size);
    }

    std::uint64_t current_offset = las.header.header_size;
    las.vlrs.reserve(las.header.variable_length_record_count);
    for (std::uint32_t i = 0; i < las.header.variable_length_record_count;
         ++i) {
        LasVlr vlr =
            read_las_vlr(input, current_offset, las.header.point_data_offset);
        current_offset += vlr_serialized_size(vlr);
        las.vlrs.push_back(std::move(vlr));
    }
    if (current_offset > las.header.point_data_offset) {
        throw LasError("LAS VLR records exceed point_data_offset.");
    }

    if (include_projection_evlrs &&
        is_las14_header(las.header) &&
        las.header.number_of_extended_variable_length_records != 0) {
        current_offset =
            las.header.start_of_first_extended_variable_length_record;
        input.seekg(static_cast<std::streamoff>(current_offset),
                    std::ios::beg);
        if (!input) {
            throw io::BinaryIoError("Failed to seek to LAS EVLR data.");
        }
        constexpr std::uint64_t evlr_header_size = 60;
        for (std::uint32_t i = 0;
             i < las.header.number_of_extended_variable_length_records; ++i) {
            if (file_size != 0 &&
                (current_offset > file_size ||
                 file_size - current_offset < evlr_header_size)) {
                throw LasError("LAS EVLR header is truncated.");
            }

            LasEvlr evlr;
            evlr.reserved = io::read_u16_le(input);
            evlr.user_id = read_fixed_string(input, 16);
            evlr.record_id = io::read_u16_le(input);
            const std::uint64_t payload_size = io::read_u64_le(input);
            evlr.description = read_fixed_string(input, 32);
            if (file_size != 0 &&
                file_size - current_offset - evlr_header_size < payload_size) {
                throw LasError("LAS EVLR payload is truncated.");
            }

            if (is_projection_wkt_record(evlr.user_id, evlr.record_id)) {
                if (payload_size >
                    static_cast<std::uint64_t>(
                        std::numeric_limits<std::size_t>::max())) {
                    throw LasError("LAS WKT EVLR payload is too large to "
                                   "read.");
                }
                evlr.payload.resize(static_cast<std::size_t>(payload_size));
                if (!evlr.payload.empty()) {
                    io::read_bytes(input, evlr.payload.data(),
                                   evlr.payload.size());
                }
                las.evlrs.push_back(std::move(evlr));
            } else {
                skip_bytes(input, payload_size);
            }

            current_offset = checked_add_u64(
                checked_add_u64(current_offset, evlr_header_size),
                payload_size);
        }
    }

    return las;
}

LasFile read_las_metadata(std::istream& input, std::uint64_t file_size) {
    return read_las_metadata_impl(input, file_size, true);
}

LasFile read_las_metadata_file(const std::filesystem::path& path) {
    const std::uint64_t file_size =
        static_cast<std::uint64_t>(std::filesystem::file_size(path));
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw LasError("Failed to open LAS file for reading: " +
                       path.string());
    }
    return read_las_metadata(input, file_size);
}

LasFile read_las_import_preflight_metadata_file(
    const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw LasError("Failed to open LAS file for reading: " +
                       path.string());
    }
    // Import preflight intentionally avoids point records and EVLR payloads.
    // It is used only for count/format/memory guard diagnostics before the
    // compatibility importer loads point data.
    return read_las_metadata_impl(input, 0, false);
}

std::vector<LasEvlrHeaderSummary> read_las_evlr_header_summaries_file(
    const std::filesystem::path& path,
    const LasPublicHeader& header) {
    std::vector<LasEvlrHeaderSummary> summaries;
    if (!is_las14_header(header) ||
        header.number_of_extended_variable_length_records == 0) {
        return summaries;
    }

    const std::uint64_t file_size =
        static_cast<std::uint64_t>(std::filesystem::file_size(path));
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw LasError("Failed to open LAS file for EVLR summaries: " +
                       path.string());
    }

    std::uint64_t current_offset =
        header.start_of_first_extended_variable_length_record;
    input.seekg(static_cast<std::streamoff>(current_offset), std::ios::beg);
    if (!input) {
        throw io::BinaryIoError("Failed to seek to LAS EVLR summaries.");
    }

    constexpr std::uint64_t evlr_header_size = 60;
    summaries.reserve(header.number_of_extended_variable_length_records);
    for (std::uint32_t i = 0;
         i < header.number_of_extended_variable_length_records;
         ++i) {
        if (current_offset > file_size ||
            file_size - current_offset < evlr_header_size) {
            throw LasError("LAS EVLR header is truncated.");
        }

        (void)io::read_u16_le(input);
        LasEvlrHeaderSummary summary;
        summary.user_id = read_fixed_string(input, 16);
        summary.record_id = io::read_u16_le(input);
        summary.payload_size = io::read_u64_le(input);
        summary.description = read_fixed_string(input, 32);
        if (file_size - current_offset - evlr_header_size <
            summary.payload_size) {
            throw LasError("LAS EVLR payload is truncated.");
        }
        skip_bytes(input, summary.payload_size);
        current_offset =
            checked_add_u64(checked_add_u64(current_offset,
                                            evlr_header_size),
                            summary.payload_size);
        summaries.push_back(std::move(summary));
    }
    return summaries;
}

LasFile read_las(std::istream& input, std::uint64_t file_size) {
    LasFile las = read_las_metadata_impl(input, file_size, false);

    input.seekg(static_cast<std::streamoff>(las.header.point_data_offset),
                std::ios::beg);
    if (!input) {
        throw io::BinaryIoError("Failed to seek to LAS point data.");
    }

    const std::uint64_t point_count = effective_point_count(las.header);
    if (point_count >
        static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max())) {
        throw LasError("LAS point_count is too large to read.");
    }
    las.points.reserve(static_cast<std::size_t>(point_count));
    const std::uint16_t known_length =
        expected_record_length(las.header.point_data_format);
    const std::uint16_t extra_length =
        static_cast<std::uint16_t>(las.header.point_data_record_length -
                                   known_length);
    for (std::uint64_t i = 0; i < point_count; ++i) {
        LasPoint point =
            read_las_point_record(input, las.header.point_data_format);
        point.extra_bytes.resize(extra_length);
        if (extra_length != 0) {
            io::read_bytes(input, point.extra_bytes.data(),
                           point.extra_bytes.size());
        }
        las.points.push_back(std::move(point));
    }
    if (is_las14_header(las.header) &&
        las.header.number_of_extended_variable_length_records != 0) {
        std::uint64_t current_offset =
            las.header.start_of_first_extended_variable_length_record;
        input.seekg(static_cast<std::streamoff>(current_offset),
                    std::ios::beg);
        if (!input) {
            throw io::BinaryIoError("Failed to seek to LAS EVLR data.");
        }
        las.evlrs.reserve(
            las.header.number_of_extended_variable_length_records);
        for (std::uint32_t i = 0;
             i < las.header.number_of_extended_variable_length_records; ++i) {
            LasEvlr evlr = read_las_evlr(input, current_offset, file_size);
            current_offset += evlr_serialized_size(evlr);
            las.evlrs.push_back(std::move(evlr));
        }
    }
    return las;
}

LasFile read_las_file(const std::filesystem::path& path) {
    const std::uint64_t file_size =
        static_cast<std::uint64_t>(std::filesystem::file_size(path));
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw LasError("Failed to open LAS file for reading: " +
                       path.string());
    }
    return read_las(input, file_size);
}

namespace detail {

void write_las_header_record(std::ostream& output,
                             const LasPublicHeader& header) {
    write_las_header(output, header);
}

void write_las_vlr_record(std::ostream& output, const LasVlr& vlr) {
    write_las_vlr(output, vlr);
}

void write_las_point_record_with_extra(std::ostream& output,
                                       const LasPoint& point,
                                       LasPointFormat format,
                                       std::uint16_t extra_record_length) {
    const std::uint16_t base_record_length = las_point_record_length(format);
    if (extra_record_length < base_record_length) {
        throw LasError("LAS point record length is smaller than the base "
                       "point format length.");
    }
    const std::uint16_t extra_payload_length =
        static_cast<std::uint16_t>(extra_record_length - base_record_length);
    if (point.extra_bytes.size() > extra_payload_length) {
        throw LasError("LAS point Extra Bytes exceed point record length.");
    }

    write_las_point_record(output, point, format);
    if (!point.extra_bytes.empty()) {
        io::write_bytes(output, point.extra_bytes.data(),
                        point.extra_bytes.size());
    }
    const std::array<char, 8> zero_padding{};
    std::size_t remaining = extra_payload_length - point.extra_bytes.size();
    while (remaining != 0) {
        const std::size_t chunk = std::min(remaining, zero_padding.size());
        io::write_bytes(output, zero_padding.data(), chunk);
        remaining -= chunk;
    }
}

} // namespace detail

void write_las(std::ostream& output, const LasFile& las) {
    LasFile copy = las;
    if (copy.header.point_data_format != LasPointFormat::Format0 &&
        copy.header.point_data_format != LasPointFormat::Format3) {
        throw LasError("LAS writer currently supports point formats 0 and 3.");
    }
    update_header_from_points(copy);
    validate_las_file(copy);

    write_las_header(output, copy.header);
    for (const LasVlr& vlr : copy.vlrs) {
        write_las_vlr(output, vlr);
    }
    for (const LasPoint& point : copy.points) {
        write_las_point_record(output, point, copy.header.point_data_format);
        const std::uint16_t base_record_length =
            las_point_record_length(copy.header.point_data_format);
        const std::uint16_t extra_record_length =
            static_cast<std::uint16_t>(copy.header.point_data_record_length -
                                       base_record_length);
        if (point.extra_bytes.size() > extra_record_length) {
            throw LasError("LAS point Extra Bytes exceed point record length.");
        }
        if (!point.extra_bytes.empty()) {
            io::write_bytes(output, point.extra_bytes.data(),
                            point.extra_bytes.size());
        }
        const std::array<char, 8> zero_padding{};
        std::size_t remaining = extra_record_length - point.extra_bytes.size();
        while (remaining != 0) {
            const std::size_t chunk = std::min(remaining,
                                               zero_padding.size());
            io::write_bytes(output, zero_padding.data(), chunk);
            remaining -= chunk;
        }
    }
    for (const LasEvlr& evlr : copy.evlrs) {
        write_las_evlr(output, evlr);
    }
}

void write_las_file(const std::filesystem::path& path, const LasFile& las) {
    const std::filesystem::path parent = path.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent);
    }
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        throw LasError("Failed to open LAS file for writing: " +
                       path.string());
    }
    write_las(output, las);
}

namespace detail {

AttributeSchema make_las_staging_attribute_schema(
    const LasPublicHeader& header,
    const LasExtraBytesMetadata& extra_metadata,
    bool include_extra_bytes) {
    return make_las_import_attribute_schema(header,
                                            extra_metadata,
                                            include_extra_bytes);
}

StagedPointTilePayload write_las_staged_point_tile(
    const std::filesystem::path& path,
    const std::vector<BuildPoint>& points,
    const AttributeSchema& schema,
    CompressionCodec compression) {
    return write_staged_las_point_tile(path, points, schema, compression);
}

namespace {

struct LasRawBounds {
    std::int64_t min_x = 0;
    std::int64_t min_y = 0;
    std::int64_t min_z = 0;
    std::int64_t max_x = 0;
    std::int64_t max_y = 0;
    std::int64_t max_z = 0;
};

std::pair<std::int64_t, std::int64_t> las_raw_axis_bounds(
    double world_min,
    double world_max,
    double scale,
    double offset) {
    if (!std::isfinite(world_min) || !std::isfinite(world_max) ||
        !std::isfinite(scale) || !std::isfinite(offset) || scale == 0.0) {
        throw LasError(
            "LAS spatial staging requires finite bounds, scale, and offset.");
    }
    const long double first =
        (static_cast<long double>(world_min) - offset) / scale;
    const long double second =
        (static_cast<long double>(world_max) - offset) / scale;
    const long double lower = std::floor(std::min(first, second)) - 2.0L;
    const long double upper = std::ceil(std::max(first, second)) + 2.0L;
    const long double int32_min =
        std::numeric_limits<std::int32_t>::min();
    const long double int32_max =
        std::numeric_limits<std::int32_t>::max();
    return {
        static_cast<std::int64_t>(std::clamp(lower, int32_min, int32_max)),
        static_cast<std::int64_t>(std::clamp(upper, int32_min, int32_max))};
}

LasRawBounds las_raw_bounds(const LasPublicHeader& header) {
    const auto x = las_raw_axis_bounds(header.min_x,
                                       header.max_x,
                                       header.scale_x,
                                       header.offset_x);
    const auto y = las_raw_axis_bounds(header.min_y,
                                       header.max_y,
                                       header.scale_y,
                                       header.offset_y);
    const auto z = las_raw_axis_bounds(header.min_z,
                                       header.max_z,
                                       header.scale_z,
                                       header.offset_z);
    return LasRawBounds{x.first, y.first, z.first,
                        x.second, y.second, z.second};
}

std::uint32_t las_spatial_grid_axis(const LasImportOptions& options,
                                    std::uint64_t point_count) {
    if (options.tiling_mode == TilingMode::FixedGrid) {
        return std::max<std::uint32_t>(options.tiles_per_axis, 1U);
    }
    const std::uint64_t tile_capacity =
        std::max<std::uint64_t>(options.max_points_per_tile, 1U);
    const std::uint64_t desired_tiles =
        point_count / tile_capacity +
        (point_count % tile_capacity == 0 ? 0U : 1U);
    std::uint32_t maximum_axis = 1U;
    const std::uint32_t capped_depth =
        std::min<std::uint32_t>(options.max_octree_depth, 10U);
    for (std::uint32_t depth = 0; depth < capped_depth; ++depth) {
        maximum_axis *= 2U;
    }
    std::uint32_t axis = 1U;
    while (axis < maximum_axis) {
        const std::uint64_t cube = static_cast<std::uint64_t>(axis) * axis *
                                   axis;
        if (cube >= std::max<std::uint64_t>(desired_tiles, 1U)) {
            break;
        }
        ++axis;
    }
    return axis;
}

std::uint64_t checked_las_grid_cell_count(std::uint32_t cells_per_axis) {
    const std::uint64_t axis = cells_per_axis;
    if (axis != 0 && axis >
            std::numeric_limits<std::uint64_t>::max() / axis) {
        throw LasError("LAS spatial staging grid dimensions overflow uint64.");
    }
    const std::uint64_t plane = axis * axis;
    if (axis != 0 && plane >
            std::numeric_limits<std::uint64_t>::max() / axis) {
        throw LasError("LAS spatial staging grid dimensions overflow uint64.");
    }
    return plane * axis;
}

std::uint32_t las_cell_coordinate(std::int64_t value,
                                  std::int64_t minimum,
                                  std::int64_t maximum,
                                  std::uint32_t cells_per_axis) {
    if (cells_per_axis <= 1U || minimum >= maximum) {
        return 0;
    }
    if (value <= minimum) {
        return 0;
    }
    if (value >= maximum) {
        return cells_per_axis - 1U;
    }
    const std::uint64_t width =
        static_cast<std::uint64_t>(maximum - minimum) + 1U;
    const std::uint64_t axis = cells_per_axis;
    const std::uint64_t cell_size =
        std::max<std::uint64_t>((width + axis - 1U) / axis, 1U);
    const std::uint64_t delta =
        static_cast<std::uint64_t>(value - minimum);
    return static_cast<std::uint32_t>(std::min<std::uint64_t>(
        delta / cell_size, cells_per_axis - 1U));
}

std::uint64_t las_cell_index(const LasPoint& point,
                             const LasRawBounds& bounds,
                             std::uint32_t cells_per_axis) {
    const std::uint64_t x = las_cell_coordinate(point.x,
                                                bounds.min_x,
                                                bounds.max_x,
                                                cells_per_axis);
    const std::uint64_t y = las_cell_coordinate(point.y,
                                                bounds.min_y,
                                                bounds.max_y,
                                                cells_per_axis);
    const std::uint64_t z = las_cell_coordinate(point.z,
                                                bounds.min_z,
                                                bounds.max_z,
                                                cells_per_axis);
    const std::uint64_t axis = cells_per_axis;
    return z * axis * axis + y * axis + x;
}

struct LasSpatialCell {
    std::filesystem::path path;
    std::uint64_t point_count = 0;
};

} // namespace

struct LasSpatialTileStager::Impl {
    struct OpenCellOutput {
        // The buffer must outlive the stream; members are destroyed in reverse
        // declaration order after the stream has flushed.
        std::vector<char> buffer;
        std::ofstream stream;
        std::uint64_t last_used = 0;
    };

    Impl(const std::filesystem::path& staging_directory_value,
         const LasPublicHeader& header_value,
         const LasExtraBytesMetadata& extra_metadata_value,
         const LasImportOptions& options_value,
         const AttributeSchema& schema_value)
        : staging_directory(staging_directory_value),
          header(header_value),
          extra_metadata(extra_metadata_value),
          options(options_value),
          schema(schema_value),
          bounds(las_raw_bounds(header_value)),
          cells_per_axis(las_spatial_grid_axis(
              options_value, effective_point_count(header_value))) {
        const std::uint64_t limit =
            std::min(options.chunk_size, options.max_points_per_tile);
        if (limit == 0 ||
            limit > static_cast<std::uint64_t>(
                        std::numeric_limits<std::size_t>::max())) {
            throw LasError("LAS spatial staging chunk size is invalid.");
        }
        batch_limit = static_cast<std::size_t>(limit);
        nominal_cell_count = checked_las_grid_cell_count(cells_per_axis);
        const std::size_t bucket_capacity = static_cast<std::size_t>(
            std::min<std::uint64_t>(batch_limit, nominal_cell_count));
        buckets.reserve(bucket_capacity);
        raw_buckets.reserve(bucket_capacity);
    }

    static void close_output(std::ofstream& stream) {
        stream.flush();
        if (!stream) {
            throw LasError("Failed to flush staged LAS spatial cell.");
        }
        stream.close();
    }

    std::ofstream& cell_output(std::uint64_t cell_index,
                               LasSpatialCell& cell) {
        auto found = open_outputs.find(cell_index);
        if (found != open_outputs.end()) {
            found->second.last_used = ++output_access_counter;
            return found->second.stream;
        }
        if (open_outputs.size() >= kMaxOpenCellOutputs) {
            const auto oldest = std::min_element(
                open_outputs.begin(),
                open_outputs.end(),
                [](const auto& left, const auto& right) {
                    return left.second.last_used < right.second.last_used;
                });
            close_output(oldest->second.stream);
            open_outputs.erase(oldest);
        }
        OpenCellOutput output;
        output.buffer.resize(kCellStreamBufferBytes);
        output.stream.rdbuf()->pubsetbuf(
            output.buffer.data(),
            static_cast<std::streamsize>(output.buffer.size()));
        output.stream.open(cell.path, std::ios::binary | std::ios::app);
        if (!output.stream) {
            throw LasError("Failed to open staged LAS spatial cell.");
        }
        output.last_used = ++output_access_counter;
        const auto inserted = open_outputs.emplace(cell_index,
                                                   std::move(output));
        return inserted.first->second.stream;
    }

    void close_outputs() {
        for (auto& [cell_index, output] : open_outputs) {
            (void)cell_index;
            close_output(output.stream);
        }
        open_outputs.clear();
    }

    void push(LasPoint point) {
        if (raw_record_mode) {
            throw LasError(
                "Cannot mix decoded and raw LAS spatial staging records.");
        }
        poll_las_import_cancellation(options, point_count);
        const std::uint64_t cell =
            las_cell_index(point, bounds, cells_per_axis);
        buckets[cell].push_back(std::move(point));
        ++buffered_points;
        ++point_count;
        if (buffered_points >= batch_limit) {
            flush_buckets();
        }
    }

    static std::int32_t raw_i32(const std::vector<std::uint8_t>& record,
                                std::size_t offset) {
        const std::uint32_t value =
            static_cast<std::uint32_t>(record[offset]) |
            (static_cast<std::uint32_t>(record[offset + 1U]) << 8U) |
            (static_cast<std::uint32_t>(record[offset + 2U]) << 16U) |
            (static_cast<std::uint32_t>(record[offset + 3U]) << 24U);
        return std::bit_cast<std::int32_t>(value);
    }

    void push_raw_record(const std::vector<std::uint8_t>& record) {
        if (point_count != 0 && !raw_record_mode) {
            throw LasError(
                "Cannot mix decoded and raw LAS spatial staging records.");
        }
        if (record.size() != header.point_data_record_length ||
            record.size() < 12U) {
            throw LasError("Raw LAS spatial staging record has invalid size.");
        }
        raw_record_mode = true;
        poll_las_import_cancellation(options, point_count);
        LasPoint coordinate_point;
        coordinate_point.x = raw_i32(record, 0U);
        coordinate_point.y = raw_i32(record, 4U);
        coordinate_point.z = raw_i32(record, 8U);
        const std::uint64_t cell =
            las_cell_index(coordinate_point, bounds, cells_per_axis);
        std::vector<std::uint8_t>& bucket = raw_buckets[cell];
        bucket.insert(bucket.end(), record.begin(), record.end());
        ++raw_buffered_points;
        ++point_count;
        if (raw_buffered_points >= batch_limit) {
            flush_raw_buckets();
        }
    }

    void flush_buckets() {
        if (buffered_points == 0) {
            return;
        }
        for (auto& [cell_index, points] : buckets) {
            LasSpatialCell& cell = cells[cell_index];
            if (cell.path.empty()) {
                cell.path = staging_directory /
                    ("las-cell-" + std::to_string(cell_index) +
                     ".opxlaspoints");
            }
            std::ofstream& output = cell_output(cell_index, cell);
            for (const LasPoint& point : points) {
                write_las_point_record_with_extra(
                    output,
                    point,
                    header.point_data_format,
                    header.point_data_record_length);
            }
            if (!output) {
                throw LasError("Failed to write staged LAS spatial cell.");
            }
            cell.point_count += static_cast<std::uint64_t>(points.size());
        }
        buckets.clear();
        buffered_points = 0;
        notify_las_import_progress(options, point_count, total_point_count);
    }

    void flush_raw_buckets() {
        if (raw_buffered_points == 0) {
            return;
        }
        const std::size_t record_size = header.point_data_record_length;
        if (record_size == 0U) {
            throw LasError("Raw LAS spatial staging record size is zero.");
        }
        for (auto& [cell_index, bytes] : raw_buckets) {
            if (bytes.size() % record_size != 0U) {
                throw LasError(
                    "Raw LAS spatial staging bucket is misaligned.");
            }
            LasSpatialCell& cell = cells[cell_index];
            if (cell.path.empty()) {
                cell.path = staging_directory /
                    ("las-cell-" + std::to_string(cell_index) +
                     ".opxlaspoints");
            }
            std::ofstream& output = cell_output(cell_index, cell);
            io::write_bytes(output, bytes.data(), bytes.size());
            cell.point_count +=
                static_cast<std::uint64_t>(bytes.size() / record_size);
        }
        raw_buckets.clear();
        raw_buffered_points = 0;
        notify_las_import_progress(options, point_count, total_point_count);
    }

    LasSpatialStagingResult finish() {
        if (finished) {
            throw LasError("LAS spatial staging was already finalized.");
        }
        finished = true;
        flush_buckets();
        flush_raw_buckets();
        close_outputs();

        LasSpatialStagingResult result;
        result.point_count = point_count;
        result.cells_per_axis = cells_per_axis;
        result.nominal_cell_count = nominal_cell_count;
        result.non_empty_cell_count = cells.size();
        const std::uint64_t tile_limit = options.max_points_per_tile;
        if (tile_limit == 0 ||
            tile_limit > static_cast<std::uint64_t>(
                             std::numeric_limits<std::size_t>::max())) {
            throw LasError("LAS PointTile size is invalid on this platform.");
        }
        const std::uint16_t base_length =
            las_point_record_length(header.point_data_format);
        const std::size_t extra_length =
            header.point_data_record_length - base_length;
        for (const auto& [cell_index, cell] : cells) {
            (void)cell_index;
            poll_las_import_cancellation(options,
                                         result.staged_tiles.size(),
                                         true);
            std::vector<char> input_buffer(kCellStreamBufferBytes);
            std::ifstream input;
            input.rdbuf()->pubsetbuf(
                input_buffer.data(),
                static_cast<std::streamsize>(input_buffer.size()));
            input.open(cell.path, std::ios::binary);
            if (!input) {
                throw LasError("Failed to read staged LAS spatial cell.");
            }
            std::uint64_t remaining = cell.point_count;
            while (remaining != 0) {
                const std::uint64_t take = std::min(remaining, tile_limit);
                std::vector<BuildPoint> points;
                points.reserve(static_cast<std::size_t>(take));
                for (std::uint64_t i = 0; i < take; ++i) {
                    LasPoint point = read_las_point_record(
                        input, header.point_data_format);
                    point.extra_bytes.resize(extra_length);
                    if (extra_length != 0) {
                        io::read_bytes(input,
                                       point.extra_bytes.data(),
                                       point.extra_bytes.size());
                    }
                    points.push_back(make_build_point_from_las_point(
                        point,
                        extra_metadata,
                        options.include_extra_bytes));
                }
                const std::uint64_t tile_index =
                    result.staged_tiles.size() + 1U;
                result.staged_tiles.push_back(write_staged_las_point_tile(
                    staging_directory /
                        ("las-point-tile-" + std::to_string(tile_index) +
                         ".opxtile"),
                    points,
                    schema,
                    options.point_tile_attribute_compression));
                remaining -= take;
            }
            input.close();
            std::error_code ignored;
            std::filesystem::remove(cell.path, ignored);
        }
        return result;
    }

    static constexpr std::size_t kMaxOpenCellOutputs = 64U;
    static constexpr std::size_t kCellStreamBufferBytes = 64U * 1024U;
    std::filesystem::path staging_directory;
    LasPublicHeader header;
    LasExtraBytesMetadata extra_metadata;
    LasImportOptions options;
    AttributeSchema schema;
    LasRawBounds bounds;
    std::uint32_t cells_per_axis = 1;
    std::uint64_t nominal_cell_count = 1;
    std::size_t batch_limit = 0;
    std::size_t buffered_points = 0;
    std::uint64_t point_count = 0;
    std::uint64_t total_point_count = effective_point_count(header);
    std::uint64_t output_access_counter = 0;
    bool finished = false;
    bool raw_record_mode = false;
    // Active bucket order is irrelevant; cells remains deterministic.
    std::unordered_map<std::uint64_t, std::vector<LasPoint>> buckets;
    std::unordered_map<std::uint64_t, std::vector<std::uint8_t>> raw_buckets;
    std::size_t raw_buffered_points = 0;
    std::map<std::uint64_t, LasSpatialCell> cells;
    std::map<std::uint64_t, OpenCellOutput> open_outputs;
};

LasSpatialTileStager::LasSpatialTileStager(
    const std::filesystem::path& staging_directory,
    const LasPublicHeader& header,
    const LasExtraBytesMetadata& extra_metadata,
    const LasImportOptions& options,
    const AttributeSchema& schema)
    : impl_(std::make_unique<Impl>(staging_directory,
                                   header,
                                   extra_metadata,
                                   options,
                                   schema)) {}

LasSpatialTileStager::~LasSpatialTileStager() = default;

void LasSpatialTileStager::push(LasPoint point) {
    impl_->push(std::move(point));
}

void LasSpatialTileStager::push_raw_record(
    const std::vector<std::uint8_t>& record) {
    impl_->push_raw_record(record);
}

LasSpatialStagingResult LasSpatialTileStager::finish() {
    return impl_->finish();
}

bool las_import_uses_spatial_staging(
    const LasImportOptions& options) noexcept {
    return options.tiling_mode == TilingMode::AdaptiveOctree ||
           options.tiles_per_axis > 1U;
}

void poll_las_import_cancellation(const LasImportOptions& options,
                                  std::uint64_t current,
                                  bool force) {
    constexpr std::uint64_t poll_mask = 4'096U - 1U;
    if (force || (current & poll_mask) == 0U) {
        throw_if_import_cancelled(options.cancellation_requested);
    }
}

void notify_las_import_progress(const LasImportOptions& options,
                                std::uint64_t current,
                                std::uint64_t total) {
    poll_las_import_cancellation(options, current, true);
    if (options.progress_callback) {
        options.progress_callback(current, total);
    }
}

std::uint64_t estimate_las_staging_storage_bytes(
    const LasPublicHeader& header,
    std::uint64_t point_count) noexcept {
    return estimate_las_staging_bytes(header, point_count);
}

std::optional<std::string> las_temp_storage_guard_error(
    const std::filesystem::path& staging_directory,
    std::uint64_t required_bytes,
    std::uint64_t& available_bytes) {
    return import_temp_storage_guard_error(staging_directory,
                                           required_bytes,
                                           available_bytes);
}

} // namespace detail

static DatasetBuildResult import_las_point_source_to_opx(
    const std::filesystem::path& source_path,
    const std::filesystem::path& opx_path,
    const LasFile& las,
    std::vector<BuildPoint>&& build_points,
    std::vector<StagedPointTilePayload>&& staged_tiles,
    const LasImportOptions& import_options,
    LasImportReport* report,
    const std::vector<LasEvlrHeaderSummary>& evlr_summaries,
    const detail::LasSpatialStagingResult& spatial_staging = {});

DatasetBuildResult import_las_file_to_opx(
    const std::filesystem::path& las_path,
    const std::filesystem::path& opx_path) {
    return import_las_file_to_opx(las_path, opx_path, LasImportOptions{});
}

DatasetBuildResult import_las_file_to_opx(
    const std::filesystem::path& las_path,
    const std::filesystem::path& opx_path,
    const LasImportOptions& import_options) {
    return import_las_file_to_opx(las_path, opx_path, import_options, nullptr);
}

DatasetBuildResult import_las_file_to_opx(
    const std::filesystem::path& las_path,
    const std::filesystem::path& opx_path,
    const LasImportOptions& import_options,
    LasImportReport* report) {
    detail::poll_las_import_cancellation(import_options, 0, true);
    const LasFile preflight =
        read_las_import_preflight_metadata_file(las_path);
    const std::uint64_t declared_point_count =
        effective_point_count(preflight.header);
    if (import_options.chunk_size == 0) {
        throw LasError("LAS import chunk size must be greater than zero.");
    }
    LasImportReport preflight_report;
    preflight_report.input_point_count = declared_point_count;
    preflight_report.point_format = preflight.header.point_data_format;
    preflight_report.chunk_size = import_options.chunk_size;
    const std::uint64_t working_point_count =
        std::min(declared_point_count,
                 std::min(import_options.chunk_size,
                          std::max<std::uint64_t>(
                              1U, import_options.max_points_per_tile)));
    preflight_report.estimated_import_memory_bytes =
        estimate_las_import_memory_bytes(working_point_count);
    preflight_report.estimated_temp_storage_bytes =
        estimate_las_staging_bytes(preflight.header, declared_point_count);
    if (import_options.max_memory_mb != 0) {
        preflight_report.memory_guard_limit_bytes =
            las_import_memory_limit_bytes(import_options.max_memory_mb);
        preflight_report.memory_guard_source = "explicit";
        if (preflight_report.estimated_import_memory_bytes >
            preflight_report.memory_guard_limit_bytes) {
            if (report != nullptr) {
                *report = preflight_report;
            }
            throw LasError(las_import_memory_guard_message(
                preflight_report.estimated_import_memory_bytes,
                preflight_report.memory_guard_limit_bytes));
        }
    }
    if (report != nullptr) {
        *report = preflight_report;
    }

    LasFile las = read_las_metadata_file(las_path);
    const LasExtraBytesMetadata extra_metadata =
        parse_las_extra_bytes_metadata(las.vlrs);
    const AttributeSchema schema = make_las_import_attribute_schema(
        las.header, extra_metadata, import_options.include_extra_bytes);
    ScopedLasTileDirectory staged_directory(opx_path,
                                            import_options.temp_dir);
    if (const std::optional<std::string> storage_error =
            detail::las_temp_storage_guard_error(
                staged_directory.path(),
                preflight_report.estimated_temp_storage_bytes,
                preflight_report.available_temp_storage_bytes)) {
        if (report != nullptr) {
            *report = preflight_report;
        }
        throw LasError(*storage_error);
    }
    detail::LasSpatialStagingResult spatial_staging;
    std::vector<StagedPointTilePayload> staged_tiles;
    if (detail::las_import_uses_spatial_staging(import_options)) {
        spatial_staging = stage_las_spatial_point_tiles_file(
            las_path,
            las.header,
            extra_metadata,
            import_options,
            schema,
            staged_directory.path());
        staged_tiles = std::move(spatial_staging.staged_tiles);
    } else {
        staged_tiles = stage_las_point_tiles_file(las_path,
                                                  las.header,
                                                  extra_metadata,
                                                  import_options,
                                                  schema,
                                                  staged_directory.path());
    }
    const std::vector<LasEvlrHeaderSummary> evlr_summaries =
        read_las_evlr_header_summaries_file(las_path, las.header);
    try {
        DatasetBuildResult result = import_las_point_source_to_opx(
            las_path,
            opx_path,
            las,
            {},
            std::move(staged_tiles),
            import_options,
            report,
            evlr_summaries,
            spatial_staging);
        if (report != nullptr) {
            report->available_temp_storage_bytes =
                preflight_report.available_temp_storage_bytes;
        }
        return result;
    } catch (...) {
        if (report != nullptr) {
            report->available_temp_storage_bytes =
                preflight_report.available_temp_storage_bytes;
        }
        throw;
    }
}

static DatasetBuildResult import_las_point_source_to_opx(
    const std::filesystem::path& source_path,
    const std::filesystem::path& opx_path,
    const LasFile& las,
    std::vector<BuildPoint>&& build_points,
    std::vector<StagedPointTilePayload>&& staged_tiles,
    const LasImportOptions& import_options,
    LasImportReport* report,
    const std::vector<LasEvlrHeaderSummary>& evlr_summaries,
    const detail::LasSpatialStagingResult& spatial_staging) {
    LasImportReport local_report;
    std::string source_extension = source_path.extension().string();
    std::transform(source_extension.begin(),
                   source_extension.end(),
                   source_extension.begin(),
                   [](unsigned char ch) {
                       return static_cast<char>(std::tolower(ch));
                   });
    const std::string source_label =
        source_extension == ".laz" ? "LAZ" : "LAS";
    const std::uint64_t declared_point_count = effective_point_count(las.header);
    local_report.input_point_count = declared_point_count;
    local_report.point_format = las.header.point_data_format;
    local_report.chunk_size = import_options.chunk_size;
    const std::uint64_t working_point_count =
        staged_tiles.empty()
            ? declared_point_count
            : std::min(declared_point_count,
                       std::min(import_options.chunk_size,
                                std::max<std::uint64_t>(
                                    1U, import_options.max_points_per_tile)));
    local_report.estimated_import_memory_bytes =
        estimate_las_import_memory_bytes(working_point_count);
    local_report.estimated_temp_storage_bytes = staged_tiles.empty()
        ? 0
        : estimate_las_staging_bytes(las.header, declared_point_count);
    if (import_options.max_memory_mb != 0) {
        local_report.memory_guard_limit_bytes =
            las_import_memory_limit_bytes(import_options.max_memory_mb);
        local_report.memory_guard_source = "explicit";
        if (local_report.estimated_import_memory_bytes >
            local_report.memory_guard_limit_bytes) {
            if (report != nullptr) {
                *report = local_report;
            }
            throw LasError(las_import_memory_guard_message(
                local_report.estimated_import_memory_bytes,
                local_report.memory_guard_limit_bytes));
        }
    }
    if (declared_point_count == 0) {
        throw LasError("Cannot import a " + source_label +
                       " file with zero points.");
    }
    std::uint64_t decoded_point_count =
        static_cast<std::uint64_t>(build_points.size());
    for (const StagedPointTilePayload& staged : staged_tiles) {
        if (staged.point_count >
            std::numeric_limits<std::uint64_t>::max() - decoded_point_count) {
            throw LasError("LAS decoded point count overflows uint64.");
        }
        decoded_point_count += staged.point_count;
    }
    if (decoded_point_count != declared_point_count) {
        throw LasError("LAS decoded point count does not match header "
                       "point_count.");
    }
    local_report.point_tile_chunk_count = staged_tiles.size();
    local_report.streaming_status = staged_tiles.empty()
        ? source_label + " in-memory tile build"
        : source_label + " chunked staged PointTiles";
    const bool spatially_staged = spatial_staging.cells_per_axis != 0;
    local_report.tile_strategy = staged_tiles.empty()
        ? "dataset_builder"
        : spatially_staged ? "external_spatial_grid"
                           : "sequential_chunks";
    local_report.spatial_grid_cells_per_axis =
        spatial_staging.cells_per_axis;
    local_report.spatial_grid_nominal_cell_count =
        spatial_staging.nominal_cell_count;
    local_report.spatial_grid_non_empty_cells =
        spatial_staging.non_empty_cell_count;
    if (!staged_tiles.empty() && !spatially_staged) {
        local_report.warnings.push_back(
            source_label +
            " bounded-memory import currently creates source-order PointTile "
            "chunks because the requested fixed grid has one cell per axis.");
    }

    DatasetBuilderOptions options;
    options.output_path = opx_path;
    options.tiles_per_axis = import_options.tiles_per_axis;
    options.tiling_mode = import_options.tiling_mode;
    options.layout_profile = import_options.layout_profile;
    options.max_points_per_tile = import_options.max_points_per_tile;
    options.max_octree_depth = import_options.max_octree_depth;
    options.with_lod = import_options.with_lod;
    options.with_integrity = import_options.with_integrity;
    options.point_tile_attribute_compression =
        import_options.point_tile_attribute_compression;
    options.stage_point_tile_payloads = true;
    options.temp_dir = import_options.temp_dir;
    options.cancellation_requested = import_options.cancellation_requested;
    options.crs = make_las_placeholder_crs();
    const LasCrsMetadata crs_metadata = extract_las_crs_metadata(las);
    const LasExtraBytesMetadata extra_metadata =
        parse_las_extra_bytes_metadata(las.vlrs);
    local_report.crs_source = crs_source_name(crs_metadata);
    local_report.imported_standard_attributes =
        standard_attributes_for_las_format(las.header.point_data_format);
    if (!crs_metadata.warning.empty()) {
        local_report.warnings.push_back(crs_metadata.warning);
    }
    if (!extra_metadata.warning.empty()) {
        local_report.warnings.push_back(extra_metadata.warning);
    }
    std::optional<std::uint32_t> geotiff_epsg;
    if (crs_metadata.projected_epsg_code) {
        geotiff_epsg = crs_metadata.projected_epsg_code;
    } else if (crs_metadata.geographic_epsg_code) {
        geotiff_epsg = crs_metadata.geographic_epsg_code;
    }
    std::optional<std::uint32_t> chosen_epsg = geotiff_epsg;
    if (crs_metadata.wkt_metadata.valid &&
        crs_metadata.wkt_metadata.epsg_code &&
        (import_options.prefer_wkt_crs || !chosen_epsg)) {
        chosen_epsg = crs_metadata.wkt_metadata.epsg_code;
    } else if (!chosen_epsg && crs_metadata.wkt_metadata.epsg_code) {
        chosen_epsg = crs_metadata.wkt_metadata.epsg_code;
    }

    if (chosen_epsg) {
        options.crs.epsg_code = *chosen_epsg;
        options.crs.local_engineering_crs_name.clear();
    }
    if (crs_metadata.wkt_metadata.valid) {
        options.crs.wkt2 = crs_metadata.wkt_metadata.wkt;
        options.crs.local_engineering_crs_name.clear();
    }

    options.metadata.set_string("format.name", "OPX");
    options.metadata.set_string("generator.name", "opx-import-las");
    options.metadata.set_string("import.tile_strategy",
                                local_report.tile_strategy);
    if (spatially_staged) {
        options.metadata.set_uint64("import.spatial_grid_cells_per_axis",
                                    local_report.spatial_grid_cells_per_axis);
        options.metadata.set_uint64(
            "import.spatial_grid_nominal_cell_count",
            local_report.spatial_grid_nominal_cell_count);
        options.metadata.set_uint64(
            "import.spatial_grid_non_empty_cells",
            local_report.spatial_grid_non_empty_cells);
    }
    const std::string project_name = source_path.stem().string();
    options.metadata.set_string("project.name",
                                project_name.empty() ? "las_import"
                                                     : project_name);
    options.metadata.set_string(
        "las.version",
        std::to_string(las.header.version_major) + "." +
            std::to_string(las.header.version_minor));
    store_las_header_metadata(options.metadata, las.header);
    options.metadata.set_uint64("las.vlr_count", las.vlrs.size());
    for (std::size_t i = 0; i < las.vlrs.size(); ++i) {
        const std::string prefix = "las.vlr." + std::to_string(i) + ".";
        options.metadata.set_string(prefix + "user_id", las.vlrs[i].user_id);
        options.metadata.set_uint64(prefix + "record_id",
                                    las.vlrs[i].record_id);
        options.metadata.set_uint64(prefix + "payload_size",
                                    las.vlrs[i].payload.size());
        options.metadata.set_string(prefix + "description",
                                    las.vlrs[i].description);
    }
    options.metadata.set_uint64(
        "las.evlr_count",
        las.header.number_of_extended_variable_length_records);
    for (std::size_t i = 0; i < evlr_summaries.size(); ++i) {
        const std::string prefix = "las.evlr." + std::to_string(i) + ".";
        options.metadata.set_string(prefix + "user_id",
                                    evlr_summaries[i].user_id);
        options.metadata.set_uint64(prefix + "record_id",
                                    evlr_summaries[i].record_id);
        options.metadata.set_uint64(prefix + "payload_size",
                                    evlr_summaries[i].payload_size);
        options.metadata.set_string(prefix + "description",
                                    evlr_summaries[i].description);
    }
    std::size_t imported_extra_count = 0;
    if (extra_metadata.present) {
        for (const LasExtraBytesDescriptor& descriptor :
             extra_metadata.descriptors) {
            if (descriptor.supported) {
                ++imported_extra_count;
                local_report.imported_extra_attributes.push_back(
                    descriptor.name);
            } else {
                local_report.skipped_attributes.push_back(descriptor.name);
            }
        }
        if (!import_options.include_extra_bytes) {
            imported_extra_count = 0;
            local_report.imported_extra_attributes.clear();
            local_report.skipped_attributes.clear();
            for (const LasExtraBytesDescriptor& descriptor :
                 extra_metadata.descriptors) {
                local_report.skipped_attributes.push_back(descriptor.name);
            }
            local_report.warnings.push_back("Extra Bytes import disabled.");
            options.metadata.set_string("las.extra_bytes.warning",
                                        "Extra Bytes descriptors were found "
                                        "but import was disabled.");
        }
        store_las_extra_bytes_metadata(options.metadata,
                                       extra_metadata,
                                       imported_extra_count);
    } else {
        const std::uint16_t standard_length =
            las_point_record_length(las.header.point_data_format);
        if (las.header.point_data_record_length > standard_length) {
            options.metadata.set_uint64("las.extra_bytes.count", 0);
            options.metadata.set_uint64("las.extra_bytes.imported_count", 0);
            options.metadata.set_string(
                "las.extra_bytes.warning",
                "Point records contain extra bytes but no LAS Extra Bytes VLR "
                "descriptor was found; bytes were skipped.");
            local_report.warnings.push_back(
                "Point records contain extra bytes but no LAS Extra Bytes VLR "
                "descriptor was found; bytes were skipped.");
        }
    }

    if (crs_metadata.has_wkt && crs_metadata.wkt_metadata.valid) {
        options.metadata.set_bool("las.wkt.present", true);
        options.metadata.set_uint64("las.wkt.payload_size",
                                    crs_metadata.wkt_metadata.wkt.size());
        options.metadata.set_uint64(
            "las.wkt.epsg_authority_count",
            crs_metadata.wkt_metadata.authority_epsg_codes.size());
        if (crs_metadata.wkt_metadata.epsg_code) {
            options.metadata.set_uint64(
                "las.wkt.epsg",
                *crs_metadata.wkt_metadata.epsg_code);
        }
    } else if (crs_metadata.has_wkt) {
        options.metadata.set_bool("las.wkt.present", true);
        options.metadata.set_string("las.wkt.warning",
                                    crs_metadata.wkt_metadata.warning);
    }

    if (crs_metadata.has_geotiff && crs_metadata.geotiff_keys.valid) {
        options.metadata.set_string("las.crs.status",
                                    crs_metadata.wkt_metadata.valid
                                        ? "detected WKT CRS and GeoTIFF CRS "
                                          "metadata"
                                    : crs_metadata.epsg_code
                                        ? "detected GeoTIFF EPSG CRS"
                                        : "detected GeoTIFF CRS metadata");
        options.metadata.set_bool("las.geotiff.present", true);
        options.metadata.set_uint64(
            "las.geotiff.key_count",
            crs_metadata.geotiff_keys.entries.size());
        if (crs_metadata.projected_epsg_code) {
            options.metadata.set_uint64("las.geotiff.projected_epsg",
                                        *crs_metadata.projected_epsg_code);
        }
        if (crs_metadata.geographic_epsg_code) {
            options.metadata.set_uint64("las.geotiff.geographic_epsg",
                                        *crs_metadata.geographic_epsg_code);
        }
        if (crs_metadata.vertical_epsg_code) {
            options.metadata.set_uint64("las.geotiff.vertical_epsg",
                                        *crs_metadata.vertical_epsg_code);
        }
        if (!crs_metadata.citation.empty()) {
            options.metadata.set_string("las.geotiff.citation",
                                        crs_metadata.citation);
        }
    } else if (crs_metadata.has_geotiff) {
        options.metadata.set_string("las.crs.status",
                                    crs_metadata.wkt_metadata.valid
                                        ? "detected WKT CRS; GeoTIFF CRS "
                                          "metadata present but not parsed"
                                        : "GeoTIFF CRS metadata present but "
                                          "not parsed");
        options.metadata.set_bool("las.geotiff.present", true);
        if (!crs_metadata.warning.empty()) {
            options.metadata.set_string("las.geotiff.warning",
                                        crs_metadata.warning);
        }
    } else if (crs_metadata.wkt_metadata.valid) {
        options.metadata.set_string("las.crs.status",
                                    crs_metadata.wkt_metadata.epsg_code
                                        ? "detected WKT EPSG CRS"
                                        : "detected WKT CRS metadata");
    } else {
        options.metadata.set_string("las.crs.status",
                                    crs_metadata.has_wkt
                                        ? "WKT CRS metadata present but not "
                                          "parsed"
                                        : "not present; LAS CRS VLR metadata "
                                          "was not found");
    }

    DatasetBuilder builder(options);
    if (staged_tiles.empty() && import_options.include_extra_bytes &&
        imported_extra_count != 0) {
        AttributeSchema schema = make_attribute_schema_for_points(build_points);
        for (const LasExtraBytesDescriptor& descriptor :
             extra_metadata.descriptors) {
            if (!descriptor.supported) {
                continue;
            }
            AttributeDescriptor& attribute = schema.add_attribute(
                descriptor.name,
                extra_bytes_attribute_type(descriptor),
                descriptor.component_count);
            attribute.no_data_present = descriptor.no_data_present;
            if (attribute.no_data_present) {
                attribute.no_data_f64 = descriptor.no_data[0];
            }
        }
        builder.set_attribute_schema(std::move(schema));
    }
    if (staged_tiles.empty()) {
        builder.add_points(std::move(build_points));
    } else {
        for (StagedPointTilePayload& staged : staged_tiles) {
            builder.add_staged_point_tile(std::move(staged));
        }
    }
    detail::poll_las_import_cancellation(import_options, 0, true);
    DatasetBuildResult result = builder.write();
    local_report.output_point_count = result.point_count;
    if (report != nullptr) {
        *report = std::move(local_report);
    }
    return result;
}

DatasetBuildResult import_las_points_to_opx(
    const std::filesystem::path& source_path,
    const std::filesystem::path& opx_path,
    const LasFile& las,
    std::vector<BuildPoint>&& build_points,
    const LasImportOptions& import_options,
    LasImportReport* report,
    const std::vector<LasEvlrHeaderSummary>& evlr_summaries) {
    return import_las_point_source_to_opx(source_path,
                                          opx_path,
                                          las,
                                          std::move(build_points),
                                          {},
                                          import_options,
                                          report,
                                          evlr_summaries,
                                          {});
}

DatasetBuildResult detail::import_las_staged_point_tiles_to_opx(
    const std::filesystem::path& source_path,
    const std::filesystem::path& opx_path,
    const LasFile& las_metadata,
    std::vector<StagedPointTilePayload>&& staged_tiles,
    const LasImportOptions& options,
    LasImportReport* report,
    const std::vector<LasEvlrHeaderSummary>& evlr_summaries,
    const LasSpatialStagingResult& spatial_staging) {
    return import_las_point_source_to_opx(source_path,
                                          opx_path,
                                          las_metadata,
                                          {},
                                          std::move(staged_tiles),
                                          options,
                                          report,
                                          evlr_summaries,
                                          spatial_staging);
}

void export_opx_file_to_las(const std::filesystem::path& opx_path,
                            const std::filesystem::path& las_path) {
    export_opx_file_to_las(opx_path, las_path, LasExportOptions{});
}

void export_opx_file_to_las(const std::filesystem::path& opx_path,
                            const std::filesystem::path& las_path,
                            const LasExportOptions& export_options) {
    export_opx_file_to_las(opx_path, las_path, export_options, nullptr);
}

void export_opx_file_to_las(const std::filesystem::path& opx_path,
                            const std::filesystem::path& las_path,
                            const LasExportOptions& export_options,
                            LasExportReport* report) {
    const Dataset dataset = open_dataset(opx_path);
    LasExportReport local_report;

    LasFile las;
    if (export_options.version_minor != kSupportedLasVersionMinor &&
        export_options.version_minor != kSupportedLas14VersionMinor) {
        throw LasError("LAS export version must be 1.2 or 1.4.");
    }
    las.header.version_minor = export_options.version_minor;
    las.header.file_source_id = metadata_u16_or(dataset.metadata(),
                                                "las.file_source_id",
                                                0);
    las.header.global_encoding = metadata_u16_or(dataset.metadata(),
                                                 "las.global_encoding",
                                                 0);
    las.header.system_identifier = metadata_string_or(
        dataset.metadata(), "las.system_identifier", "OPX");
    las.header.generating_software = metadata_string_or(
        dataset.metadata(), "las.generating_software", "opx-export-las");
    las.header.file_creation_day_of_year = metadata_u16_or(
        dataset.metadata(), "las.creation_day_of_year", 0);
    las.header.file_creation_year = metadata_u16_or(
        dataset.metadata(), "las.creation_year", 0);
    las.header.scale_x = metadata_float_or(dataset.metadata(),
                                           "las.scale_x",
                                           1.0);
    las.header.scale_y = metadata_float_or(dataset.metadata(),
                                           "las.scale_y",
                                           1.0);
    las.header.scale_z = metadata_float_or(dataset.metadata(),
                                           "las.scale_z",
                                           1.0);
    las.header.offset_x = metadata_float_or(dataset.metadata(),
                                            "las.offset_x",
                                            0.0);
    las.header.offset_y = metadata_float_or(dataset.metadata(),
                                            "las.offset_y",
                                            0.0);
    las.header.offset_z = metadata_float_or(dataset.metadata(),
                                            "las.offset_z",
                                            0.0);

    if (export_options.write_wkt_vlr && dataset.crs() &&
        !dataset.crs()->wkt2.empty()) {
        if (export_options.version_minor == kSupportedLas14VersionMinor) {
            las.evlrs.push_back(make_wkt_evlr(dataset.crs()->wkt2));
        } else {
            las.vlrs.push_back(make_wkt_vlr(dataset.crs()->wkt2));
        }
        local_report.crs_source = "wkt";
    } else if (dataset.crs() && dataset.crs()->epsg_code != 0) {
        const std::uint32_t epsg = dataset.crs()->epsg_code;
        std::optional<std::uint32_t> projected_epsg;
        std::optional<std::uint32_t> geographic_epsg;
        const std::uint64_t imported_projected =
            metadata_uint_or(dataset.metadata(), "las.geotiff.projected_epsg",
                             0);
        const std::uint64_t imported_geographic =
            metadata_uint_or(dataset.metadata(), "las.geotiff.geographic_epsg",
                             0);
        const std::uint64_t imported_vertical =
            metadata_uint_or(dataset.metadata(), "las.geotiff.vertical_epsg",
                             0);
        if (imported_projected == 0 && imported_geographic == epsg) {
            geographic_epsg = epsg;
        } else {
            projected_epsg.emplace(epsg);
        }
        const std::optional<std::uint32_t> vertical_epsg =
            imported_vertical == 0
                ? std::optional<std::uint32_t>{}
                : std::optional<std::uint32_t>{
                      static_cast<std::uint32_t>(imported_vertical)};
        const std::string citation = metadata_string_or(
            dataset.metadata(), "las.geotiff.citation",
            "EPSG:" + std::to_string(epsg));
        las.vlrs = make_geotiff_crs_vlrs(projected_epsg,
                                         geographic_epsg,
                                         vertical_epsg,
                                         citation);
        local_report.crs_source = "geotiff";
    }

    bool has_gps_time = false;
    bool has_rgb = false;
    std::vector<PointTile> tiles;
    std::vector<ExportExtraAttribute> extra_attributes;
    for (const BlockDescriptor& descriptor : dataset.point_tile_blocks()) {
        PointTile tile =
            dataset.read_point_tile_by_uuid(descriptor_uuid(descriptor));
        has_gps_time = has_gps_time || tile_has_attribute(tile, "gps_time");
        has_rgb = has_rgb ||
                  (tile_has_attribute(tile, "red") &&
                   tile_has_attribute(tile, "green") &&
                   tile_has_attribute(tile, "blue"));
        if (export_options.write_extra_bytes) {
            collect_export_extra_attributes(tile, extra_attributes);
        }
        local_report.input_point_count += tile.point_count;
        for (const AttributeDescriptor& descriptor : tile.schema.attributes) {
            if (is_las_standard_attribute(descriptor.name)) {
                append_unique(local_report.exported_standard_attributes,
                              descriptor.name);
            } else if (export_options.write_extra_bytes &&
                       can_export_extra_attribute(descriptor)) {
                append_unique(local_report.exported_extra_attributes,
                              descriptor.name);
            } else {
                append_unique(local_report.skipped_attributes,
                              descriptor.name);
            }
        }
        tiles.push_back(std::move(tile));
    }

    if (!local_report.skipped_attributes.empty()) {
        local_report.warnings.push_back(
            export_options.write_extra_bytes
                ? "Some custom OPX attributes are not representable as LAS "
                  "Extra Bytes and were skipped."
                : "Custom OPX attributes were skipped; use "
                  "--write-extra-bytes to export supported attributes.");
    }

    if (export_options.write_extra_bytes && !extra_attributes.empty()) {
        std::vector<AttributeDescriptor> descriptors;
        descriptors.reserve(extra_attributes.size());
        for (const ExportExtraAttribute& attribute : extra_attributes) {
            descriptors.push_back(attribute.descriptor);
        }
        las.vlrs.push_back(make_extra_bytes_vlr(descriptors));
    }

    for (const PointTile& tile : tiles) {
        const std::size_t point_count = checked_point_count(tile);
        for (std::size_t i = 0; i < point_count; ++i) {
            LasPoint point;
            point.x = checked_i32(tile_x_at(tile, i), "x");
            point.y = checked_i32(tile_y_at(tile, i), "y");
            point.z = checked_i32(tile_z_at(tile, i), "z");
            point.intensity = static_cast<std::uint16_t>(
                unsigned_attribute_at(tile, "intensity", i, 0));
            point.return_number = static_cast<std::uint8_t>(
                unsigned_attribute_at(tile, "return_number", i, 0));
            point.number_of_returns = static_cast<std::uint8_t>(
                unsigned_attribute_at(tile, "number_of_returns", i, 0));
            point.classification = static_cast<std::uint8_t>(
                unsigned_attribute_at(tile, "classification", i, 0));
            point.scan_angle_rank = static_cast<std::int8_t>(
                signed_attribute_at(tile, "scan_angle_rank", i, 0));
            point.user_data = static_cast<std::uint8_t>(
                unsigned_attribute_at(tile, "user_data", i, 0));
            point.point_source_id = static_cast<std::uint16_t>(
                unsigned_attribute_at(tile, "point_source_id", i, 0));
            if (tile_has_attribute(tile, "gps_time")) {
                point.gps_time = float_attribute_at(tile, "gps_time", i, 0.0);
            }
            if (tile_has_attribute(tile, "red") &&
                tile_has_attribute(tile, "green") &&
                tile_has_attribute(tile, "blue")) {
                point.rgb = std::array<std::uint16_t, 3>{
                    static_cast<std::uint16_t>(
                        unsigned_attribute_at(tile, "red", i, 0)),
                    static_cast<std::uint16_t>(
                        unsigned_attribute_at(tile, "green", i, 0)),
                    static_cast<std::uint16_t>(
                        unsigned_attribute_at(tile, "blue", i, 0))};
            }
            if (export_options.write_extra_bytes) {
                for (const ExportExtraAttribute& attribute :
                     extra_attributes) {
                    append_extra_attribute_value(point.extra_bytes,
                                                 tile,
                                                 attribute.descriptor,
                                                 i);
                }
            }
            las.points.push_back(point);
        }
    }

    las.header.point_data_format =
        (has_gps_time || has_rgb) ? LasPointFormat::Format3
                                  : LasPointFormat::Format0;
    write_las_file(las_path, las);
    local_report.point_format = las.header.point_data_format;
    local_report.output_point_count = las.points.size();
    if (local_report.exported_standard_attributes.empty()) {
        local_report.exported_standard_attributes =
            standard_attributes_for_las_format(las.header.point_data_format);
    }
    if (report != nullptr) {
        *report = std::move(local_report);
    }
}

} // namespace opx
