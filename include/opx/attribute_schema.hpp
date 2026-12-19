#pragma once

#include <opx/coordinate_model.hpp>

#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <string>
#include <vector>

namespace opx {

inline constexpr char kAttributeSchemaMagic[4] = {'O', 'P', 'X', 'A'};
inline constexpr std::uint16_t kAttributeSchemaVersionMajor = 1;
inline constexpr std::uint16_t kAttributeSchemaVersionMinor = 0;
inline constexpr std::uint32_t kAttributeSchemaHeaderSize = 24;
inline constexpr std::uint32_t kAttributeDescriptorFixedSize = 64;
inline constexpr std::uint32_t kMaxAttributeDescriptors = 4096;
inline constexpr std::uint64_t kKnownAttributeFlags = 0;
inline constexpr std::uint64_t kMaxAttributeStringBytes = 1024 * 1024;

enum class AttributeType : std::uint32_t {
    Int8 = 1,
    UInt8 = 2,
    Int16 = 3,
    UInt16 = 4,
    Int32 = 5,
    UInt32 = 6,
    Int64 = 7,
    UInt64 = 8,
    Float32 = 9,
    Float64 = 10
};

struct AttributeDescriptor {
    std::string name;
    AttributeType type = AttributeType::UInt8;
    std::uint16_t component_count = 1;
    std::uint64_t flags = 0;
    std::string unit;
    RationalScale scale;
    std::int64_t offset = 0;
    bool no_data_present = false;
    std::int64_t no_data_i64 = 0;
    std::uint64_t no_data_u64 = 0;
    double no_data_f64 = 0.0;
};

struct AttributeSchema {
    std::uint32_t schema_id = 1;
    std::uint16_t version_major = kAttributeSchemaVersionMajor;
    std::uint16_t version_minor = kAttributeSchemaVersionMinor;
    std::vector<AttributeDescriptor> attributes;

    AttributeDescriptor& add_attribute(std::string name,
                                       AttributeType type,
                                       std::uint16_t component_count = 1);
    AttributeDescriptor& add_int8(std::string name,
                                  std::uint16_t component_count = 1);
    AttributeDescriptor& add_uint8(std::string name,
                                   std::uint16_t component_count = 1);
    AttributeDescriptor& add_int16(std::string name,
                                   std::uint16_t component_count = 1);
    AttributeDescriptor& add_uint16(std::string name,
                                    std::uint16_t component_count = 1);
    AttributeDescriptor& add_int32(std::string name,
                                   std::uint16_t component_count = 1);
    AttributeDescriptor& add_uint32(std::string name,
                                    std::uint16_t component_count = 1);
    AttributeDescriptor& add_int64(std::string name,
                                   std::uint16_t component_count = 1);
    AttributeDescriptor& add_uint64(std::string name,
                                    std::uint16_t component_count = 1);
    AttributeDescriptor& add_float32(std::string name,
                                     std::uint16_t component_count = 1);
    AttributeDescriptor& add_float64(std::string name,
                                     std::uint16_t component_count = 1);

    [[nodiscard]] const AttributeDescriptor* find(
        const std::string& name) const noexcept;
};

std::uint32_t attribute_type_value(AttributeType type) noexcept;
bool is_known_attribute_type(std::uint32_t type) noexcept;
std::string attribute_type_name(AttributeType type);
std::uint64_t attribute_type_size(AttributeType type) noexcept;
bool attribute_type_is_float(AttributeType type) noexcept;
bool attribute_type_is_signed_integer(AttributeType type) noexcept;

std::uint64_t attribute_schema_serialized_size(
    const AttributeSchema& schema) noexcept;

AttributeSchema read_attribute_schema(std::istream& input,
                                      std::uint64_t payload_size = 0);
void write_attribute_schema(std::ostream& output,
                            const AttributeSchema& schema);

AttributeSchema read_attribute_schema_file(const std::filesystem::path& path,
                                           std::uint64_t payload_offset,
                                           std::uint64_t payload_size);

} // namespace opx
