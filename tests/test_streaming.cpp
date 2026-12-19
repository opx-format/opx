#include <opx/opx.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

struct TestContext {
    int failures = 0;

    void expect(bool condition, const char* message) {
        if (!condition) {
            std::cerr << "FAIL: " << message << '\n';
            ++failures;
        }
    }
};

struct ReadRange {
    std::uint64_t offset = 0;
    std::uint64_t size = 0;
};

class CountingRangeReader final : public opx::RangeReader {
public:
    explicit CountingRangeReader(std::filesystem::path path)
        : file_(std::make_shared<opx::FileRangeReader>(std::move(path))) {}

    std::vector<std::uint8_t> read_range(std::uint64_t offset,
                                         std::uint64_t size) override {
        reads.push_back(ReadRange{offset, size});
        return file_->read_range(offset, size);
    }

    std::uint64_t size() const override {
        return file_->size();
    }

    std::vector<ReadRange> reads;

private:
    std::shared_ptr<opx::FileRangeReader> file_;
};

class InMemoryRangeReader final : public opx::RangeReader {
public:
    explicit InMemoryRangeReader(std::vector<std::uint8_t> bytes)
        : bytes_(std::move(bytes)) {}

    std::vector<std::uint8_t> read_range(std::uint64_t offset,
                                         std::uint64_t size) override {
        ++read_count;
        if (offset > bytes_.size() || size > bytes_.size() - offset) {
            throw opx::io::BinaryIoError("In-memory range outside data.");
        }
        return std::vector<std::uint8_t>(
            bytes_.begin() + static_cast<std::ptrdiff_t>(offset),
            bytes_.begin() + static_cast<std::ptrdiff_t>(offset + size));
    }

    std::uint64_t size() const override {
        return static_cast<std::uint64_t>(bytes_.size());
    }

    std::uint64_t read_count = 0;

private:
    std::vector<std::uint8_t> bytes_;
};

std::filesystem::path test_path(const std::string& name) {
    return std::filesystem::current_path() / name;
}

void write_bytes_file(const std::filesystem::path& path) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    for (int i = 0; i < 16; ++i) {
        const unsigned char value = static_cast<unsigned char>(i);
        output.write(reinterpret_cast<const char*>(&value), 1);
    }
}

opx::DatasetBuilderOptions make_options(const std::filesystem::path& path,
                                        opx::LayoutProfile profile) {
    opx::DatasetBuilderOptions options;
    options.output_path = path;
    options.layout_profile = profile;
    options.tiles_per_axis = 2;
    options.with_lod = true;
    options.crs.local_engineering_crs_name = "OPX streaming test CRS";
    options.crs.coordinate_model.unit_name = "integer_unit";
    options.crs.coordinate_model.scale_x = opx::RationalScale{1, 1};
    options.crs.coordinate_model.scale_y = opx::RationalScale{1, 1};
    options.crs.coordinate_model.scale_z = opx::RationalScale{1, 1};
    options.metadata.set_string("format.name", "OPX");
    options.metadata.set_string("test.name", "streaming");
    return options;
}

std::vector<opx::BuildPoint> make_points() {
    std::vector<opx::BuildPoint> points;
    for (std::int64_t i = 0; i < 12; ++i) {
        opx::BuildPoint point;
        point.x = i * 100;
        point.y = (i % 3) * 100;
        point.z = 0;
        point.classification = static_cast<std::uint8_t>(2 + (i % 4));
        points.push_back(point);
    }
    return points;
}

opx::DatasetBuildResult write_dataset(const std::filesystem::path& path,
                                      opx::LayoutProfile profile) {
    std::filesystem::remove(path);
    opx::DatasetBuilder builder(make_options(path, profile));
    builder.add_points(make_points());
    return builder.write();
}

opx::DatasetBuildResult write_dataset_with_integrity(
    const std::filesystem::path& path,
    opx::LayoutProfile profile) {
    std::filesystem::remove(path);
    opx::DatasetBuilderOptions options = make_options(path, profile);
    options.with_integrity = true;
    opx::DatasetBuilder builder(options);
    builder.add_points(make_points());
    return builder.write();
}

bool ranges_intersect(std::uint64_t left_offset,
                      std::uint64_t left_size,
                      std::uint64_t right_offset,
                      std::uint64_t right_size) {
    const std::uint64_t left_end = left_offset + left_size;
    const std::uint64_t right_end = right_offset + right_size;
    return left_offset < right_end && right_offset < left_end;
}

void test_file_range_reader_reads_bytes(TestContext& context) {
    const std::filesystem::path path = test_path("opx-range-bytes.bin");
    write_bytes_file(path);

    opx::FileRangeReader reader(path);
    const std::vector<std::uint8_t> bytes = reader.read_range(4, 4);
    context.expect(bytes == std::vector<std::uint8_t>({4, 5, 6, 7}),
                   "FileRangeReader returns the requested bytes");
    std::filesystem::remove(path);
}

void test_file_range_reader_rejects_out_of_range(TestContext& context) {
    const std::filesystem::path path = test_path("opx-range-oob.bin");
    write_bytes_file(path);

    opx::FileRangeReader reader(path);
    bool threw = false;
    try {
        (void)reader.read_range(14, 4);
    } catch (const opx::io::BinaryIoError&) {
        threw = true;
    }
    context.expect(threw, "FileRangeReader rejects out-of-range reads");
    std::filesystem::remove(path);
}

void test_range_cache_stores_and_retrieves(TestContext& context) {
    opx::RangeCache cache(opx::CachePolicy{16});
    cache.put(4, 3, std::vector<std::uint8_t>{4, 5, 6});

    const std::optional<std::vector<std::uint8_t>> hit = cache.get(4, 3);
    context.expect(hit.has_value() &&
                       *hit == std::vector<std::uint8_t>({4, 5, 6}),
                   "RangeCache returns an exact cached range");

    const std::optional<std::vector<std::uint8_t>> miss = cache.get(4, 2);
    context.expect(!miss.has_value(),
                   "RangeCache misses different offset/size pairs");

    const opx::RangeCacheStats stats = cache.stats();
    context.expect(stats.hit_count == 1, "RangeCache tracks hits");
    context.expect(stats.miss_count == 1, "RangeCache tracks misses");
    context.expect(stats.cached_bytes == 3,
                   "RangeCache tracks cached bytes");
    context.expect(stats.entry_count == 1,
                   "RangeCache tracks entry count");
}

void test_range_cache_evicts_lru_entries(TestContext& context) {
    opx::RangeCache cache(opx::CachePolicy{6});
    cache.put(0, 3, std::vector<std::uint8_t>{0, 1, 2});
    cache.put(3, 3, std::vector<std::uint8_t>{3, 4, 5});

    (void)cache.get(0, 3);
    cache.put(6, 3, std::vector<std::uint8_t>{6, 7, 8});

    context.expect(!cache.get(3, 3).has_value(),
                   "RangeCache evicts the least recently used entry");
    context.expect(cache.get(0, 3).has_value(),
                   "RangeCache keeps recently used entries");
    context.expect(cache.get(6, 3).has_value(),
                   "RangeCache stores the newest entry after eviction");
    context.expect(cache.stats().cached_bytes == 6,
                   "RangeCache respects the byte budget");
}

void test_cached_range_reader_reduces_underlying_reads(TestContext& context) {
    auto source = std::make_shared<InMemoryRangeReader>(
        std::vector<std::uint8_t>{0, 1, 2, 3, 4, 5, 6, 7});
    opx::CachedRangeReader reader(source, opx::CachePolicy{32});

    const std::vector<std::uint8_t> first = reader.read_range(2, 4);
    const std::vector<std::uint8_t> second = reader.read_range(2, 4);

    context.expect(first == std::vector<std::uint8_t>({2, 3, 4, 5}),
                   "CachedRangeReader returns source bytes");
    context.expect(second == first,
                   "CachedRangeReader preserves cached bytes");
    context.expect(source->read_count == 1,
                   "CachedRangeReader avoids repeated source reads");
}

void test_cached_range_reader_stats(TestContext& context) {
    auto source = std::make_shared<InMemoryRangeReader>(
        std::vector<std::uint8_t>{0, 1, 2, 3, 4, 5, 6, 7});
    opx::CachedRangeReader reader(source, opx::CachePolicy{32});

    (void)reader.read_range(0, 4);
    (void)reader.read_range(4, 4);
    (void)reader.read_range(0, 4);

    const opx::RangeCacheStats stats = reader.cache_stats();
    context.expect(stats.hit_count == 1,
                   "CachedRangeReader exposes cache hits");
    context.expect(stats.miss_count == 2,
                   "CachedRangeReader exposes cache misses");
    context.expect(stats.cached_bytes == 8,
                   "CachedRangeReader exposes cached byte count");
    context.expect(stats.entry_count == 2,
                   "CachedRangeReader exposes cache entry count");
}

void test_http_range_reader_throws_when_unavailable(TestContext& context) {
    bool threw = false;
    std::string message;
    try {
        opx::HttpRangeReader reader("https://example.invalid/test.opx");
    } catch (const std::runtime_error& error) {
        threw = true;
        message = error.what();
    }

    context.expect(threw && message.find("HTTP") != std::string::npos,
                   "HttpRangeReader reports unavailable HTTP support");
}

void test_open_dataset_via_range_reader(TestContext& context) {
    const std::filesystem::path path = test_path("opx-range-open.opx");
    write_dataset(path, opx::LayoutProfile::LocalOptimized);

    auto reader = std::make_shared<opx::FileRangeReader>(path);
    const opx::Dataset dataset = opx::open_dataset(reader);
    context.expect(dataset.metadata().has_value(),
                   "RangeReader open reads metadata");
    context.expect(!dataset.point_tile_blocks().empty(),
                   "RangeReader open indexes PointTiles");
    std::filesystem::remove(path);
}

void test_query_points_via_range_reader(TestContext& context) {
    const std::filesystem::path path = test_path("opx-range-query.opx");
    write_dataset(path, opx::LayoutProfile::LocalOptimized);

    auto reader = std::make_shared<opx::FileRangeReader>(path);
    const opx::Dataset dataset = opx::open_dataset(reader);
    const std::uint64_t count = dataset.count_points(
        opx::Box3i{opx::IntVector3{0, 0, -1},
                   opx::IntVector3{1200, 300, 1}});
    context.expect(count == 12, "RangeReader query_points loads PointTiles");
    std::filesystem::remove(path);
}

void test_point_tiles_are_loaded_lazily(TestContext& context) {
    const std::filesystem::path path = test_path("opx-range-lazy.opx");
    write_dataset(path, opx::LayoutProfile::LocalOptimized);

    auto reader = std::make_shared<CountingRangeReader>(path);
    const opx::Dataset dataset = opx::open_dataset(reader);
    bool read_point_tile_payload = false;
    for (const ReadRange& read : reader->reads) {
        for (const opx::BlockDescriptor& descriptor :
             dataset.point_tile_blocks()) {
            if (ranges_intersect(read.offset,
                                 read.size,
                                 descriptor.payload_offset,
                                 descriptor.payload_size)) {
                read_point_tile_payload = true;
            }
        }
    }
    context.expect(!read_point_tile_payload,
                   "Dataset open does not load PointTile payloads");

    (void)dataset.count_points(opx::Box3i{opx::IntVector3{0, 0, -1},
                                          opx::IntVector3{1200, 300, 1}});
    read_point_tile_payload = false;
    for (const ReadRange& read : reader->reads) {
        for (const opx::BlockDescriptor& descriptor :
             dataset.point_tile_blocks()) {
            if (ranges_intersect(read.offset,
                                 read.size,
                                 descriptor.payload_offset,
                                 descriptor.payload_size)) {
                read_point_tile_payload = true;
            }
        }
    }
    context.expect(read_point_tile_payload,
                   "Dataset query loads PointTile payload ranges");
    std::filesystem::remove(path);
}

void test_lod_summaries_are_loaded_lazily(TestContext& context) {
    const std::filesystem::path path = test_path("opx-range-lazy-lod.opx");
    write_dataset(path, opx::LayoutProfile::LocalOptimized);

    auto reader = std::make_shared<CountingRangeReader>(path);
    const opx::Dataset dataset = opx::open_dataset(reader);
    const auto lod_descriptor = std::find_if(
        dataset.root_directory().descriptors.begin(),
        dataset.root_directory().descriptors.end(),
        [](const opx::BlockDescriptor& descriptor) {
            return descriptor.block_type ==
                opx::block_type_value(opx::BlockType::LodSummary);
        });

    context.expect(lod_descriptor != dataset.root_directory().descriptors.end(),
                   "test dataset contains a LodSummary block");
    bool read_lod_payload = false;
    if (lod_descriptor != dataset.root_directory().descriptors.end()) {
        for (const ReadRange& read : reader->reads) {
            if (ranges_intersect(read.offset,
                                 read.size,
                                 lod_descriptor->payload_offset,
                                 lod_descriptor->payload_size)) {
                read_lod_payload = true;
            }
        }
    }
    context.expect(!read_lod_payload,
                   "Dataset open does not load LodSummary payloads");

    opx::QueryOptions options;
    options.lod_mode = opx::LodMode::Coarse;
    options.requested_lod_level = 1;
    (void)dataset.count_points(opx::Box3i{opx::IntVector3{0, 0, -1},
                                          opx::IntVector3{1200, 300, 1}},
                               options);

    read_lod_payload = false;
    if (lod_descriptor != dataset.root_directory().descriptors.end()) {
        for (const ReadRange& read : reader->reads) {
            if (ranges_intersect(read.offset,
                                 read.size,
                                 lod_descriptor->payload_offset,
                                 lod_descriptor->payload_size)) {
                read_lod_payload = true;
            }
        }
    }
    context.expect(read_lod_payload,
                   "LOD query loads LodSummary payload ranges on demand");
    std::filesystem::remove(path);
}

void test_integrity_open_does_not_read_point_tiles(TestContext& context) {
    const std::filesystem::path path =
        test_path("opx-range-integrity-lazy.opx");
    write_dataset_with_integrity(path, opx::LayoutProfile::LocalOptimized);

    auto reader = std::make_shared<CountingRangeReader>(path);
    const opx::Dataset dataset = opx::open_dataset(reader);
    context.expect(!dataset.integrity_blocks().empty(),
                   "Dataset open reads IntegrityBlock metadata");

    bool read_point_tile_payload = false;
    for (const ReadRange& read : reader->reads) {
        for (const opx::BlockDescriptor& descriptor :
             dataset.point_tile_blocks()) {
            if (ranges_intersect(read.offset,
                                 read.size,
                                 descriptor.payload_offset,
                                 descriptor.payload_size)) {
                read_point_tile_payload = true;
            }
        }
    }
    context.expect(!read_point_tile_payload,
                   "Dataset open does not checksum PointTile payloads");
    std::filesystem::remove(path);
}

void test_cloud_optimized_layout_validates(TestContext& context) {
    const std::filesystem::path path = test_path("opx-range-cloud.opx");
    write_dataset(path, opx::LayoutProfile::CloudOptimized);

    const opx::Dataset dataset = opx::open_dataset(path);
    const opx::CloudLayoutReport report = opx::check_cloud_layout_file(path);
    context.expect(dataset.metadata().has_value(),
                   "CloudOptimized file opens as a Dataset");
    context.expect(report.satisfies_cloud_optimized,
                   "CloudOptimized file satisfies layout recommendations");
    std::filesystem::remove(path);
}

void test_local_optimized_layout_remains_valid(TestContext& context) {
    const std::filesystem::path path = test_path("opx-range-local.opx");
    write_dataset(path, opx::LayoutProfile::LocalOptimized);

    const opx::Dataset dataset = opx::open_dataset(path);
    context.expect(dataset.count_points(opx::Box3i{
                       opx::IntVector3{0, 0, -1},
                       opx::IntVector3{1200, 300, 1}}) == 12,
                   "LocalOptimized file remains valid");
    std::filesystem::remove(path);
}

} // namespace

int main() {
    TestContext context;

    try {
        test_file_range_reader_reads_bytes(context);
        test_file_range_reader_rejects_out_of_range(context);
        test_range_cache_stores_and_retrieves(context);
        test_range_cache_evicts_lru_entries(context);
        test_cached_range_reader_reduces_underlying_reads(context);
        test_cached_range_reader_stats(context);
        test_http_range_reader_throws_when_unavailable(context);
        test_open_dataset_via_range_reader(context);
        test_query_points_via_range_reader(context);
        test_point_tiles_are_loaded_lazily(context);
        test_lod_summaries_are_loaded_lazily(context);
        test_integrity_open_does_not_read_point_tiles(context);
        test_cloud_optimized_layout_validates(context);
        test_local_optimized_layout_remains_valid(context);
    } catch (const std::exception& error) {
        std::cerr << "Unhandled exception: " << error.what() << '\n';
        return 1;
    }

    if (context.failures != 0) {
        std::cerr << context.failures << " test failure(s)\n";
        return 1;
    }

    std::cout << "All streaming tests passed\n";
    return 0;
}
