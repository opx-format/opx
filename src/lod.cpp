#include <opx/lod.hpp>

#include <opx/binary_io.hpp>
#include <opx/validation.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <ios>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>

namespace opx {

namespace {

bool checked_add(std::uint64_t left,
                 std::uint64_t right,
                 std::uint64_t& result) noexcept {
    if (right > std::numeric_limits<std::uint64_t>::max() - left) {
        return false;
    }
    result = left + right;
    return true;
}

std::uint64_t padded_u32_array_size(std::uint64_t count) noexcept {
    if (count > std::numeric_limits<std::uint64_t>::max() / 4U) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    std::uint64_t bytes = count * 4U;
    const std::uint64_t padding = (8U - (bytes % 8U)) % 8U;
    if (padding > std::numeric_limits<std::uint64_t>::max() - bytes) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return bytes + padding;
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

    void align_to_8(const char* field_name) {
        const std::uint64_t padding = (8U - (offset_ % 8U)) % 8U;
        std::array<char, 8> padding_bytes{};
        if (padding == 0) {
            return;
        }

        read(padding_bytes.data(), static_cast<std::size_t>(padding));
        const bool all_zero = std::all_of(
            padding_bytes.begin(),
            padding_bytes.begin() + static_cast<std::ptrdiff_t>(padding),
            [](char value) { return value == '\0'; });
        if (!all_zero) {
            throw OpxFormatError(single_error(
                ValidationCode::nonzero_alignment_padding,
                std::string(field_name) + " alignment padding must be zero."));
        }
    }

private:
    void require(std::uint64_t size) const {
        if (bounded_ && size > remaining_) {
            throw io::BinaryIoError("Truncated LodSummary payload.");
        }
    }

    void consume(std::uint64_t size) noexcept {
        offset_ += size;
        if (bounded_) {
            remaining_ -= size;
        }
    }

    std::istream& input_;
    bool bounded_;
    std::uint64_t remaining_;
    std::uint64_t offset_ = 0;
};

void write_padding_to_8(std::ostream& output, std::uint64_t byte_count) {
    const std::uint64_t padding = (8U - (byte_count % 8U)) % 8U;
    const std::array<char, 8> bytes{};
    if (padding != 0) {
        io::write_bytes(output, bytes.data(),
                        static_cast<std::size_t>(padding));
    }
}

} // namespace

std::string lod_mode_name(LodMode mode) {
    switch (mode) {
    case LodMode::FullResolution:
        return "full";
    case LodMode::Coarse:
        return "coarse";
    case LodMode::Adaptive:
        return "adaptive";
    }
    return "unknown";
}

std::uint64_t lod_summary_block_serialized_size(
    const LodSummaryBlock& block) noexcept {
    std::uint64_t total = kLodSummaryHeaderSize;
    for (const LodSummary& summary : block.summaries) {
        std::uint64_t next = 0;
        if (!checked_add(total, kLodSummaryFixedSize, next)) {
            return std::numeric_limits<std::uint64_t>::max();
        }
        total = next;
        if (!checked_add(total,
                         padded_u32_array_size(summary.sample_indices.size()),
                         next)) {
            return std::numeric_limits<std::uint64_t>::max();
        }
        total = next;
    }
    return total;
}

std::vector<std::uint32_t> generate_lod_sample_indices(
    std::uint64_t point_count,
    std::uint32_t lod_level,
    std::uint64_t max_sample_count) {
    if (lod_level == 0 || point_count == 0) {
        return {};
    }
    if (point_count >
        static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max()) +
            1ULL) {
        throw std::out_of_range(
            "LOD sample indices require point_count to fit uint32 indices.");
    }

    std::uint64_t stride = 1ULL;
    if (lod_level >= 63U) {
        stride = std::numeric_limits<std::uint64_t>::max();
    } else {
        stride <<= lod_level;
    }
    if (max_sample_count != 0 && point_count > max_sample_count) {
        const std::uint64_t capped_stride =
            point_count / max_sample_count +
            ((point_count % max_sample_count) != 0 ? 1U : 0U);
        stride = std::max(stride, capped_stride);
    }

    std::vector<std::uint32_t> indices;
    for (std::uint64_t i = 0; i < point_count; i += stride) {
        indices.push_back(static_cast<std::uint32_t>(i));
        if (stride == std::numeric_limits<std::uint64_t>::max()) {
            break;
        }
    }
    if (indices.empty()) {
        indices.push_back(0);
    }
    return indices;
}

void add_lod_summaries_for_tile(
    LodSummaryBlock& block,
    const std::array<std::uint8_t, 16>& point_tile_uuid,
    std::uint64_t point_count,
    std::uint32_t max_lod_level,
    std::uint64_t max_samples_per_level) {
    if (point_count == 0) {
        return;
    }
    for (std::uint32_t level = 1; level <= max_lod_level; ++level) {
        LodSummary summary;
        summary.point_tile_uuid = point_tile_uuid;
        summary.lod_level = level;
        summary.represented_point_count = point_count;
        summary.sample_indices =
            generate_lod_sample_indices(point_count,
                                        level,
                                        max_samples_per_level);
        summary.sample_point_count =
            static_cast<std::uint64_t>(summary.sample_indices.size());
        block.summaries.push_back(std::move(summary));
    }
}

LodSummaryBlock read_lod_summary_block(std::istream& input,
                                       std::uint64_t payload_size) {
    if (payload_size != 0 && payload_size < kLodSummaryHeaderSize) {
        throw io::BinaryIoError("Truncated LodSummary payload.");
    }

    PayloadReader reader(input, payload_size);
    std::array<char, 4> magic{};
    reader.read(magic.data(), magic.size());

    LodSummaryBlock block;
    block.version_major = reader.read_u16();
    block.version_minor = reader.read_u16();
    block.flags = reader.read_u64();
    const std::uint64_t summary_count = reader.read_u64();

    ValidationResult result;
    if (std::memcmp(magic.data(), kLodSummaryMagic, magic.size()) != 0) {
        result.add(ValidationCode::invalid_lod_magic,
                   "LodSummary magic must be \"OPXL\".");
    }
    if (summary_count > kMaxLodSummaries) {
        result.add(ValidationCode::invalid_lod_payload,
                   "LodSummary count exceeds the reader limit.");
    }
    throw_if_invalid(std::move(result));

    block.summaries.reserve(static_cast<std::size_t>(summary_count));
    for (std::uint64_t i = 0; i < summary_count; ++i) {
        LodSummary summary;
        reader.read(summary.point_tile_uuid.data(),
                    summary.point_tile_uuid.size());
        summary.lod_level = reader.read_u32();
        const std::uint32_t reserved = reader.read_u32();
        summary.represented_point_count = reader.read_u64();
        summary.sample_point_count = reader.read_u64();
        if (reserved != 0) {
            result.add(ValidationCode::nonzero_reserved_bytes,
                       "LodSummary reserved bytes must be zero.");
        }
        if (summary.sample_point_count > kMaxLodSampleIndices ||
            summary.sample_point_count >
                static_cast<std::uint64_t>(
                    std::numeric_limits<std::size_t>::max())) {
            result.add(ValidationCode::invalid_lod_payload,
                       "LodSummary sample index count exceeds the reader "
                       "limit.");
        }
        throw_if_invalid(std::move(result));
        result = ValidationResult{};

        summary.sample_indices.reserve(
            static_cast<std::size_t>(summary.sample_point_count));
        for (std::uint64_t j = 0; j < summary.sample_point_count; ++j) {
            summary.sample_indices.push_back(reader.read_u32());
        }
        reader.align_to_8("lod.sample_indices");
        block.summaries.push_back(std::move(summary));
    }

    result = validate_lod_summary_block(block);
    if (payload_size != 0 && reader.remaining() != 0) {
        result.add(ValidationCode::invalid_lod_payload,
                   "LodSummary payload has trailing bytes.");
    }
    throw_if_invalid(std::move(result));
    return block;
}

void write_lod_summary_block(std::ostream& output,
                             const LodSummaryBlock& block) {
    throw_if_invalid(validate_lod_summary_block(block));

    io::write_bytes(output, kLodSummaryMagic, sizeof(kLodSummaryMagic));
    io::write_u16_le(output, block.version_major);
    io::write_u16_le(output, block.version_minor);
    io::write_u64_le(output, block.flags);
    io::write_u64_le(output,
                     static_cast<std::uint64_t>(block.summaries.size()));

    for (const LodSummary& summary : block.summaries) {
        io::write_bytes(output, summary.point_tile_uuid.data(),
                        summary.point_tile_uuid.size());
        io::write_u32_le(output, summary.lod_level);
        io::write_u32_le(output, 0);
        io::write_u64_le(output, summary.represented_point_count);
        io::write_u64_le(output, summary.sample_point_count);
        for (const std::uint32_t index : summary.sample_indices) {
            io::write_u32_le(output, index);
        }
        write_padding_to_8(output,
                           static_cast<std::uint64_t>(
                               summary.sample_indices.size()) *
                               4U);
    }
}

LodSummaryBlock read_lod_summary_block_file(
    const std::filesystem::path& path,
    std::uint64_t payload_offset,
    std::uint64_t payload_size) {
    if (payload_offset >
        static_cast<std::uint64_t>(std::numeric_limits<std::streamoff>::max())) {
        throw io::BinaryIoError(
            "LodSummary payload offset is too large to seek.");
    }

    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw io::BinaryIoError("Failed to open OPX file for LodSummary.");
    }
    input.seekg(static_cast<std::streamoff>(payload_offset));
    if (!input) {
        throw io::BinaryIoError("Failed to seek to LodSummary payload.");
    }
    return read_lod_summary_block(input, payload_size);
}

LodSummaryBlock read_lod_summary_block_file(
    const std::filesystem::path& path,
    const BlockDescriptor& descriptor) {
    return read_lod_summary_block_file(path,
                                       descriptor.payload_offset,
                                       descriptor.payload_size);
}

} // namespace opx
