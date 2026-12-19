#include <opx/opx.hpp>

#include <array>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

namespace {

opx::LasVlr make_wkt_vlr() {
    const std::string wkt =
        "PROJCRS[\"WGS 84 / UTM zone 33N\","
        "BASEGEOGCRS[\"WGS 84\"],ID[\"EPSG\",32633]]";
    opx::LasVlr vlr;
    vlr.user_id = "LASF_Projection";
    vlr.record_id = 2112;
    vlr.description = "OGC WKT CRS";
    vlr.payload.assign(wkt.begin(), wkt.end());
    return vlr;
}

opx::LasFile make_smoke_las() {
    opx::LasFile las;
    las.header.system_identifier = "OPX smoke";
    las.header.generating_software = "opx-test-las-smoke";
    las.header.scale_x = 0.001;
    las.header.scale_y = 0.001;
    las.header.scale_z = 0.001;
    las.header.offset_x = 500000.0;
    las.header.offset_y = 5700000.0;
    las.header.offset_z = 100.0;
    las.header.point_data_format = opx::LasPointFormat::Format3;
    las.vlrs.push_back(make_wkt_vlr());

    opx::LasPoint first;
    first.x = 0;
    first.y = 0;
    first.z = 0;
    first.intensity = 100;
    first.return_number = 1;
    first.number_of_returns = 2;
    first.classification = 2;
    first.scan_angle_rank = -1;
    first.user_data = 7;
    first.point_source_id = 42;
    first.gps_time = 1000.25;
    first.rgb = std::array<std::uint16_t, 3>{1000, 2000, 3000};
    las.points.push_back(first);

    opx::LasPoint second = first;
    second.x = 1000;
    second.y = 2000;
    second.z = 3000;
    second.intensity = 200;
    second.return_number = 2;
    second.classification = 6;
    second.gps_time = 1001.25;
    second.rgb = std::array<std::uint16_t, 3>{4000, 5000, 6000};
    las.points.push_back(second);

    return las;
}

std::string read_text(const std::filesystem::path& path) {
    std::ifstream input(path);
    if (!input) {
        throw std::runtime_error("Failed to read " + path.string());
    }
    return std::string(std::istreambuf_iterator<char>(input),
                       std::istreambuf_iterator<char>());
}

void expect(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

int generate(int argc, char** argv) {
    if (argc != 3) {
        std::cerr << "Usage: opx-test-las-smoke generate <output.las>\n";
        return 2;
    }
    opx::write_las_file(argv[2], make_smoke_las());
    std::cout << "Generated LAS smoke fixture: " << argv[2] << '\n';
    return 0;
}

int verify(int argc, char** argv) {
    if (argc != 5) {
        std::cerr << "Usage: opx-test-las-smoke verify <roundtrip.las> "
                     "<import-report.json> <export-report.json>\n";
        return 2;
    }

    const opx::LasFile las = opx::read_las_file(argv[2]);
    expect(las.points.size() == 2, "Roundtrip LAS point count changed.");
    expect(las.header.point_data_format == opx::LasPointFormat::Format3,
           "Roundtrip LAS point format is not format 3.");
    expect(las.points[0].intensity == 100 && las.points[1].intensity == 200,
           "Roundtrip LAS intensity values changed.");
    expect(las.points[0].classification == 2 &&
               las.points[1].classification == 6,
           "Roundtrip LAS classification values changed.");
    expect(las.points[0].gps_time && las.points[1].gps_time,
           "Roundtrip LAS GPS time values are missing.");
    expect(las.points[0].rgb && las.points[1].rgb,
           "Roundtrip LAS RGB values are missing.");

    const opx::LasWktMetadata wkt = opx::parse_las_wkt_metadata(las.vlrs);
    expect(wkt.present && wkt.valid,
           "Roundtrip LAS WKT VLR is missing or invalid.");
    expect(wkt.epsg_code && *wkt.epsg_code == 32633,
           "Roundtrip LAS WKT EPSG authority was not preserved.");

    const std::string import_report = read_text(argv[3]);
    const std::string export_report = read_text(argv[4]);
    expect(import_report.find("\"output_point_count\":2") !=
               std::string::npos,
           "Import report does not contain expected point count.");
    expect(import_report.find("\"crs_source\":\"wkt\"") !=
               std::string::npos,
           "Import report does not record WKT CRS source.");
    expect(export_report.find("\"output_point_count\":2") !=
               std::string::npos,
           "Export report does not contain expected point count.");
    expect(export_report.find("\"crs_source\":\"wkt\"") !=
               std::string::npos,
           "Export report does not record WKT CRS source.");

    std::cout << "Verified LAS smoke roundtrip\n";
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    try {
        if (argc < 2) {
            std::cerr << "Usage: opx-test-las-smoke <generate|verify> ...\n";
            return 2;
        }
        const std::string command(argv[1]);
        if (command == "generate") {
            return generate(argc, argv);
        }
        if (command == "verify") {
            return verify(argc, argv);
        }
        std::cerr << "Unknown opx-test-las-smoke command: " << command << '\n';
        return 2;
    } catch (const std::exception& error) {
        std::cerr << "opx-test-las-smoke: " << error.what() << '\n';
        return 1;
    }
}
