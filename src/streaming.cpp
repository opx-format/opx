#include <opx/streaming.hpp>

#include <opx/binary_io.hpp>
#include <opx/validation.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>
#include <list>
#include <limits>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace opx {

namespace {

constexpr std::uint64_t kNearBeginningLimit = 1024ULL * 1024ULL;

bool checked_end(std::uint64_t offset,
                 std::uint64_t size,
                 std::uint64_t& end) noexcept {
    if (size > std::numeric_limits<std::uint64_t>::max() - offset) {
        return false;
    }
    end = offset + size;
    return true;
}

std::string bytes_to_string(const std::vector<std::uint8_t>& bytes) {
    return std::string(bytes.begin(), bytes.end());
}

std::uint32_t read_descriptor_count_from_header(
    const std::vector<std::uint8_t>& header_bytes) {
    std::istringstream input(bytes_to_string(header_bytes), std::ios::binary);
    std::array<char, 4> magic{};
    io::read_bytes(input, magic.data(), magic.size());
    (void)io::read_u16_le(input);
    (void)io::read_u16_le(input);
    return io::read_u32_le(input);
}

RootDirectory read_root_directory_from_reader(
    const std::shared_ptr<RangeReader>& reader,
    std::uint64_t directory_offset) {
    const std::vector<std::uint8_t> header =
        reader->read_range(directory_offset, kRootDirectoryHeaderSize);
    const std::uint32_t descriptor_count =
        read_descriptor_count_from_header(header);
    const std::uint64_t directory_size =
        root_directory_serialized_size(descriptor_count);
    const std::vector<std::uint8_t> bytes =
        reader->read_range(directory_offset, directory_size);
    std::istringstream input(bytes_to_string(bytes), std::ios::binary);
    return read_root_directory(input, reader->size(), directory_offset);
}

bool is_heavy_payload(std::uint32_t block_type) noexcept {
    return block_type == block_type_value(BlockType::PointTile) ||
           block_type == block_type_value(BlockType::Image) ||
           block_type == block_type_value(BlockType::VectorLayer) ||
           block_type == block_type_value(BlockType::Grid);
}

void add_message(CloudLayoutReport& report, std::string message) {
    report.satisfies_cloud_optimized = false;
    report.messages.push_back(std::move(message));
}

} // namespace

FileRangeReader::FileRangeReader(std::filesystem::path path)
    : path_(std::move(path)),
      size_(static_cast<std::uint64_t>(std::filesystem::file_size(path_))) {}

std::vector<std::uint8_t> FileRangeReader::read_range(
    std::uint64_t offset,
    std::uint64_t size) {
    std::uint64_t end = 0;
    if (!checked_end(offset, size, end) || end > size_) {
        throw io::BinaryIoError("Requested OPX byte range is outside the file.");
    }
    if (size >
        static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max())) {
        throw io::BinaryIoError("Requested OPX byte range is too large.");
    }
    if (offset >
        static_cast<std::uint64_t>(std::numeric_limits<std::streamoff>::max())) {
        throw io::BinaryIoError("Requested OPX byte range offset is too large.");
    }

    std::ifstream input(path_, std::ios::binary);
    if (!input) {
        throw io::BinaryIoError("Failed to open OPX file for range read.");
    }

    input.seekg(static_cast<std::streamoff>(offset));
    if (!input) {
        throw io::BinaryIoError("Failed to seek to OPX byte range.");
    }

    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    if (!bytes.empty()) {
        io::read_bytes(input, bytes.data(), bytes.size());
    }
    return bytes;
}

std::uint64_t FileRangeReader::size() const {
    return size_;
}

const std::filesystem::path& FileRangeReader::path() const noexcept {
    return path_;
}

RangeCache::RangeCache(CachePolicy policy)
    : policy_(policy) {}

std::optional<std::vector<std::uint8_t>> RangeCache::get(
    std::uint64_t offset,
    std::uint64_t size) {
    const auto found = std::find_if(
        entries_.begin(), entries_.end(),
        [offset, size](const Entry& entry) {
            return entry.offset == offset && entry.size == size;
        });
    if (found == entries_.end()) {
        ++miss_count_;
        return std::nullopt;
    }

    ++hit_count_;
    std::vector<std::uint8_t> bytes = found->bytes;
    entries_.splice(entries_.begin(), entries_, found);
    return bytes;
}

void RangeCache::put(std::uint64_t offset,
                     std::uint64_t size,
                     std::vector<std::uint8_t> bytes) {
    if (policy_.max_bytes == 0 ||
        size == 0 ||
        bytes.size() != size ||
        size > policy_.max_bytes) {
        return;
    }

    const auto found = std::find_if(
        entries_.begin(), entries_.end(),
        [offset, size](const Entry& entry) {
            return entry.offset == offset && entry.size == size;
        });
    if (found != entries_.end()) {
        cached_bytes_ -= found->size;
        entries_.erase(found);
    }

    while (!entries_.empty() &&
           size > policy_.max_bytes - cached_bytes_) {
        cached_bytes_ -= entries_.back().size;
        entries_.pop_back();
    }

    entries_.push_front(Entry{offset, size, std::move(bytes)});
    cached_bytes_ += size;
}

void RangeCache::clear() {
    entries_.clear();
    cached_bytes_ = 0;
}

RangeCacheStats RangeCache::stats() const noexcept {
    return RangeCacheStats{hit_count_,
                           miss_count_,
                           cached_bytes_,
                           static_cast<std::uint64_t>(entries_.size())};
}

std::uint64_t RangeCache::max_bytes() const noexcept {
    return policy_.max_bytes;
}

CachedRangeReader::CachedRangeReader(std::shared_ptr<RangeReader> source,
                                     CachePolicy policy)
    : source_(std::move(source)), cache_(policy) {
    if (!source_) {
        throw std::invalid_argument("CachedRangeReader source must not be null.");
    }
}

std::vector<std::uint8_t> CachedRangeReader::read_range(
    std::uint64_t offset,
    std::uint64_t size) {
    if (std::optional<std::vector<std::uint8_t>> cached =
            cache_.get(offset, size)) {
        return *cached;
    }

    std::vector<std::uint8_t> bytes = source_->read_range(offset, size);
    cache_.put(offset, size, bytes);
    return bytes;
}

std::uint64_t CachedRangeReader::size() const {
    return source_->size();
}

RangeCacheStats CachedRangeReader::cache_stats() const noexcept {
    return cache_.stats();
}

void CachedRangeReader::clear_cache() {
    cache_.clear();
}

HttpRangeReader::HttpRangeReader(std::string url)
    : url_(std::move(url)) {
#if !OPX_ENABLE_HTTP
    throw std::runtime_error(
        "HTTP range support is not built. Reconfigure with OPX_ENABLE_HTTP=ON "
        "and an HTTP backend when one is available.");
#else
    throw std::runtime_error(
        "HTTP range support was requested, but no HTTP backend is implemented "
        "in this build.");
#endif
}

std::vector<std::uint8_t> HttpRangeReader::read_range(
    std::uint64_t,
    std::uint64_t) {
    throw std::runtime_error("HTTP range reader is unavailable.");
}

std::uint64_t HttpRangeReader::size() const {
    throw std::runtime_error("HTTP range reader is unavailable.");
}

const std::string& HttpRangeReader::url() const noexcept {
    return url_;
}

const char* layout_profile_name(LayoutProfile profile) noexcept {
    switch (profile) {
    case LayoutProfile::LocalOptimized:
        return "local";
    case LayoutProfile::CloudOptimized:
        return "cloud";
    }
    return "unknown";
}

CloudLayoutReport check_cloud_layout(const OpxSuperblock& superblock,
                                     const RootDirectory& directory) {
    CloudLayoutReport report;
    report.file_size = superblock.file_size;
    report.root_directory_offset = superblock.root_directory_offset;
    report.spatial_index_offset = superblock.spatial_index_offset;

    if (superblock.header_size != kSuperblockSerializedSize) {
        add_message(report, "Superblock must use the fixed OPX header at offset 0.");
    }
    if (superblock.root_directory_offset != kSuperblockSerializedSize) {
        add_message(report, "RootDirectory should immediately follow the Superblock.");
    }
    if (superblock.root_directory_offset > kNearBeginningLimit) {
        add_message(report, "RootDirectory is not near the beginning of the file.");
    }

    std::uint64_t first_heavy_offset = std::numeric_limits<std::uint64_t>::max();
    for (const BlockDescriptor& descriptor : directory.descriptors) {
        report.block_order.push_back(block_type_name(descriptor.block_type));
        if (is_heavy_payload(descriptor.block_type) &&
            descriptor.payload_size != 0) {
            first_heavy_offset =
                std::min(first_heavy_offset, descriptor.payload_offset);
        }

        if ((descriptor.payload_offset % kSuperblockAlignment) != 0) {
            add_message(report,
                        block_type_name(descriptor.block_type) +
                            " payload offset is not 8-byte aligned.");
        }
        std::uint64_t payload_end = 0;
        if (!checked_end(descriptor.payload_offset,
                         descriptor.payload_size,
                         payload_end) ||
            payload_end > superblock.file_size) {
            add_message(report,
                        block_type_name(descriptor.block_type) +
                            " payload range is outside the file.");
        }
        if (descriptor.block_type == block_type_value(BlockType::PointTile) &&
            descriptor.payload_size == 0) {
            add_message(report,
                        "PointTile payloads should be individually range-readable.");
        }
    }

    const auto should_precede_heavy = [&](BlockType type,
                                          const char* name) {
        for (const BlockDescriptor& descriptor : directory.descriptors) {
            if (descriptor.block_type == block_type_value(type) &&
                first_heavy_offset != std::numeric_limits<std::uint64_t>::max() &&
                descriptor.payload_offset > first_heavy_offset) {
                add_message(report,
                            std::string(name) +
                                " should appear before heavy payload blocks.");
            }
        }
    };

    should_precede_heavy(BlockType::Crs, "CRS");
    should_precede_heavy(BlockType::Metadata, "Metadata");
    should_precede_heavy(BlockType::SpatialIndex, "SpatialIndex");
    should_precede_heavy(BlockType::LodSummary, "LodSummary");

    if (superblock.spatial_index_offset != 0) {
        if (superblock.spatial_index_offset > kNearBeginningLimit &&
            first_heavy_offset == std::numeric_limits<std::uint64_t>::max()) {
            add_message(report,
                        "SpatialIndex is not near the beginning of the file.");
        }
        if (first_heavy_offset != std::numeric_limits<std::uint64_t>::max() &&
            superblock.spatial_index_offset > first_heavy_offset) {
            add_message(report,
                        "SpatialIndex should be before PointTile and other heavy payloads.");
        }
    }

    if (report.messages.empty()) {
        report.messages.push_back("CloudOptimized recommendations satisfied.");
    }
    return report;
}

CloudLayoutReport check_cloud_layout(
    const std::shared_ptr<RangeReader>& reader) {
    if (!reader) {
        throw std::invalid_argument("RangeReader must not be null.");
    }
    const std::vector<std::uint8_t> superblock_bytes =
        reader->read_range(0, kSuperblockSerializedSize);
    std::istringstream input(bytes_to_string(superblock_bytes),
                             std::ios::binary);
    const OpxSuperblock superblock = read_superblock(input, reader->size());
    const RootDirectory directory = read_root_directory_from_reader(
        reader, superblock.root_directory_offset);
    return check_cloud_layout(superblock, directory);
}

CloudLayoutReport check_cloud_layout_file(const std::filesystem::path& path) {
    return check_cloud_layout(std::make_shared<FileRangeReader>(path));
}

} // namespace opx
