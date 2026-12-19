#include <opx/opx.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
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

constexpr std::uint32_t kUnknownBlockType = 0x8000'0042U;

std::filesystem::path test_path(const std::string& name) {
    return std::filesystem::current_path() / name;
}

std::uint64_t align_up_to_8(std::uint64_t value) {
    return ((value + 7U) / 8U) * static_cast<std::uint64_t>(8U);
}

void write_zero_padding_to(std::ostream& output,
                           std::uint64_t current_offset,
                           std::uint64_t target_offset) {
    const std::array<char, 8> padding{};
    std::uint64_t remaining = target_offset - current_offset;
    while (remaining != 0) {
        const std::size_t chunk = static_cast<std::size_t>(
            std::min<std::uint64_t>(remaining, padding.size()));
        opx::io::write_bytes(output, padding.data(), chunk);
        remaining -= chunk;
    }
}

opx::DatasetBuilderOptions make_options(const std::filesystem::path& path) {
    opx::DatasetBuilderOptions options;
    options.output_path = path;
    options.tiles_per_axis = 2;
    options.crs.local_engineering_crs_name = "OPX rewrite test CRS";
    options.crs.coordinate_model.unit_name = "integer_unit";
    options.crs.coordinate_model.scale_x = opx::RationalScale{1, 1};
    options.crs.coordinate_model.scale_y = opx::RationalScale{1, 1};
    options.crs.coordinate_model.scale_z = opx::RationalScale{1, 1};
    options.metadata_json = "{ \"test\": \"rewrite\" }\n";
    return options;
}

std::vector<opx::BuildPoint> make_points() {
    std::vector<opx::BuildPoint> points;
    for (std::int64_t i = 0; i < 8; ++i) {
        opx::BuildPoint point;
        point.x = (i % 2) * 1000 + i;
        point.y = ((i / 2) % 2) * 1000 + i;
        point.z = ((i / 4) % 2) * 1000 + i;
        point.classification = static_cast<std::uint8_t>(2 + (i % 4));
        point.intensity = static_cast<std::uint16_t>(100 + i);
        points.push_back(point);
    }
    return points;
}

void write_base_dataset(const std::filesystem::path& path) {
    std::filesystem::remove(path);
    opx::DatasetBuilder builder(make_options(path));
    builder.add_points(make_points());
    (void)builder.write();
}

std::vector<std::uint8_t> unknown_payload() {
    return {0x4fU, 0x50U, 0x58U, 0x55U, 0x00U, 0xffU, 0x10U, 0x20U,
            0x30U, 0x40U, 0x50U};
}

std::array<std::uint8_t, 16> unknown_uuid() {
    return {0x90U, 0x91U, 0x92U, 0x93U, 0x94U, 0x95U, 0x96U, 0x97U,
            0x98U, 0x99U, 0x9aU, 0x9bU, 0x9cU, 0x9dU, 0x9eU, 0x9fU};
}

void write_dataset_with_unknown_block(const std::filesystem::path& source_path,
                                      const std::filesystem::path& target_path,
                                      bool required) {
    std::filesystem::remove(target_path);

    const opx::OpxSuperblock source_superblock =
        opx::read_superblock_file(source_path);
    opx::RootDirectory directory = opx::read_root_directory_file(
        source_path, source_superblock.root_directory_offset);

    const std::vector<std::uint8_t> payload = unknown_payload();
    const std::uint64_t payload_offset =
        align_up_to_8(source_superblock.file_size);

    opx::BlockDescriptor unknown{};
    unknown.block_type = kUnknownBlockType;
    unknown.version_major = 7;
    unknown.version_minor = 3;
    unknown.payload_offset = payload_offset;
    unknown.payload_size = static_cast<std::uint64_t>(payload.size());
    unknown.flags = required ? opx::kBlockFlagRequired : 0;
    const std::array<std::uint8_t, 16> uuid = unknown_uuid();
    std::copy(uuid.begin(), uuid.end(), unknown.uuid);
    directory.descriptors.push_back(unknown);

    const std::uint64_t new_root_directory_offset =
        align_up_to_8(payload_offset + unknown.payload_size);
    opx::OpxSuperblock superblock = source_superblock;
    superblock.root_directory_offset = new_root_directory_offset;
    superblock.file_size =
        new_root_directory_offset + opx::root_directory_serialized_size(
                                        directory);

    std::ifstream input(source_path, std::ios::binary);
    const std::vector<char> source_bytes(
        (std::istreambuf_iterator<char>(input)),
        std::istreambuf_iterator<char>());

    std::ofstream output(target_path, std::ios::binary | std::ios::trunc);
    opx::write_superblock(output, superblock);
    if (source_bytes.size() > opx::kSuperblockSerializedSize) {
        opx::io::write_bytes(
            output,
            source_bytes.data() + opx::kSuperblockSerializedSize,
            source_bytes.size() - opx::kSuperblockSerializedSize);
    }

    std::uint64_t current_offset = source_superblock.file_size;
    write_zero_padding_to(output, current_offset, payload_offset);
    opx::io::write_bytes(output, payload.data(), payload.size());
    current_offset = payload_offset + unknown.payload_size;

    write_zero_padding_to(output, current_offset, new_root_directory_offset);
    opx::write_root_directory(output, directory);
}

opx::RawBlock only_unknown_block(const opx::Dataset& dataset) {
    const std::vector<opx::RawBlock> blocks =
        dataset.unknown_optional_blocks();
    if (blocks.size() != 1) {
        throw std::runtime_error("expected exactly one unknown block");
    }
    return blocks.front();
}

std::uint64_t full_dataset_point_count(const opx::Dataset& dataset) {
    const opx::SpatialIndex& index = dataset.spatial_index().value();
    return dataset.count_points(
        opx::Box3i{index.root_bbox_min, index.root_bbox_max});
}

void test_unknown_optional_block_validates(TestContext& context) {
    const std::filesystem::path base = test_path("opx-rewrite-base-valid.opx");
    const std::filesystem::path with_unknown =
        test_path("opx-rewrite-unknown-valid.opx");
    write_base_dataset(base);
    write_dataset_with_unknown_block(base, with_unknown, false);

    const opx::Dataset dataset = opx::open_dataset(with_unknown);
    context.expect(dataset.unknown_optional_blocks().size() == 1,
                   "file with unknown optional block opens and validates");

    std::filesystem::remove(base);
    std::filesystem::remove(with_unknown);
}

void test_dataset_exposes_unknown_optional_block(TestContext& context) {
    const std::filesystem::path base = test_path("opx-rewrite-base-expose.opx");
    const std::filesystem::path with_unknown =
        test_path("opx-rewrite-unknown-expose.opx");
    write_base_dataset(base);
    write_dataset_with_unknown_block(base, with_unknown, false);

    const opx::Dataset dataset = opx::open_dataset(with_unknown);
    const opx::RawBlock block = only_unknown_block(dataset);
    context.expect(block.descriptor.block_type == kUnknownBlockType,
                   "Dataset exposes unknown block descriptor");
    context.expect(block.payload == unknown_payload(),
                   "Dataset exposes unknown block payload");

    std::filesystem::remove(base);
    std::filesystem::remove(with_unknown);
}

void test_rewrite_preserves_unknown_block(TestContext& context) {
    const std::filesystem::path base =
        test_path("opx-rewrite-base-preserve.opx");
    const std::filesystem::path with_unknown =
        test_path("opx-rewrite-unknown-preserve.opx");
    const std::filesystem::path rewritten =
        test_path("opx-rewrite-output-preserve.opx");
    write_base_dataset(base);
    write_dataset_with_unknown_block(base, with_unknown, false);

    const opx::Dataset before = opx::open_dataset(with_unknown);
    const opx::RawBlock before_block = only_unknown_block(before);

    opx::rewrite_dataset_preserving_unknown_blocks(with_unknown, rewritten);
    const opx::Dataset after = opx::open_dataset(rewritten);
    const opx::RawBlock after_block = only_unknown_block(after);

    context.expect(after_block.payload == before_block.payload,
                   "rewrite preserves unknown optional payload bytes");
    context.expect(std::equal(std::begin(after_block.descriptor.uuid),
                              std::end(after_block.descriptor.uuid),
                              std::begin(before_block.descriptor.uuid)),
                   "rewrite preserves unknown optional block UUID");

    std::filesystem::remove(base);
    std::filesystem::remove(with_unknown);
    std::filesystem::remove(rewritten);
}

void test_unknown_required_block_fails_cleanly(TestContext& context) {
    const std::filesystem::path base =
        test_path("opx-rewrite-base-required.opx");
    const std::filesystem::path with_unknown =
        test_path("opx-rewrite-unknown-required.opx");
    const std::filesystem::path rewritten =
        test_path("opx-rewrite-output-required.opx");
    write_base_dataset(base);
    write_dataset_with_unknown_block(base, with_unknown, true);

    bool open_threw = false;
    try {
        (void)opx::open_dataset(with_unknown);
    } catch (const std::exception&) {
        open_threw = true;
    }

    bool rewrite_threw = false;
    try {
        opx::rewrite_dataset_preserving_unknown_blocks(with_unknown,
                                                       rewritten);
    } catch (const std::exception&) {
        rewrite_threw = true;
    }

    context.expect(open_threw,
                   "unknown required block fails Dataset open cleanly");
    context.expect(rewrite_threw,
                   "unknown required block fails rewrite cleanly");

    std::filesystem::remove(base);
    std::filesystem::remove(with_unknown);
    std::filesystem::remove(rewritten);
}

void test_rewritten_file_validates_and_counts_points(TestContext& context) {
    const std::filesystem::path base =
        test_path("opx-rewrite-base-count.opx");
    const std::filesystem::path with_unknown =
        test_path("opx-rewrite-unknown-count.opx");
    const std::filesystem::path rewritten =
        test_path("opx-rewrite-output-count.opx");
    write_base_dataset(base);
    write_dataset_with_unknown_block(base, with_unknown, false);

    const opx::Dataset before = opx::open_dataset(with_unknown);
    const std::uint64_t before_count = full_dataset_point_count(before);

    opx::rewrite_dataset_preserving_unknown_blocks(with_unknown, rewritten);
    const opx::Dataset after = opx::open_dataset(rewritten);
    const std::uint64_t after_count = full_dataset_point_count(after);

    context.expect(after.unknown_optional_blocks().size() == 1,
                   "rewritten file validates with preserved unknown block");
    context.expect(after_count == before_count,
                   "rewritten file has same point count query result");

    std::filesystem::remove(base);
    std::filesystem::remove(with_unknown);
    std::filesystem::remove(rewritten);
}

} // namespace

int main() {
    TestContext context;

    try {
        test_unknown_optional_block_validates(context);
        test_dataset_exposes_unknown_optional_block(context);
        test_rewrite_preserves_unknown_block(context);
        test_unknown_required_block_fails_cleanly(context);
        test_rewritten_file_validates_and_counts_points(context);
    } catch (const std::exception& error) {
        std::cerr << "Unhandled exception: " << error.what() << '\n';
        return 1;
    }

    if (context.failures != 0) {
        std::cerr << context.failures << " test failure(s)\n";
        return 1;
    }

    std::cout << "All rewrite preservation tests passed\n";
    return 0;
}
