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
    std::cout
        << "Usage: opx-converter [options] <input> <output>\n"
        << "       opx-converter --inspect [options] <input>\n"
        << "Options:\n"
        << "  --recursive\n"
        << "  --report report.json\n"
        << "  --validate\n"
        << "  --summary\n"
        << "  --preset archive|viewer|exchange\n"
        << "  --compression none|rle|zstd\n"
        << "  --tiling fixed-grid|octree\n"
        << "  --max-points-per-tile N\n"
        << "  --chunk-size N\n"
        << "  --max-memory-mb N\n"
        << "  --temp-dir PATH\n"
        << "  --resume-report PATH\n"
        << "  --max-octree-depth N\n"
        << "  --tiles-per-axis N\n"
        << "  --with-lod\n"
        << "  --layout local|cloud\n"
        << "  --viewer-compression none|zstd\n"
        << "  --format auto|las|laz|e57|xyz|pts|ptx|ply\n"
        << "  --delimiter auto|space|comma|semicolon|tab\n"
        << "  --has-header\n"
        << "  --columns x,y,z,intensity,red,green,blue,classification,gps_time\n"
        << "  --crs EPSG:xxxx\n"
        << "  --scale 0.001\n";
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

std::uint64_t parse_u64(const std::string& value, const char* name) {
    const unsigned long long parsed = std::stoull(value);
    if (parsed == 0) {
        throw std::invalid_argument(std::string(name) + " must be positive.");
    }
    return static_cast<std::uint64_t>(parsed);
}

std::uint32_t parse_epsg(const std::string& value) {
    const std::string prefix = "EPSG:";
    if (value.rfind(prefix, 0) != 0 && value.rfind("epsg:", 0) != 0) {
        throw std::invalid_argument("--crs currently expects EPSG:xxxx.");
    }
    return parse_u32(value.substr(prefix.size()), "EPSG code");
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

opx::CompressionCodec parse_compression(const std::string& value) {
    if (value == "none") {
        return opx::CompressionCodec::None;
    }
    if (value == "rle") {
        return opx::CompressionCodec::RleUInt8;
    }
    if (value == "zstd") {
        return opx::CompressionCodec::Zstd;
    }
    throw std::invalid_argument("Unknown compression mode: " + value + ".");
}

opx::LayoutProfile parse_layout(const std::string& value) {
    if (value == "local") {
        return opx::LayoutProfile::LocalOptimized;
    }
    if (value == "cloud") {
        return opx::LayoutProfile::CloudOptimized;
    }
    throw std::invalid_argument("Unknown layout profile: " + value + ".");
}

opx::TilingMode parse_tiling(const std::string& value) {
    if (value == "fixed-grid") {
        return opx::TilingMode::FixedGrid;
    }
    if (value == "octree") {
        return opx::TilingMode::AdaptiveOctree;
    }
    throw std::invalid_argument("Unknown tiling mode: " + value + ".");
}

void print_job_summary(const opx::ConverterJobReport& report) {
    std::cout << "input: " << report.input_file.string() << '\n';
    if (report.input_file_size != 0) {
        std::cout << "input_file_size: " << report.input_file_size << '\n';
    }
    if (!report.output_file.empty()) {
        std::cout << "output: " << report.output_file.string() << '\n';
    }
    std::cout << "conversion_status: "
              << (report.success ? "ok" : "failed") << '\n';
    std::cout << "conversion_seconds: " << report.conversion_seconds << '\n';
    std::cout << "import_seconds: " << report.import_seconds << '\n';
    std::cout << "output_analysis_seconds: "
              << report.output_analysis_seconds << '\n';
    std::cout << "validation_seconds: " << report.validation_seconds << '\n';
    std::cout << "output_commit_seconds: "
              << report.output_commit_seconds << '\n';
    std::cout << "format: "
              << opx::pointcloud_format_name(report.detected_format) << '\n';
    if (!report.external_dependency_status.empty() &&
        report.external_dependency_status != "none") {
        std::cout << "external_dependency_status: "
                  << report.external_dependency_status << '\n';
    }
    if (!report.streaming_status.empty() &&
        report.streaming_status != "unknown") {
        std::cout << "streaming_status: "
                  << report.streaming_status << '\n';
    }
    if (report.declared_point_count != 0) {
        std::cout << "declared_points: " << report.declared_point_count
                  << '\n';
    }
    std::cout << "points: " << report.point_count << '\n';
    if (!report.point_count_status.empty() &&
        report.point_count_status != "unknown") {
        std::cout << "point_count_status: "
                  << report.point_count_status << '\n';
    }
    if (report.points_per_second != 0.0) {
        std::cout << "points_per_second: " << report.points_per_second
                  << '\n';
    }
    if (report.input_mib_per_second != 0.0) {
        std::cout << "input_mib_per_second: "
                  << report.input_mib_per_second << '\n';
    }
    std::cout << "scans: " << report.scan_count << '\n';
    std::cout << "images: " << report.image_count << '\n';
    if (report.output_file_size != 0) {
        std::cout << "output_file_size: " << report.output_file_size << '\n';
        if (report.output_mib_per_second != 0.0) {
            std::cout << "output_mib_per_second: "
                      << report.output_mib_per_second << '\n';
        }
    }
    if (report.tile_count != 0) {
        std::cout << "tile_count: " << report.tile_count << '\n';
        if (!report.tile_strategy.empty() &&
            report.tile_strategy != "unknown") {
            std::cout << "tile_strategy: " << report.tile_strategy << '\n';
        }
        if (report.max_points_per_tile != 0) {
            std::cout << "max_points_per_tile: "
                      << report.max_points_per_tile << '\n';
        }
        if (report.spatial_grid_cells_per_axis != 0) {
            std::cout << "spatial_grid_cells_per_axis: "
                      << report.spatial_grid_cells_per_axis << '\n';
            std::cout << "spatial_grid_nominal_cell_count: "
                      << report.spatial_grid_nominal_cell_count << '\n';
        }
        if (report.spatial_grid_non_empty_cells != 0) {
            std::cout << "spatial_grid_non_empty_cells: "
                      << report.spatial_grid_non_empty_cells << '\n';
        }
        if (report.point_tile_chunk_count != 0) {
            std::cout << "point_tile_chunk_count: "
                      << report.point_tile_chunk_count << '\n';
        }
        std::cout << "total_point_tile_payload_bytes: "
                  << report.total_point_tile_payload_bytes << '\n';
        if (report.point_tile_payload_mib_per_second != 0.0) {
            std::cout << "point_tile_payload_mib_per_second: "
                      << report.point_tile_payload_mib_per_second << '\n';
        }
        std::cout << "average_tile_payload_bytes: "
                  << report.average_tile_payload_bytes << '\n';
        std::cout << "largest_tile_payload_bytes: "
                  << report.largest_tile_payload_bytes << '\n';
        std::cout << "largest_tile_point_count: "
                  << report.largest_tile_point_count << '\n';
        std::cout << "average_tile_point_count: "
                  << report.average_tile_point_count << '\n';
        std::cout << "viewer_overview_point_budget: "
                  << report.viewer_overview_point_budget << '\n';
        std::cout << "viewer_overview_tile_budget: "
                  << report.viewer_overview_tile_budget << '\n';
        std::cout << "viewer_overview_payload_budget_bytes: "
                  << report.viewer_overview_payload_budget_bytes << '\n';
        std::cout << "viewer_selected_overview_tiles: "
                  << report.viewer_selected_overview_tiles << '\n';
        std::cout << "viewer_selected_overview_source_points: "
                  << report.viewer_selected_overview_source_points << '\n';
        std::cout << "viewer_selected_overview_payload_bytes: "
                  << report.viewer_selected_overview_payload_bytes << '\n';
        std::cout << "viewer_overview_sample_stride: "
                  << report.viewer_overview_sample_stride << '\n';
        std::cout << "viewer_estimated_overview_points: "
                  << report.viewer_estimated_overview_points << '\n';
        if (report.point_count != 0 &&
            (report.viewer_estimated_overview_points < report.point_count ||
             report.viewer_selected_overview_tiles < report.tile_count)) {
            std::cout
                << "viewer_display_note: initial Viewer display is a "
                   "budgeted overview, not the full converted point count; "
                   "converted_points: "
                << report.point_count << '\n';
        }
        std::cout << "viewer_largest_startup_payload_bytes: "
                  << report.viewer_largest_startup_payload_bytes << '\n';
        std::cout << "lod_summary_block_count: "
                  << report.lod_summary_block_count << '\n';
        std::cout << "lod_summary_payload_bytes: "
                  << report.lod_summary_payload_bytes << '\n';
        std::cout << "largest_lod_summary_payload_bytes: "
                  << report.largest_lod_summary_payload_bytes << '\n';
        std::cout << "lod_summary_status: "
                  << report.lod_summary_status << '\n';
        std::cout << "viewer_ready: "
                  << (report.viewer_ready ? "yes" : "no") << '\n';
        std::cout << "compression_status: "
                  << report.compression_status << '\n';
    }
    if (report.chunk_size != 0) {
        std::cout << "chunk_size: " << report.chunk_size << '\n';
    }
    if (report.tile_count == 0) {
        if (!report.tile_strategy.empty() &&
            report.tile_strategy != "unknown") {
            std::cout << "tile_strategy: " << report.tile_strategy << '\n';
        }
        if (report.max_points_per_tile != 0) {
            std::cout << "max_points_per_tile: "
                      << report.max_points_per_tile << '\n';
        }
        if (report.spatial_grid_cells_per_axis != 0) {
            std::cout << "spatial_grid_cells_per_axis: "
                      << report.spatial_grid_cells_per_axis << '\n';
            std::cout << "spatial_grid_nominal_cell_count: "
                      << report.spatial_grid_nominal_cell_count << '\n';
        }
        if (report.spatial_grid_non_empty_cells != 0) {
            std::cout << "spatial_grid_non_empty_cells: "
                      << report.spatial_grid_non_empty_cells << '\n';
        }
        if (report.point_tile_chunk_count != 0) {
            std::cout << "point_tile_chunk_count: "
                      << report.point_tile_chunk_count << '\n';
        }
    }
    if (report.estimated_chunk_memory_bytes != 0) {
        std::cout << "estimated_chunk_memory_bytes: "
                  << report.estimated_chunk_memory_bytes << '\n';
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
    if (report.process_peak_resident_memory_bytes != 0) {
        std::cout << "process_peak_resident_memory_bytes: "
                  << report.process_peak_resident_memory_bytes << '\n';
        std::cout << "process_peak_resident_memory_source: "
                  << report.process_peak_resident_memory_source << '\n';
    }
    if (!report.temp_dir.empty()) {
        std::cout << "temp_dir: " << report.temp_dir.string() << '\n';
    }
    std::cout << "progress_phase: " << report.progress_phase << '\n';
    std::cout << "progress_percent: " << report.progress_percent << '\n';
    std::cout << "progress_update_count: "
              << report.progress_update_count << '\n';
    std::cout << "incremental_report_write_count: "
              << report.incremental_report_write_count << '\n';
    std::cout << "crs: " << report.crs_status << '\n';
    std::cout << "validation: " << report.validation_result << '\n';
    std::cout << "output_commit_status: " << report.output_commit_status
              << '\n';
    std::cout << "cancelled: " << (report.cancelled ? "yes" : "no") << '\n';
    if (!report.warnings.empty()) {
        std::cout << "warnings: " << report.warnings.size() << '\n';
        for (const std::string& warning : report.warnings) {
            std::cout << "warning: " << warning << '\n';
        }
    }
    if (!report.skipped_attributes.empty()) {
        std::cout << "skipped_attributes: "
                  << report.skipped_attributes.size() << '\n';
        for (const std::string& attribute : report.skipped_attributes) {
            std::cout << "skipped_attribute: " << attribute << '\n';
        }
    }
    if (!report.error.empty()) {
        std::cout << "error: " << report.error << '\n';
    }
}

void print_batch_summary(const opx::ConverterBatchReport& report) {
    std::cout << "input_directory: " << report.input_directory.string()
              << '\n';
    std::cout << "output_directory: " << report.output_directory.string()
              << '\n';
    std::cout << "converted_jobs: " << report.converted_jobs << '\n';
    std::cout << "failed_jobs: " << report.failed_jobs << '\n';
    std::cout << "total_point_count: " << report.total_point_count << '\n';
    std::cout << "conversion_seconds: " << report.conversion_seconds << '\n';
    if (report.points_per_second != 0.0) {
        std::cout << "points_per_second: " << report.points_per_second
                  << '\n';
    }
    if (report.process_peak_resident_memory_bytes != 0) {
        std::cout << "process_peak_resident_memory_bytes: "
                  << report.process_peak_resident_memory_bytes << '\n';
        std::cout << "process_peak_resident_memory_source: "
                  << report.process_peak_resident_memory_source << '\n';
    }
}

} // namespace

int main(int argc, char** argv) {
    if (argc == 2 &&
        (std::string(argv[1]) == "--help" || std::string(argv[1]) == "-h")) {
        print_usage();
        return 0;
    }

    opx::ConverterOptions options;
    bool inspect = false;
    std::optional<std::filesystem::path> report_path;
    std::vector<std::filesystem::path> positional;

    try {
        for (int i = 1; i < argc; ++i) {
            const std::string arg(argv[i]);
            auto require_value = [&](const char* name) -> std::string {
                if (i + 1 >= argc) {
                    throw std::invalid_argument(
                        std::string(name) + " requires a value.");
                }
                return argv[++i];
            };
            if (arg == "--inspect") {
                inspect = true;
            } else if (arg == "--recursive") {
                options.recursive = true;
            } else if (arg == "--report") {
                report_path = require_value("--report");
            } else if (arg == "--validate") {
                options.validate_output = true;
            } else if (arg == "--summary") {
                options.summary = true;
            } else if (arg == "--preset") {
                opx::apply_converter_preset(
                    options,
                    opx::converter_preset_from_name(
                        require_value("--preset")));
            } else if (arg == "--compression") {
                options.import_options.point_tile_attribute_compression =
                    parse_compression(require_value("--compression"));
            } else if (arg == "--tiling") {
                options.import_options.tiling_mode =
                    parse_tiling(require_value("--tiling"));
            } else if (arg == "--max-points-per-tile") {
                options.import_options.max_points_per_tile =
                    parse_u64(require_value("--max-points-per-tile"),
                              "max-points-per-tile");
            } else if (arg == "--chunk-size") {
                options.import_options.e57_chunk_size =
                    parse_u64(require_value("--chunk-size"), "chunk-size");
            } else if (arg == "--max-memory-mb") {
                options.import_options.max_memory_mb =
                    parse_u64(require_value("--max-memory-mb"),
                              "max-memory-mb");
            } else if (arg == "--temp-dir") {
                options.import_options.temp_dir = require_value("--temp-dir");
            } else if (arg == "--resume-report") {
                options.resume_report_path = require_value("--resume-report");
                std::cerr << "opx-converter: --resume-report is recorded for "
                             "diagnostics; resumable conversion is planned "
                             "for a later milestone.\n";
            } else if (arg == "--max-octree-depth") {
                options.import_options.max_octree_depth =
                    parse_u32(require_value("--max-octree-depth"),
                              "max-octree-depth");
            } else if (arg == "--tiles-per-axis") {
                options.import_options.tiles_per_axis =
                    parse_u32(require_value("--tiles-per-axis"),
                              "tiles-per-axis");
            } else if (arg == "--with-lod") {
                options.import_options.with_lod = true;
            } else if (arg == "--layout") {
                options.import_options.layout_profile =
                    parse_layout(require_value("--layout"));
            } else if (arg == "--viewer-compression") {
                const std::string value = require_value("--viewer-compression");
                if (value == "none") {
                    options.import_options.point_tile_attribute_compression =
                        opx::CompressionCodec::None;
                } else if (value == "zstd") {
                    options.import_options.point_tile_attribute_compression =
                        opx::CompressionCodec::Zstd;
                } else {
                    throw std::invalid_argument(
                        "Unknown viewer compression mode: " + value + ".");
                }
            } else if (arg == "--format") {
                options.import_options.format =
                    opx::pointcloud_format_from_name(
                        require_value("--format"));
            } else if (arg == "--delimiter") {
                options.import_options.delimiter =
                    opx::pointcloud_delimiter_from_name(
                        require_value("--delimiter"));
            } else if (arg == "--has-header") {
                options.import_options.has_header = true;
            } else if (arg == "--columns") {
                options.import_options.columns =
                    split_columns(require_value("--columns"));
            } else if (arg == "--crs") {
                options.import_options.epsg_code =
                    parse_epsg(require_value("--crs"));
            } else if (arg == "--scale") {
                options.import_options.coordinate_scale =
                    std::stod(require_value("--scale"));
            } else if (!arg.empty() && arg[0] == '-') {
                print_usage();
                return 2;
            } else {
                positional.emplace_back(arg);
            }
        }

        if (inspect) {
            if (positional.size() != 1) {
                print_usage();
                return 2;
            }
            const opx::ConverterJobReport report =
                opx::inspect_pointcloud_file(positional[0], options);
            print_job_summary(report);
            if (report_path) {
                opx::write_converter_report_json(report, *report_path);
            }
            return report.success ? 0 : 1;
        }

        if (positional.size() != 2) {
            print_usage();
            return 2;
        }

        if (std::filesystem::is_directory(positional[0])) {
            if (report_path) {
                options.incremental_report_path = *report_path;
            }
            opx::ConverterBatchReport report =
                opx::convert_pointcloud_directory(positional[0],
                                                  positional[1],
                                                  options);
            print_batch_summary(report);
            const std::filesystem::path summary_path =
                report_path ? *report_path
                            : positional[1] / "conversion_summary.json";
            opx::write_converter_report_json(report, summary_path);
            std::cout << "report: " << summary_path.string() << '\n';
            return report.failed_jobs == 0 ? 0 : 1;
        }

        if (report_path) {
            options.incremental_report_path = *report_path;
        }
        const opx::ConverterJobReport report =
            opx::convert_pointcloud_file(positional[0], positional[1], options);
        print_job_summary(report);
        if (report_path) {
            opx::write_converter_report_json(report, *report_path);
            std::cout << "report: " << report_path->string() << '\n';
        }
        return report.success ? 0 : 1;
    } catch (const std::exception& error) {
        std::cerr << "opx-converter: " << error.what() << '\n';
        return 1;
    }
}
