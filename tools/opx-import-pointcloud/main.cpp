#include <opx/opx.hpp>

#include <exception>
#include <filesystem>
#include <iostream>
#include <limits>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace {

void print_usage() {
    std::cerr
        << "Usage: opx-import-pointcloud [options] <input> <output.opx>\n"
        << "Options:\n"
        << "  --format auto|las|laz|e57|xyz|pts|ptx|ply\n"
        << "  --report report.json\n"
        << "  --delimiter auto|space|comma|semicolon|tab\n"
        << "  --has-header\n"
        << "  --columns x,y,z,intensity,red,green,blue,classification,gps_time\n"
        << "  --crs EPSG:xxxx\n"
        << "  --scale 0.001\n"
        << "  --chunk-size N\n"
        << "  --max-memory-mb N\n"
        << "  --temp-dir PATH\n"
        << "  --tiles-per-axis N\n"
        << "  --tiling fixed-grid|octree\n";
}

std::vector<std::string> split_columns(const std::string& value) {
    std::vector<std::string> columns;
    std::istringstream input(value);
    std::string token;
    while (std::getline(input, token, ',')) {
        columns.push_back(token);
    }
    return columns;
}

std::uint32_t parse_u32(const std::string& value, const char* name) {
    const unsigned long parsed = std::stoul(value);
    if (parsed == 0 ||
        parsed > static_cast<unsigned long>(
            std::numeric_limits<std::uint32_t>::max())) {
        throw std::invalid_argument(std::string(name) + " is out of range.");
    }
    return static_cast<std::uint32_t>(parsed);
}

std::uint32_t parse_epsg(const std::string& value) {
    const std::string prefix = "EPSG:";
    if (value.rfind(prefix, 0) != 0 && value.rfind("epsg:", 0) != 0) {
        throw std::invalid_argument("--crs currently expects EPSG:xxxx.");
    }
    return parse_u32(value.substr(prefix.size()), "EPSG code");
}

std::uint64_t parse_u64(const std::string& value, const char* name) {
    const unsigned long long parsed = std::stoull(value);
    if (parsed == 0) {
        throw std::invalid_argument(std::string(name) + " must be positive.");
    }
    return static_cast<std::uint64_t>(parsed);
}

} // namespace

int main(int argc, char** argv) {
    if (argc == 2 &&
        (std::string(argv[1]) == "--help" || std::string(argv[1]) == "-h")) {
        print_usage();
        return 0;
    }

    opx::PointCloudImportOptions options;
    std::optional<std::filesystem::path> report_path;
    std::vector<std::string> positional;
    opx::PointCloudImportReport report;

    try {
        for (int i = 1; i < argc; ++i) {
            const std::string arg(argv[i]);
            if (arg == "--format") {
                if (i + 1 >= argc) {
                    print_usage();
                    return 2;
                }
                options.format = opx::pointcloud_format_from_name(argv[++i]);
            } else if (arg == "--report") {
                if (i + 1 >= argc) {
                    print_usage();
                    return 2;
                }
                report_path = std::filesystem::path(argv[++i]);
            } else if (arg == "--delimiter") {
                if (i + 1 >= argc) {
                    print_usage();
                    return 2;
                }
                options.delimiter =
                    opx::pointcloud_delimiter_from_name(argv[++i]);
            } else if (arg == "--has-header") {
                options.has_header = true;
            } else if (arg == "--columns") {
                if (i + 1 >= argc) {
                    print_usage();
                    return 2;
                }
                options.columns = split_columns(argv[++i]);
            } else if (arg == "--crs") {
                if (i + 1 >= argc) {
                    print_usage();
                    return 2;
                }
                options.epsg_code = parse_epsg(argv[++i]);
            } else if (arg == "--scale") {
                if (i + 1 >= argc) {
                    print_usage();
                    return 2;
                }
                options.coordinate_scale = std::stod(argv[++i]);
            } else if (arg == "--chunk-size") {
                if (i + 1 >= argc) {
                    print_usage();
                    return 2;
                }
                options.e57_chunk_size = parse_u64(argv[++i], "chunk-size");
            } else if (arg == "--max-memory-mb") {
                if (i + 1 >= argc) {
                    print_usage();
                    return 2;
                }
                options.max_memory_mb = parse_u64(argv[++i],
                                                  "max-memory-mb");
            } else if (arg == "--temp-dir") {
                if (i + 1 >= argc) {
                    print_usage();
                    return 2;
                }
                options.temp_dir = std::filesystem::path(argv[++i]);
            } else if (arg == "--tiles-per-axis") {
                if (i + 1 >= argc) {
                    print_usage();
                    return 2;
                }
                options.tiles_per_axis = parse_u32(argv[++i],
                                                   "tiles-per-axis");
            } else if (arg == "--tiling") {
                if (i + 1 >= argc) {
                    print_usage();
                    return 2;
                }
                const std::string value(argv[++i]);
                if (value == "fixed-grid") {
                    options.tiling_mode = opx::TilingMode::FixedGrid;
                } else if (value == "octree") {
                    options.tiling_mode = opx::TilingMode::AdaptiveOctree;
                } else {
                    print_usage();
                    return 2;
                }
            } else if (!arg.empty() && arg[0] == '-') {
                print_usage();
                return 2;
            } else {
                positional.push_back(arg);
            }
        }

        if (positional.size() != 2) {
            print_usage();
            return 2;
        }

        const opx::DatasetBuildResult result = opx::import_pointcloud_to_opx(
            positional[0], positional[1], options, &report);
        std::cout << "Imported point cloud: " << positional[0] << '\n';
        std::cout << "Wrote OPX file: " << positional[1] << '\n';
        std::cout << "detected_format: "
                  << opx::pointcloud_format_name(report.detected_format)
                  << '\n';
        if (report.declared_point_count != 0) {
            std::cout << "declared_points: "
                      << report.declared_point_count << '\n';
        }
        std::cout << "points: " << result.point_count << '\n';
        if (report.scan_count != 0 || report.image_count != 0) {
            std::cout << "scans: " << report.scan_count << '\n';
            std::cout << "imported_scans: " << report.imported_scan_count
                      << '\n';
            std::cout << "images: " << report.image_count << '\n';
            if (report.chunk_size != 0) {
                std::cout << "chunk_size: " << report.chunk_size << '\n';
            }
            if (report.estimated_chunk_memory_bytes != 0) {
                std::cout << "estimated_chunk_memory_bytes: "
                          << report.estimated_chunk_memory_bytes << '\n';
            }
            if (report.estimated_temp_storage_bytes != 0) {
                std::cout << "estimated_temp_storage_bytes: "
                          << report.estimated_temp_storage_bytes << '\n';
            }
            if (report.available_temp_storage_bytes != 0) {
                std::cout << "available_temp_storage_bytes: "
                          << report.available_temp_storage_bytes << '\n';
            }
            std::cout << "coordinate_status: " << report.coordinate_status
                      << '\n';
        }
        std::cout << "point_tiles: "
                  << result.point_tile_descriptors.size() << '\n';
        std::cout << "crs_status: " << report.crs_status << '\n';
        std::cout << "color_status: " << report.color_status << '\n';
        std::cout << "intensity_status: " << report.intensity_status << '\n';
        std::cout << "scanner_setup_status: "
                  << report.scanner_setup_status << '\n';
        std::cout << "streaming_status: " << report.streaming_status << '\n';
        if (!report.tile_strategy.empty() &&
            report.tile_strategy != "unknown") {
            std::cout << "tile_strategy: " << report.tile_strategy << '\n';
        }
        if (report.estimated_import_memory_bytes != 0) {
            std::cout << "estimated_import_memory_bytes: "
                      << report.estimated_import_memory_bytes << '\n';
        }
        if (report.estimated_temp_storage_bytes != 0) {
            std::cout << "estimated_temp_storage_bytes: "
                      << report.estimated_temp_storage_bytes << '\n';
        }
        if (report.available_temp_storage_bytes != 0) {
            std::cout << "available_temp_storage_bytes: "
                      << report.available_temp_storage_bytes << '\n';
        }
        if (report.max_memory_mb != 0) {
            std::cout << "max_memory_mb: " << report.max_memory_mb << '\n';
        }
        if (report.memory_guard_limit_bytes != 0) {
            std::cout << "memory_guard_limit_bytes: "
                      << report.memory_guard_limit_bytes << '\n';
            std::cout << "memory_guard_source: "
                      << report.memory_guard_source << '\n';
        }
        if (!report.temp_dir.empty()) {
            std::cout << "temp_dir: " << report.temp_dir.string() << '\n';
        }
        if (!report.warnings.empty()) {
            std::cout << "warnings: " << report.warnings.size() << '\n';
        }
        if (!report.skipped_attributes.empty()) {
            std::cout << "skipped_attributes: "
                      << report.skipped_attributes.size() << '\n';
        }
        if (report_path) {
            opx::write_import_report_json(report, *report_path);
            std::cout << "report: " << report_path->string() << '\n';
        }
    } catch (const std::exception& error) {
        if (report_path) {
            try {
                opx::write_import_report_json(report, *report_path);
            } catch (...) {
                // Keep the original import error as the CLI failure reason.
            }
        }
        std::cerr << "opx-import-pointcloud: " << error.what() << '\n';
        return 1;
    }

    return 0;
}
