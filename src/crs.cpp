#include <opx/crs.hpp>

#include <opx/binary_io.hpp>
#include <opx/validation.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <ios>
#include <limits>
#include <string>
#include <utility>

namespace opx {

namespace {

std::uint64_t padded_string_size(std::uint64_t byte_size) noexcept {
    const std::uint64_t padding = (8U - (byte_size % 8U)) % 8U;
    return 8U + byte_size + padding;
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
            throw io::BinaryIoError("Truncated CRS block payload.");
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

std::string read_string(PayloadReader& reader, const char* field_name) {
    const std::uint64_t byte_length = reader.read_u64();
    if (byte_length > kMaxCrsStringBytes ||
        byte_length >
            static_cast<std::uint64_t>(
                std::numeric_limits<std::size_t>::max())) {
        throw OpxFormatError(single_error(
            ValidationCode::invalid_crs_payload,
            std::string(field_name) + " string is too large."));
    }

    std::string value(static_cast<std::size_t>(byte_length), '\0');
    if (!value.empty()) {
        reader.read(value.data(), value.size());
    }

    const std::uint64_t padding = (8U - (byte_length % 8U)) % 8U;
    std::array<char, 8> padding_bytes{};
    if (padding != 0) {
        reader.read(padding_bytes.data(), static_cast<std::size_t>(padding));
        const bool all_zero = std::all_of(
            padding_bytes.begin(),
            padding_bytes.begin() + static_cast<std::ptrdiff_t>(padding),
            [](char value_byte) { return value_byte == '\0'; });
        if (!all_zero) {
            throw OpxFormatError(single_error(
                ValidationCode::nonzero_alignment_padding,
                std::string(field_name) + " string padding must be zero."));
        }
    }

    return value;
}

void write_string(std::ostream& output, const std::string& value) {
    io::write_u64_le(output, static_cast<std::uint64_t>(value.size()));
    if (!value.empty()) {
        io::write_bytes(output, value.data(), value.size());
    }

    const std::uint64_t padding = (8U - (value.size() % 8U)) % 8U;
    const std::array<char, 8> padding_bytes{};
    if (padding != 0) {
        io::write_bytes(output, padding_bytes.data(),
                        static_cast<std::size_t>(padding));
    }
}

void write_scale(std::ostream& output, const RationalScale& scale) {
    io::write_i64_le(output, scale.numerator);
    io::write_i64_le(output, scale.denominator);
}

RationalScale read_scale(PayloadReader& reader) {
    RationalScale scale;
    scale.numerator = reader.read_i64();
    scale.denominator = reader.read_i64();
    return scale;
}

void write_coordinate_model(std::ostream& output,
                            const CoordinateModel& model) {
    io::write_i64_le(output, model.crs_origin.x);
    io::write_i64_le(output, model.crs_origin.y);
    io::write_i64_le(output, model.crs_origin.z);
    write_scale(output, model.scale_x);
    write_scale(output, model.scale_y);
    write_scale(output, model.scale_z);
}

CoordinateModel read_coordinate_model(PayloadReader& reader) {
    CoordinateModel model;
    model.crs_origin.x = reader.read_i64();
    model.crs_origin.y = reader.read_i64();
    model.crs_origin.z = reader.read_i64();
    model.scale_x = read_scale(reader);
    model.scale_y = read_scale(reader);
    model.scale_z = read_scale(reader);
    return model;
}

} // namespace

std::uint64_t crs_block_serialized_size(const CrsBlock& crs) noexcept {
    std::uint64_t total = kCrsFixedPayloadSize;
    const std::uint64_t string_sizes[] = {
        static_cast<std::uint64_t>(crs.wkt2.size()),
        static_cast<std::uint64_t>(crs.projjson.size()),
        static_cast<std::uint64_t>(crs.vertical_crs.size()),
        static_cast<std::uint64_t>(crs.local_engineering_crs_name.size()),
        static_cast<std::uint64_t>(crs.coordinate_model.unit_name.size())};

    for (const std::uint64_t string_size : string_sizes) {
        std::uint64_t next = 0;
        if (!checked_add(total, padded_string_size(string_size), next)) {
            return std::numeric_limits<std::uint64_t>::max();
        }
        total = next;
    }
    return total;
}

CrsBlock read_crs_block(std::istream& input, std::uint64_t payload_size) {
    if (payload_size != 0 && payload_size < kCrsFixedPayloadSize) {
        throw io::BinaryIoError("Truncated CRS block payload.");
    }

    PayloadReader reader(input, payload_size);
    std::array<char, 4> magic{};
    reader.read(magic.data(), magic.size());

    CrsBlock crs;
    crs.version_major = reader.read_u16();
    crs.version_minor = reader.read_u16();
    crs.flags = reader.read_u64();
    crs.epsg_code = reader.read_u32();

    std::uint8_t epoch_present = 0;
    reader.read(&epoch_present, sizeof(epoch_present));

    std::array<char, 3> reserved{};
    reader.read(reserved.data(), reserved.size());
    crs.coordinate_epoch = reader.read_f64();
    crs.coordinate_model = read_coordinate_model(reader);

    crs.wkt2 = read_string(reader, "wkt2");
    crs.projjson = read_string(reader, "projjson");
    crs.vertical_crs = read_string(reader, "vertical_crs");
    crs.local_engineering_crs_name =
        read_string(reader, "local_engineering_crs_name");
    crs.coordinate_model.unit_name = read_string(reader, "unit_name");

    ValidationResult result;
    if (std::memcmp(magic.data(), kCrsBlockMagic, magic.size()) != 0) {
        result.add(ValidationCode::invalid_crs_magic,
                   "CRS block magic must be \"OPXC\".");
    }
    if (epoch_present > 1U) {
        result.add(ValidationCode::invalid_crs_payload,
                   "CRS coordinate_epoch_present must be 0 or 1.");
    }
    crs.coordinate_epoch_present = epoch_present != 0;
    if (!std::all_of(reserved.begin(), reserved.end(),
                     [](char value) { return value == '\0'; })) {
        result.add(ValidationCode::nonzero_reserved_bytes,
                   "CRS reserved bytes must be zero.");
    }
    if (payload_size != 0 && reader.remaining() != 0) {
        result.add(ValidationCode::invalid_crs_payload,
                   "CRS payload has trailing bytes.");
    }
    result.merge(validate_crs_block(crs));
    throw_if_invalid(std::move(result));

    return crs;
}

void write_crs_block(std::ostream& output, const CrsBlock& crs) {
    throw_if_invalid(validate_crs_block(crs));

    io::write_bytes(output, kCrsBlockMagic, sizeof(kCrsBlockMagic));
    io::write_u16_le(output, crs.version_major);
    io::write_u16_le(output, crs.version_minor);
    io::write_u64_le(output, crs.flags);
    io::write_u32_le(output, crs.epsg_code);

    const std::uint8_t epoch_present =
        crs.coordinate_epoch_present ? 1U : 0U;
    io::write_bytes(output, &epoch_present, sizeof(epoch_present));

    const std::array<char, 3> reserved{};
    io::write_bytes(output, reserved.data(), reserved.size());
    io::write_f64_le(output, crs.coordinate_epoch);
    write_coordinate_model(output, crs.coordinate_model);

    write_string(output, crs.wkt2);
    write_string(output, crs.projjson);
    write_string(output, crs.vertical_crs);
    write_string(output, crs.local_engineering_crs_name);
    write_string(output, crs.coordinate_model.unit_name);
}

CrsBlock read_crs_block_file(const std::filesystem::path& path,
                             std::uint64_t payload_offset,
                             std::uint64_t payload_size) {
    if (payload_offset > static_cast<std::uint64_t>(
                             std::numeric_limits<std::streamoff>::max())) {
        throw io::BinaryIoError("CRS payload offset is too large to seek.");
    }

    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw io::BinaryIoError("Failed to open OPX file for reading.");
    }

    input.seekg(static_cast<std::streamoff>(payload_offset));
    if (!input) {
        throw io::BinaryIoError("Failed to seek to CRS block payload.");
    }

    return read_crs_block(input, payload_size);
}

CrsBlock read_crs_block_file(const std::filesystem::path& path,
                             const BlockDescriptor& descriptor) {
    return read_crs_block_file(path, descriptor.payload_offset,
                               descriptor.payload_size);
}

} // namespace opx
