#include <opx/opx.hpp>

#include <cstdlib>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

struct CliOptions {
    std::filesystem::path output_path;
    std::uint64_t point_count = 1000;
    opx::TilingMode tiling_mode = opx::TilingMode::FixedGrid;
    opx::LayoutProfile layout_profile = opx::LayoutProfile::LocalOptimized;
    std::uint32_t tiles_per_axis = 4;
    std::uint64_t max_points_per_tile = 100'000;
    std::uint32_t max_octree_depth = 8;
    bool with_rgb = false;
    bool with_intensity = false;
    bool with_classification = false;
    bool with_lod = false;
    bool with_integrity = false;
    bool compress_zstd = false;
};

void print_usage() {
    std::cerr
        << "Usage: opx-build-synthetic --output file.opx [options]\n"
        << "Options:\n"
        << "  --points N              Number of synthetic points (default: 1000)\n"
        << "  --tiling MODE           fixed-grid or octree (default: fixed-grid)\n"
        << "  --layout PROFILE        local or cloud (default: local)\n"
        << "  --tiles-per-axis X      Fixed grid width per axis (default: 4)\n"
        << "  --max-points-per-tile N Octree leaf point budget (default: 100000)\n"
        << "  --max-octree-depth N    Octree maximum depth (default: 8)\n"
        << "  --with-rgb              Add red, green and blue UInt16 attributes\n"
        << "  --with-intensity        Add intensity UInt16 attribute\n"
        << "  --with-classification   Add classification UInt8 attribute\n"
        << "  --with-lod              Add deterministic LOD summaries\n"
        << "  --with-integrity        Add CRC32 Integrity block\n"
        << "  --compress-zstd         ZSTD-compress attribute streams when built in\n";
}

std::uint64_t parse_u64(const std::string& text, const char* option_name) {
    std::size_t parsed = 0;
    const unsigned long long value = std::stoull(text, &parsed, 10);
    if (parsed != text.size()) {
        throw std::invalid_argument(std::string(option_name) +
                                    " must be an unsigned integer.");
    }
    return static_cast<std::uint64_t>(value);
}

std::uint32_t parse_u32(const std::string& text, const char* option_name) {
    const std::uint64_t value = parse_u64(text, option_name);
    if (value > std::numeric_limits<std::uint32_t>::max()) {
        throw std::out_of_range(std::string(option_name) +
                                " exceeds the uint32 range.");
    }
    return static_cast<std::uint32_t>(value);
}

opx::TilingMode parse_tiling_mode(const std::string& text) {
    if (text == "fixed-grid") {
        return opx::TilingMode::FixedGrid;
    }
    if (text == "octree") {
        return opx::TilingMode::AdaptiveOctree;
    }
    throw std::invalid_argument(
        "--tiling must be either fixed-grid or octree.");
}

const char* tiling_mode_name(opx::TilingMode mode) noexcept {
    switch (mode) {
    case opx::TilingMode::FixedGrid:
        return "fixed-grid";
    case opx::TilingMode::AdaptiveOctree:
        return "octree";
    }
    return "unknown";
}

opx::LayoutProfile parse_layout_profile(const std::string& text) {
    if (text == "local") {
        return opx::LayoutProfile::LocalOptimized;
    }
    if (text == "cloud") {
        return opx::LayoutProfile::CloudOptimized;
    }
    throw std::invalid_argument("--layout must be either local or cloud.");
}

CliOptions parse_args(int argc, char** argv) {
    CliOptions options;
    for (int i = 1; i < argc; ++i) {
        const std::string argument(argv[i]);
        const auto require_value = [&](const char* option_name) -> std::string {
            if (i + 1 >= argc) {
                throw std::invalid_argument(std::string(option_name) +
                                            " requires a value.");
            }
            ++i;
            return std::string(argv[i]);
        };

        if (argument == "--output") {
            options.output_path = require_value("--output");
        } else if (argument == "--points") {
            options.point_count = parse_u64(require_value("--points"),
                                            "--points");
        } else if (argument == "--tiling") {
            options.tiling_mode = parse_tiling_mode(
                require_value("--tiling"));
        } else if (argument == "--layout") {
            options.layout_profile = parse_layout_profile(
                require_value("--layout"));
        } else if (argument == "--tiles-per-axis") {
            options.tiles_per_axis =
                parse_u32(require_value("--tiles-per-axis"),
                          "--tiles-per-axis");
        } else if (argument == "--max-points-per-tile") {
            options.max_points_per_tile = parse_u64(
                require_value("--max-points-per-tile"),
                "--max-points-per-tile");
        } else if (argument == "--max-octree-depth") {
            options.max_octree_depth = parse_u32(
                require_value("--max-octree-depth"),
                "--max-octree-depth");
        } else if (argument == "--with-rgb") {
            options.with_rgb = true;
        } else if (argument == "--with-intensity") {
            options.with_intensity = true;
        } else if (argument == "--with-classification") {
            options.with_classification = true;
        } else if (argument == "--with-lod") {
            options.with_lod = true;
        } else if (argument == "--with-integrity") {
            options.with_integrity = true;
        } else if (argument == "--compress-zstd") {
            options.compress_zstd = true;
        } else if (argument == "--help" || argument == "-h") {
            print_usage();
            std::exit(0);
        } else {
            throw std::invalid_argument("Unknown option: " + argument);
        }
    }

    if (options.output_path.empty()) {
        throw std::invalid_argument("--output is required.");
    }
    if (options.tiling_mode == opx::TilingMode::AdaptiveOctree &&
        options.max_points_per_tile == 0) {
        throw std::invalid_argument(
            "--max-points-per-tile must be greater than zero.");
    }
    if (options.compress_zstd && !opx::zstd_support_built()) {
        throw std::invalid_argument(
            "--compress-zstd requires an OPX build configured with "
            "OPX_ENABLE_ZSTD=ON.");
    }
    return options;
}

std::uint64_t checked_cell_count(std::uint32_t tiles_per_axis) {
    if (tiles_per_axis == 0) {
        return 0;
    }

    const std::uint64_t tiles = tiles_per_axis;
    if (tiles > std::numeric_limits<std::uint64_t>::max() / tiles ||
        tiles * tiles > std::numeric_limits<std::uint64_t>::max() / tiles) {
        throw std::overflow_error("tiles-per-axis is too large.");
    }
    return tiles * tiles * tiles;
}

opx::CrsBlock make_synthetic_crs() {
    opx::CrsBlock crs;
    crs.local_engineering_crs_name = "OPX synthetic integer grid";
    crs.coordinate_model.unit_name = "grid_unit";
    crs.coordinate_model.scale_x = opx::RationalScale{1, 1};
    crs.coordinate_model.scale_y = opx::RationalScale{1, 1};
    crs.coordinate_model.scale_z = opx::RationalScale{1, 1};
    return crs;
}

std::vector<opx::BuildPoint> make_points(const CliOptions& options) {
    if (options.tiles_per_axis == 0) {
        throw std::invalid_argument("--tiles-per-axis must be greater than "
                                    "zero.");
    }
    if (options.point_count >
        static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max())) {
        throw std::out_of_range("point count is too large for this platform.");
    }

    const std::uint64_t cell_count =
        checked_cell_count(options.tiles_per_axis);
    std::vector<opx::BuildPoint> points;
    points.reserve(static_cast<std::size_t>(options.point_count));

    constexpr std::int64_t cell_stride = 1'000'000;
    for (std::uint64_t i = 0; i < options.point_count; ++i) {
        const std::uint64_t cell = cell_count == 0 ? 0 : i % cell_count;
        const std::uint64_t x_cell = cell % options.tiles_per_axis;
        const std::uint64_t y_cell =
            (cell / options.tiles_per_axis) % options.tiles_per_axis;
        const std::uint64_t z_cell =
            (cell / (static_cast<std::uint64_t>(options.tiles_per_axis) *
                     options.tiles_per_axis)) %
            options.tiles_per_axis;

        opx::BuildPoint point;
        point.x = static_cast<std::int64_t>(x_cell) * cell_stride +
                  static_cast<std::int64_t>((i * 37U) % 997U);
        point.y = static_cast<std::int64_t>(y_cell) * cell_stride +
                  static_cast<std::int64_t>((i * 53U) % 991U);
        point.z = static_cast<std::int64_t>(z_cell) * cell_stride +
                  static_cast<std::int64_t>((i * 71U) % 983U);

        if (options.with_classification) {
            point.classification =
                static_cast<std::uint8_t>(2U + (i % 5U));
        }
        if (options.with_intensity) {
            point.intensity =
                static_cast<std::uint16_t>((i * 257U) % 65535U);
        }
        if (options.with_rgb) {
            point.red = static_cast<std::uint16_t>((i * 971U) % 65535U);
            point.green = static_cast<std::uint16_t>((i * 577U) % 65535U);
            point.blue = static_cast<std::uint16_t>((i * 389U) % 65535U);
        }

        points.push_back(point);
    }

    return points;
}

} // namespace

int main(int argc, char** argv) {
    try {
        const CliOptions cli = parse_args(argc, argv);

        opx::DatasetBuilderOptions options;
        options.output_path = cli.output_path;
        options.tiling_mode = cli.tiling_mode;
        options.layout_profile = cli.layout_profile;
        options.tiles_per_axis = cli.tiles_per_axis;
        options.max_points_per_tile = cli.max_points_per_tile;
        options.max_octree_depth = cli.max_octree_depth;
        options.crs = make_synthetic_crs();
        options.metadata.set_string("format.name", "OPX");
        options.metadata.set_string("generator.name", "opx-build-synthetic");
        options.metadata.set_uint64("synthetic.point_count", cli.point_count);
        options.metadata.set_uint64("synthetic.tiles_per_axis",
                                    cli.tiles_per_axis);
        options.metadata.set_string("synthetic.tiling",
                                    tiling_mode_name(cli.tiling_mode));
        options.metadata.set_string("synthetic.layout",
                                    opx::layout_profile_name(
                                        cli.layout_profile));
        options.metadata.set_uint64("synthetic.max_points_per_tile",
                                    cli.max_points_per_tile);
        options.metadata.set_uint64("synthetic.max_octree_depth",
                                    cli.max_octree_depth);
        options.with_lod = cli.with_lod;
        options.with_integrity = cli.with_integrity;
        options.point_tile_attribute_compression = cli.compress_zstd
            ? opx::CompressionCodec::Zstd
            : opx::CompressionCodec::None;

        opx::DatasetBuilder builder(options);
        builder.add_points(make_points(cli));
        const opx::DatasetBuildResult result = builder.write();

        std::cout << "Created synthetic OPX file: "
                  << cli.output_path.string() << '\n';
        std::cout << "points: " << result.point_count << '\n';
        std::cout << "tiling: " << tiling_mode_name(cli.tiling_mode) << '\n';
        std::cout << "layout: "
                  << opx::layout_profile_name(cli.layout_profile) << '\n';
        std::cout << "tiles_per_axis: " << cli.tiles_per_axis << '\n';
        std::cout << "max_points_per_tile: "
                  << cli.max_points_per_tile << '\n';
        std::cout << "max_octree_depth: " << cli.max_octree_depth << '\n';
        std::cout << "point_tiles: "
                  << result.point_tile_descriptors.size() << '\n';
        std::cout << "lod_summaries: "
                  << result.lod_summary.summaries.size() << '\n';
        std::cout << "integrity_entries: "
                  << result.integrity.entries.size() << '\n';
        std::cout << "attribute_compression: "
                  << opx::codec_name(options.point_tile_attribute_compression)
                  << '\n';
        std::cout << "file_size: " << result.file_size << '\n';
    } catch (const std::exception& error) {
        std::cerr << "opx-build-synthetic: " << error.what() << '\n';
        print_usage();
        return 1;
    }

    return 0;
}
