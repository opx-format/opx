#include <opx/opx.hpp>

#include <cstdint>
#include <exception>
#include <filesystem>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void print_usage() {
    std::cerr << "Usage: opx-import-las [--prefer-wkt-crs] "
                 "[--include-extra-bytes] "
                 "[--chunk-size N] "
                 "[--max-memory-mb N] "
                 "[--report report.json] "
                 "<input.las> <output.opx>\n";
}

std::uint64_t parse_u64(const std::string& value, const char* name) {
    std::size_t consumed = 0;
    const unsigned long long parsed = std::stoull(value, &consumed, 10);
    if (consumed != value.size()) {
        throw std::invalid_argument(std::string("Invalid ") + name + ": " +
                                    value);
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
    opx::LasImportOptions options;
    std::optional<std::filesystem::path> report_path;
    std::vector<std::string> positional;
    for (int i = 1; i < argc; ++i) {
        const std::string arg(argv[i]);
        if (arg == "--prefer-wkt-crs") {
            options.prefer_wkt_crs = true;
        } else if (arg == "--include-extra-bytes") {
            options.include_extra_bytes = true;
        } else if (arg == "--chunk-size") {
            if (i + 1 >= argc) {
                print_usage();
                return 2;
            }
            try {
                options.chunk_size = parse_u64(argv[++i], "chunk-size");
            } catch (const std::exception&) {
                print_usage();
                return 2;
            }
        } else if (arg == "--max-memory-mb") {
            if (i + 1 >= argc) {
                print_usage();
                return 2;
            }
            try {
                options.max_memory_mb = parse_u64(argv[++i],
                                                  "max-memory-mb");
            } catch (const std::exception&) {
                print_usage();
                return 2;
            }
        } else if (arg == "--report") {
            if (i + 1 >= argc) {
                print_usage();
                return 2;
            }
            report_path = std::filesystem::path(argv[++i]);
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

    try {
        const std::filesystem::path input_path(positional[0]);
        const std::filesystem::path output_path(positional[1]);
        if (input_path.extension() == ".laz" ||
            input_path.extension() == ".LAZ") {
            throw opx::LasError("LAZ compression is not supported.");
        }

        opx::LasImportReport report;
        const opx::DatasetBuildResult result =
            opx::import_las_file_to_opx(input_path,
                                        output_path,
                                        options,
                                        &report);
        const opx::Dataset dataset = opx::open_dataset(output_path);
        std::cout << "Imported LAS file: " << input_path.string() << '\n';
        std::cout << "Wrote OPX file: " << output_path.string() << '\n';
        std::cout << "points: " << result.point_count << '\n';
        std::cout << "point_format: "
                  << opx::las_point_format_name(report.point_format) << '\n';
        if (report.estimated_import_memory_bytes != 0) {
            std::cout << "estimated_import_memory_bytes: "
                      << report.estimated_import_memory_bytes << '\n';
        }
        std::cout << "streaming_status: " << report.streaming_status << '\n';
        std::cout << "chunk_size: " << report.chunk_size << '\n';
        if (report.memory_guard_limit_bytes != 0) {
            std::cout << "memory_guard_limit_bytes: "
                      << report.memory_guard_limit_bytes << '\n';
            std::cout << "memory_guard_source: "
                      << report.memory_guard_source << '\n';
        }
        std::cout << "point_tiles: "
                  << result.point_tile_descriptors.size() << '\n';
        std::cout << "file_size: " << result.file_size << '\n';
        std::cout << "crs_source: " << report.crs_source << '\n';
        const bool crs_detected =
            dataset.crs().has_value() &&
            (dataset.crs()->epsg_code != 0 || !dataset.crs()->wkt2.empty());
        std::cout << "crs_detected: "
                  << (crs_detected ? "yes" : "no") << '\n';
        if (crs_detected) {
            if (dataset.crs()->epsg_code != 0) {
                std::cout << "crs_epsg: " << dataset.crs()->epsg_code
                          << '\n';
            }
            std::cout << "crs_wkt: "
                      << (dataset.crs()->wkt2.empty() ? "no" : "yes")
                      << '\n';
        }
        if (dataset.metadata() &&
            dataset.metadata()->has("las.extra_bytes.imported_count")) {
            std::cout << "extra_bytes_imported: "
                      << dataset.metadata()->get_uint64(
                             "las.extra_bytes.imported_count")
                      << '\n';
        }
        if (!report.skipped_attributes.empty()) {
            std::cout << "skipped_attributes: "
                      << report.skipped_attributes.size() << '\n';
        }
        if (!report.warnings.empty()) {
            std::cout << "warnings: " << report.warnings.size() << '\n';
        }
        if (report_path) {
            opx::write_las_import_report_file(*report_path, report);
            std::cout << "report: " << report_path->string() << '\n';
        }
    } catch (const std::exception& error) {
        std::cerr << "opx-import-las: " << error.what() << '\n';
        return 1;
    }

    return 0;
}
