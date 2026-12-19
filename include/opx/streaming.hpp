#pragma once

#include <opx/block_directory.hpp>
#include <opx/superblock.hpp>

#include <cstdint>
#include <filesystem>
#include <list>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace opx {

enum class LayoutProfile {
    LocalOptimized,
    CloudOptimized
};

class RangeReader {
public:
    virtual ~RangeReader() = default;

    [[nodiscard]] virtual std::vector<std::uint8_t> read_range(
        std::uint64_t offset,
        std::uint64_t size) = 0;
    [[nodiscard]] virtual std::uint64_t size() const = 0;
};

class FileRangeReader final : public RangeReader {
public:
    explicit FileRangeReader(std::filesystem::path path);

    [[nodiscard]] std::vector<std::uint8_t> read_range(
        std::uint64_t offset,
        std::uint64_t size) override;
    [[nodiscard]] std::uint64_t size() const override;
    [[nodiscard]] const std::filesystem::path& path() const noexcept;

private:
    std::filesystem::path path_;
    std::uint64_t size_ = 0;
};

struct CachePolicy {
    std::uint64_t max_bytes = 0;
};

struct RangeCacheStats {
    std::uint64_t hit_count = 0;
    std::uint64_t miss_count = 0;
    std::uint64_t cached_bytes = 0;
    std::uint64_t entry_count = 0;
};

class RangeCache {
public:
    explicit RangeCache(CachePolicy policy = CachePolicy{});

    [[nodiscard]] std::optional<std::vector<std::uint8_t>> get(
        std::uint64_t offset,
        std::uint64_t size);
    void put(std::uint64_t offset,
             std::uint64_t size,
             std::vector<std::uint8_t> bytes);
    void clear();

    [[nodiscard]] RangeCacheStats stats() const noexcept;
    [[nodiscard]] std::uint64_t max_bytes() const noexcept;

private:
    struct Entry {
        std::uint64_t offset = 0;
        std::uint64_t size = 0;
        std::vector<std::uint8_t> bytes;
    };

    CachePolicy policy_;
    std::list<Entry> entries_;
    std::uint64_t cached_bytes_ = 0;
    std::uint64_t hit_count_ = 0;
    std::uint64_t miss_count_ = 0;
};

class CachedRangeReader final : public RangeReader {
public:
    CachedRangeReader(std::shared_ptr<RangeReader> source,
                      CachePolicy policy);

    [[nodiscard]] std::vector<std::uint8_t> read_range(
        std::uint64_t offset,
        std::uint64_t size) override;
    [[nodiscard]] std::uint64_t size() const override;
    [[nodiscard]] RangeCacheStats cache_stats() const noexcept;
    void clear_cache();

private:
    std::shared_ptr<RangeReader> source_;
    RangeCache cache_;
};

class HttpRangeReader : public RangeReader {
public:
    explicit HttpRangeReader(std::string url);

    [[nodiscard]] std::vector<std::uint8_t> read_range(
        std::uint64_t offset,
        std::uint64_t size) override;
    [[nodiscard]] std::uint64_t size() const override;
    [[nodiscard]] const std::string& url() const noexcept;

private:
    std::string url_;
};

struct CloudLayoutReport {
    std::uint64_t file_size = 0;
    std::uint64_t root_directory_offset = 0;
    std::uint64_t spatial_index_offset = 0;
    std::vector<std::string> block_order;
    std::vector<std::string> messages;
    bool satisfies_cloud_optimized = true;
};

[[nodiscard]] const char* layout_profile_name(LayoutProfile profile) noexcept;
[[nodiscard]] CloudLayoutReport check_cloud_layout(
    const OpxSuperblock& superblock,
    const RootDirectory& directory);
[[nodiscard]] CloudLayoutReport check_cloud_layout(
    const std::shared_ptr<RangeReader>& reader);
[[nodiscard]] CloudLayoutReport check_cloud_layout_file(
    const std::filesystem::path& path);

} // namespace opx
