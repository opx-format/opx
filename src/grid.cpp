#include <opx/grid.hpp>

#include <opx/binary_io.hpp>
#include <opx/validation.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <ios>
#include <limits>
#include <sstream>
#include <string>
#include <utility>

namespace opx {

namespace {

std::uint64_t padded_size(std::uint64_t byte_size) noexcept {
    const std::uint64_t padding = (8U - (byte_size % 8U)) % 8U;
    if (byte_size > std::numeric_limits<std::uint64_t>::max() - padding) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return byte_size + padding;
}

std::uint64_t padded_string_size(std::uint64_t byte_size) noexcept {
    const std::uint64_t padded = padded_size(byte_size);
    if (padded == std::numeric_limits<std::uint64_t>::max() ||
        padded > std::numeric_limits<std::uint64_t>::max() - 8U) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return 8U + padded;
}

bool checked_add(std::uint64_t left,
                 std::uint64_t right,
                 std::uint64_t& result) noexcept {
    if (right > std::numeric_limits<std::uint64_t>::max() - left) {
        return false;
    }
    result = left + right;
    return true;
}

bool checked_mul(std::uint64_t left,
                 std::uint64_t right,
                 std::uint64_t& result) noexcept {
    if (left != 0 &&
        right > std::numeric_limits<std::uint64_t>::max() / left) {
        return false;
    }
    result = left * right;
    return true;
}

std::uint64_t add_or_max(std::uint64_t total,
                         std::uint64_t amount) noexcept {
    std::uint64_t next = 0;
    if (!checked_add(total, amount, next)) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return next;
}

ValidationResult single_error(ValidationCode code, std::string message) {
    ValidationResult result;
    result.add(code, std::move(message));
    return result;
}

void throw_if_invalid(ValidationResult result) {
    if (!result.ok()) {
        throw OpxFormatError(std::move(result));
    }
}

class PayloadReader {
public:
    PayloadReader(std::istream& input, std::uint64_t remaining) noexcept
        : input_(input), bounded_(remaining != 0), remaining_(remaining) {}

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
            throw io::BinaryIoError("Truncated Grid block payload.");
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
};

std::string hex_u32(std::uint32_t value) {
    std::ostringstream output;
    output << "0x" << std::hex << std::setw(8) << std::setfill('0')
           << value;
    return output.str();
}

std::string hex_u8(std::uint8_t value) {
    std::ostringstream output;
    output << "0x" << std::hex << std::setw(2) << std::setfill('0')
           << static_cast<unsigned int>(value);
    return output.str();
}

void read_zero_padding(PayloadReader& reader,
                       std::uint64_t byte_count,
                       const char* field_name) {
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
}

std::string read_string(PayloadReader& reader, const char* field_name) {
    const std::uint64_t byte_length = reader.read_u64();
    if (byte_length > kMaxGridStringBytes ||
        byte_length >
            static_cast<std::uint64_t>(
                std::numeric_limits<std::size_t>::max())) {
        throw OpxFormatError(single_error(
            ValidationCode::invalid_grid_payload,
            std::string(field_name) + " string is too large."));
    }

    std::string value(static_cast<std::size_t>(byte_length), '\0');
    if (!value.empty()) {
        reader.read(value.data(), value.size());
    }
    read_zero_padding(reader, padded_size(byte_length) - byte_length,
                      field_name);
    return value;
}

void write_zero_padding(std::ostream& output, std::uint64_t byte_count) {
    const std::array<char, 8> padding{};
    if (byte_count != 0) {
        io::write_bytes(output,
                        padding.data(),
                        static_cast<std::size_t>(byte_count));
    }
}

void write_string(std::ostream& output, const std::string& value) {
    io::write_u64_le(output, static_cast<std::uint64_t>(value.size()));
    if (!value.empty()) {
        io::write_bytes(output, value.data(), value.size());
    }
    write_zero_padding(output,
                       padded_size(static_cast<std::uint64_t>(value.size())) -
                           static_cast<std::uint64_t>(value.size()));
}

std::uint64_t metadata_value_payload_size(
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

std::uint64_t metadata_entry_serialized_size(
    const MetadataEntry& entry) noexcept {
    std::uint64_t total = padded_string_size(
        static_cast<std::uint64_t>(entry.key.size()));
    if (total == std::numeric_limits<std::uint64_t>::max()) {
        return total;
    }
    total = add_or_max(total, 8);
    if (total == std::numeric_limits<std::uint64_t>::max()) {
        return total;
    }
    return add_or_max(total, metadata_value_payload_size(entry.value));
}

std::uint64_t entries_serialized_size(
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

MetadataEntry read_metadata_entry(PayloadReader& reader,
                                  const char* field_name) {
    MetadataEntry entry;
    entry.key = read_string(reader, field_name);

    const std::uint8_t type = reader.read_u8();
    read_zero_padding(reader, 7, field_name);
    if (!is_known_metadata_value_type(type)) {
        throw OpxFormatError(single_error(
            ValidationCode::invalid_grid_payload,
            std::string(field_name) + " metadata value type " +
                hex_u8(type) + " is unsupported."));
    }

    entry.value.type = static_cast<MetadataValueType>(type);
    switch (entry.value.type) {
    case MetadataValueType::Null:
        break;
    case MetadataValueType::String:
        entry.value.string_value = read_string(reader, field_name);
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
        read_zero_padding(reader, 7, field_name);
        if (value > 1U) {
            throw OpxFormatError(single_error(
                ValidationCode::invalid_grid_payload,
                std::string(field_name) +
                    " bool values must be encoded as 0 or 1."));
        }
        entry.value.bool_value = value != 0;
        break;
    }
    }

    return entry;
}

std::vector<MetadataEntry> read_entries(PayloadReader& reader,
                                        const char* field_name) {
    const std::uint64_t entry_count = reader.read_u64();
    if (entry_count > kMaxGridMetadataEntries ||
        entry_count >
            static_cast<std::uint64_t>(
                std::numeric_limits<std::size_t>::max())) {
        throw OpxFormatError(single_error(
            ValidationCode::invalid_grid_payload,
            std::string(field_name) + " entry count exceeds the reader "
                                      "limit."));
    }

    std::vector<MetadataEntry> entries;
    entries.reserve(static_cast<std::size_t>(entry_count));
    for (std::uint64_t i = 0; i < entry_count; ++i) {
        entries.push_back(read_metadata_entry(reader, field_name));
    }
    return entries;
}

void write_metadata_value(std::ostream& output,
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

void write_metadata_entry(std::ostream& output,
                          const MetadataEntry& entry) {
    write_string(output, entry.key);
    write_metadata_value(output, entry.value);
}

void write_entries(std::ostream& output,
                   const std::vector<MetadataEntry>& entries) {
    io::write_u64_le(output, static_cast<std::uint64_t>(entries.size()));
    for (const MetadataEntry& entry : entries) {
        write_metadata_entry(output, entry);
    }
}

IntVector3 read_vector3(PayloadReader& reader) {
    IntVector3 value;
    value.x = reader.read_i64();
    value.y = reader.read_i64();
    value.z = reader.read_i64();
    return value;
}

void write_vector3(std::ostream& output, const IntVector3& value) {
    io::write_i64_le(output, value.x);
    io::write_i64_le(output, value.y);
    io::write_i64_le(output, value.z);
}

RationalScale read_scale(PayloadReader& reader) {
    RationalScale scale;
    scale.numerator = reader.read_i64();
    scale.denominator = reader.read_i64();
    return scale;
}

void write_scale(std::ostream& output, const RationalScale& scale) {
    io::write_i64_le(output, scale.numerator);
    io::write_i64_le(output, scale.denominator);
}

GridDefinition read_grid_definition(PayloadReader& reader) {
    GridDefinition grid;
    grid.grid_id = reader.read_u64();
    const std::uint32_t grid_type = reader.read_u32();
    grid.component_count = reader.read_u16();
    const std::uint8_t no_data_present = reader.read_u8();
    const std::uint8_t reserved = reader.read_u8();
    grid.origin = read_vector3(reader);
    grid.spacing_x = read_scale(reader);
    grid.spacing_y = read_scale(reader);
    grid.width = reader.read_u64();
    grid.height = reader.read_u64();
    grid.no_data_value = reader.read_f64();

    ValidationResult result;
    if (!is_known_grid_type(grid_type)) {
        result.add(ValidationCode::invalid_grid_payload,
                   "Grid type " + hex_u32(grid_type) + " is unsupported.");
    }
    if (no_data_present > 1U) {
        result.add(ValidationCode::invalid_grid_payload,
                   "Grid no_data_present must be 0 or 1.");
    }
    if (reserved != 0) {
        result.add(ValidationCode::nonzero_reserved_bytes,
                   "GridDefinition reserved byte must be zero.");
    }
    throw_if_invalid(std::move(result));

    grid.grid_type = static_cast<GridType>(grid_type);
    grid.no_data_present = no_data_present != 0;
    grid.name = read_string(reader, "grid.name");
    grid.source_crs = read_string(reader, "grid.source_crs");
    grid.target_crs = read_string(reader, "grid.target_crs");
    grid.unit_name = read_string(reader, "grid.unit_name");
    grid.metadata = read_entries(reader, "grid.metadata");

    const std::uint64_t value_count = grid_expected_value_count(grid);
    if (value_count == std::numeric_limits<std::uint64_t>::max() ||
        value_count > kMaxGridValues ||
        value_count >
            static_cast<std::uint64_t>(
                std::numeric_limits<std::size_t>::max())) {
        throw OpxFormatError(single_error(
            ValidationCode::invalid_grid_payload,
            "Grid value count exceeds the reader limit."));
    }

    grid.values.reserve(static_cast<std::size_t>(value_count));
    for (std::uint64_t i = 0; i < value_count; ++i) {
        grid.values.push_back(reader.read_f64());
    }
    return grid;
}

void write_grid_definition(std::ostream& output,
                           const GridDefinition& grid) {
    io::write_u64_le(output, grid.grid_id);
    io::write_u32_le(output, grid_type_value(grid.grid_type));
    io::write_u16_le(output, grid.component_count);
    const std::uint8_t no_data_present = grid.no_data_present ? 1U : 0U;
    io::write_bytes(output, &no_data_present, sizeof(no_data_present));
    const std::uint8_t reserved = 0;
    io::write_bytes(output, &reserved, sizeof(reserved));
    write_vector3(output, grid.origin);
    write_scale(output, grid.spacing_x);
    write_scale(output, grid.spacing_y);
    io::write_u64_le(output, grid.width);
    io::write_u64_le(output, grid.height);
    io::write_f64_le(output, grid.no_data_value);
    write_string(output, grid.name);
    write_string(output, grid.source_crs);
    write_string(output, grid.target_crs);
    write_string(output, grid.unit_name);
    write_entries(output, grid.metadata);
    for (const double value : grid.values) {
        io::write_f64_le(output, value);
    }
}

TransformationDefinition read_transformation(PayloadReader& reader) {
    TransformationDefinition transformation;
    transformation.id = reader.read_u64();
    const std::uint64_t grid_id_count = reader.read_u64();
    if (grid_id_count > kMaxTransformationGridRefs ||
        grid_id_count >
            static_cast<std::uint64_t>(
                std::numeric_limits<std::size_t>::max())) {
        throw OpxFormatError(single_error(
            ValidationCode::invalid_grid_payload,
            "Transformation grid id count exceeds the reader limit."));
    }

    transformation.name = read_string(reader, "transformation.name");
    transformation.source_crs =
        read_string(reader, "transformation.source_crs");
    transformation.target_crs =
        read_string(reader, "transformation.target_crs");
    transformation.method = read_string(reader, "transformation.method");

    transformation.grid_ids.reserve(static_cast<std::size_t>(grid_id_count));
    for (std::uint64_t i = 0; i < grid_id_count; ++i) {
        transformation.grid_ids.push_back(reader.read_u64());
    }
    transformation.parameters =
        read_entries(reader, "transformation.parameters");
    return transformation;
}

void write_transformation(std::ostream& output,
                          const TransformationDefinition& transformation) {
    io::write_u64_le(output, transformation.id);
    io::write_u64_le(output,
                     static_cast<std::uint64_t>(
                         transformation.grid_ids.size()));
    write_string(output, transformation.name);
    write_string(output, transformation.source_crs);
    write_string(output, transformation.target_crs);
    write_string(output, transformation.method);
    for (const std::uint64_t grid_id : transformation.grid_ids) {
        io::write_u64_le(output, grid_id);
    }
    write_entries(output, transformation.parameters);
}

std::uint64_t grid_definition_serialized_size(
    const GridDefinition& grid) noexcept {
    std::uint64_t total = 96;
    const std::uint64_t string_sizes[] = {
        padded_string_size(static_cast<std::uint64_t>(grid.name.size())),
        padded_string_size(static_cast<std::uint64_t>(grid.source_crs.size())),
        padded_string_size(static_cast<std::uint64_t>(grid.target_crs.size())),
        padded_string_size(static_cast<std::uint64_t>(grid.unit_name.size()))};
    for (const std::uint64_t size : string_sizes) {
        total = add_or_max(total, size);
        if (total == std::numeric_limits<std::uint64_t>::max()) {
            return total;
        }
    }

    total = add_or_max(total, entries_serialized_size(grid.metadata));
    if (total == std::numeric_limits<std::uint64_t>::max()) {
        return total;
    }

    std::uint64_t value_bytes = 0;
    if (!checked_mul(static_cast<std::uint64_t>(grid.values.size()),
                     8,
                     value_bytes)) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return add_or_max(total, value_bytes);
}

std::uint64_t transformation_serialized_size(
    const TransformationDefinition& transformation) noexcept {
    std::uint64_t total = 16;
    const std::uint64_t string_sizes[] = {
        padded_string_size(
            static_cast<std::uint64_t>(transformation.name.size())),
        padded_string_size(
            static_cast<std::uint64_t>(transformation.source_crs.size())),
        padded_string_size(
            static_cast<std::uint64_t>(transformation.target_crs.size())),
        padded_string_size(
            static_cast<std::uint64_t>(transformation.method.size()))};
    for (const std::uint64_t size : string_sizes) {
        total = add_or_max(total, size);
        if (total == std::numeric_limits<std::uint64_t>::max()) {
            return total;
        }
    }

    std::uint64_t grid_id_bytes = 0;
    if (!checked_mul(static_cast<std::uint64_t>(
                         transformation.grid_ids.size()),
                     8,
                     grid_id_bytes)) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    total = add_or_max(total, grid_id_bytes);
    if (total == std::numeric_limits<std::uint64_t>::max()) {
        return total;
    }
    return add_or_max(total, entries_serialized_size(
                                 transformation.parameters));
}

} // namespace

std::uint32_t grid_type_value(GridType type) noexcept {
    return static_cast<std::uint32_t>(type);
}

bool is_known_grid_type(std::uint32_t type) noexcept {
    switch (static_cast<GridType>(type)) {
    case GridType::GeoidHeightGrid:
    case GridType::HorizontalShiftGrid:
    case GridType::VerticalShiftGrid:
    case GridType::CombinedTransformationGrid:
    case GridType::GenericScalarGrid:
        return true;
    }
    return false;
}

std::string grid_type_name(GridType type) {
    switch (type) {
    case GridType::GeoidHeightGrid:
        return "GeoidHeightGrid";
    case GridType::HorizontalShiftGrid:
        return "HorizontalShiftGrid";
    case GridType::VerticalShiftGrid:
        return "VerticalShiftGrid";
    case GridType::CombinedTransformationGrid:
        return "CombinedTransformationGrid";
    case GridType::GenericScalarGrid:
        return "GenericScalarGrid";
    }
    return "Unknown(" + hex_u32(grid_type_value(type)) + ")";
}

std::uint64_t grid_expected_value_count(
    const GridDefinition& grid) noexcept {
    std::uint64_t cells = 0;
    if (!checked_mul(grid.width, grid.height, cells)) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    std::uint64_t values = 0;
    if (!checked_mul(cells, grid.component_count, values)) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return values;
}

std::uint64_t grid_block_serialized_size(
    const GridBlock& block) noexcept {
    std::uint64_t total = kGridBlockHeaderSize;
    for (const GridDefinition& grid : block.grids) {
        total = add_or_max(total, grid_definition_serialized_size(grid));
        if (total == std::numeric_limits<std::uint64_t>::max()) {
            return total;
        }
    }
    for (const TransformationDefinition& transformation :
         block.transformations) {
        total = add_or_max(total,
                           transformation_serialized_size(transformation));
        if (total == std::numeric_limits<std::uint64_t>::max()) {
            return total;
        }
    }
    return total;
}

GridBlock read_grid_block(std::istream& input,
                          std::uint64_t payload_size) {
    if (payload_size != 0 && payload_size < kGridBlockHeaderSize) {
        throw io::BinaryIoError("Truncated Grid block payload.");
    }

    PayloadReader reader(input, payload_size);
    std::array<char, 4> magic{};
    reader.read(magic.data(), magic.size());

    GridBlock block;
    block.version_major = reader.read_u16();
    block.version_minor = reader.read_u16();
    block.flags = reader.read_u64();
    const std::uint64_t grid_count = reader.read_u64();
    const std::uint64_t transformation_count = reader.read_u64();

    ValidationResult result;
    if (std::memcmp(magic.data(), kGridBlockMagic, magic.size()) != 0) {
        result.add(ValidationCode::invalid_grid_magic,
                   "Grid block magic must be \"OPXH\".");
    }
    if (block.version_major != kGridBlockVersionMajor ||
        block.version_minor > kGridBlockVersionMinor) {
        result.add(ValidationCode::unsupported_version,
                   "Supported Grid block version is 1.0.");
    }
    if ((block.flags & ~kKnownGridFlags) != 0) {
        result.add(ValidationCode::unsupported_grid_flags,
                   "Unsupported Grid block flag bits are set.");
    }
    if (grid_count > kMaxGridDefinitions ||
        grid_count >
            static_cast<std::uint64_t>(
                std::numeric_limits<std::size_t>::max())) {
        result.add(ValidationCode::invalid_grid_payload,
                   "Grid count exceeds the reader limit.");
    }
    if (transformation_count > kMaxTransformationDefinitions ||
        transformation_count >
            static_cast<std::uint64_t>(
                std::numeric_limits<std::size_t>::max())) {
        result.add(ValidationCode::invalid_grid_payload,
                   "Transformation count exceeds the reader limit.");
    }
    throw_if_invalid(std::move(result));

    block.grids.reserve(static_cast<std::size_t>(grid_count));
    for (std::uint64_t i = 0; i < grid_count; ++i) {
        block.grids.push_back(read_grid_definition(reader));
    }

    block.transformations.reserve(
        static_cast<std::size_t>(transformation_count));
    for (std::uint64_t i = 0; i < transformation_count; ++i) {
        block.transformations.push_back(read_transformation(reader));
    }

    result = validate_grid_block(block);
    if (payload_size != 0 && reader.remaining() != 0) {
        result.add(ValidationCode::invalid_grid_payload,
                   "Grid payload has trailing bytes.");
    }
    throw_if_invalid(std::move(result));

    return block;
}

void write_grid_block(std::ostream& output, const GridBlock& block) {
    throw_if_invalid(validate_grid_block(block));

    io::write_bytes(output, kGridBlockMagic, sizeof(kGridBlockMagic));
    io::write_u16_le(output, block.version_major);
    io::write_u16_le(output, block.version_minor);
    io::write_u64_le(output, block.flags);
    io::write_u64_le(output,
                     static_cast<std::uint64_t>(block.grids.size()));
    io::write_u64_le(
        output,
        static_cast<std::uint64_t>(block.transformations.size()));

    for (const GridDefinition& grid : block.grids) {
        write_grid_definition(output, grid);
    }
    for (const TransformationDefinition& transformation :
         block.transformations) {
        write_transformation(output, transformation);
    }
}

GridBlock read_grid_block_file(const std::filesystem::path& path,
                               std::uint64_t payload_offset,
                               std::uint64_t payload_size) {
    if (payload_offset > static_cast<std::uint64_t>(
                             std::numeric_limits<std::streamoff>::max())) {
        throw io::BinaryIoError("Grid payload offset is too large to seek.");
    }

    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw io::BinaryIoError("Failed to open OPX file for reading.");
    }

    input.seekg(static_cast<std::streamoff>(payload_offset));
    if (!input) {
        throw io::BinaryIoError("Failed to seek to Grid block payload.");
    }

    return read_grid_block(input, payload_size);
}

GridBlock read_grid_block_file(const std::filesystem::path& path,
                               const BlockDescriptor& descriptor) {
    return read_grid_block_file(path, descriptor.payload_offset,
                                descriptor.payload_size);
}

} // namespace opx
