#include <opx/opx.hpp>

#include <exception>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

namespace {

void print_usage() {
    std::cerr << "Usage: opx-export-las [--write-wkt-vlr] "
                 "[--write-extra-bytes] "
                 "[--las-version 1.2|1.4] "
                 "[--report report.json] "
                 "<input.opx> <output.las>\n";
}

} // namespace

int main(int argc, char** argv) {
    if (argc == 2 &&
        (std::string(argv[1]) == "--help" || std::string(argv[1]) == "-h")) {
        print_usage();
        return 0;
    }
    opx::LasExportOptions options;
    std::optional<std::filesystem::path> report_path;
    std::vector<std::string> positional;
    for (int i = 1; i < argc; ++i) {
        const std::string arg(argv[i]);
        if (arg == "--write-wkt-vlr") {
            options.write_wkt_vlr = true;
        } else if (arg == "--write-extra-bytes") {
            options.write_extra_bytes = true;
        } else if (arg == "--las-version") {
            if (i + 1 >= argc) {
                print_usage();
                return 2;
            }
            const std::string version(argv[++i]);
            if (version == "1.2") {
                options.version_minor = opx::kSupportedLasVersionMinor;
            } else if (version == "1.4") {
                options.version_minor = opx::kSupportedLas14VersionMinor;
            } else {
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
        if (output_path.extension() == ".laz" ||
            output_path.extension() == ".LAZ") {
            throw opx::LasError("LAZ compression is not supported.");
        }

        opx::LasExportReport report;
        opx::export_opx_file_to_las(input_path, output_path, options,
                                    &report);
        const opx::LasFile las = opx::read_las_file(output_path);
        std::cout << "Exported OPX file: " << input_path.string() << '\n';
        std::cout << "Wrote LAS file: " << output_path.string() << '\n';
        std::cout << "version: " << static_cast<int>(las.header.version_major)
                  << '.' << static_cast<int>(las.header.version_minor)
                  << '\n';
        std::cout << "points: " << las.points.size() << '\n';
        std::cout << "point_format: "
                  << opx::las_point_format_name(
                         las.header.point_data_format)
                  << '\n';
        std::cout << "crs_source: " << report.crs_source << '\n';
        std::cout << "vlr_count: " << las.vlrs.size() << '\n';
        std::cout << "evlr_count: " << las.evlrs.size() << '\n';
        const opx::LasExtraBytesMetadata extra =
            opx::parse_las_extra_bytes_metadata(las.vlrs);
        std::cout << "extra_bytes_vlr: "
                  << (extra.present ? "yes" : "no") << '\n';
        if (!report.skipped_attributes.empty()) {
            std::cout << "skipped_attributes: "
                      << report.skipped_attributes.size() << '\n';
        }
        if (!report.warnings.empty()) {
            std::cout << "warnings: " << report.warnings.size() << '\n';
        }
        if (report_path) {
            opx::write_las_export_report_file(*report_path, report);
            std::cout << "report: " << report_path->string() << '\n';
        }
    } catch (const std::exception& error) {
        std::cerr << "opx-export-las: " << error.what() << '\n';
        return 1;
    }

    return 0;
}
