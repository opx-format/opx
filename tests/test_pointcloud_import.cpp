#include <opx/opx.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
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

std::filesystem::path test_path(const std::string& name) {
    return std::filesystem::current_path() / name;
}

void write_text(const std::filesystem::path& path, const std::string& text) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        throw std::runtime_error("failed to write " + path.string());
    }
    output << text;
}

void set_env_var(const char* name, const char* value) {
#ifdef _WIN32
    if (_putenv_s(name, value) != 0) {
        throw std::runtime_error("failed to set environment variable");
    }
#else
    if (setenv(name, value, 1) != 0) {
        throw std::runtime_error("failed to set environment variable");
    }
#endif
}

void unset_env_var(const char* name) {
#ifdef _WIN32
    if (_putenv_s(name, "") != 0) {
        throw std::runtime_error("failed to unset environment variable");
    }
#else
    if (unsetenv(name) != 0) {
        throw std::runtime_error("failed to unset environment variable");
    }
#endif
}

opx::Box3i wide_bounds() {
    return opx::Box3i{
        opx::IntVector3{-10'000'000'000LL,
                        -10'000'000'000LL,
                        -10'000'000'000LL},
        opx::IntVector3{10'000'000'000LL,
                        10'000'000'000LL,
                        10'000'000'000LL}};
}

opx::PointCloudImportOptions default_options() {
    opx::PointCloudImportOptions options;
    options.tiles_per_axis = 2;
    options.coordinate_scale = 0.001;
    return options;
}

opx::Dataset import_file(const std::filesystem::path& input,
                         const std::filesystem::path& output,
                         opx::PointCloudImportOptions options,
                         opx::PointCloudImportReport* report = nullptr) {
    std::filesystem::remove(output);
    opx::import_pointcloud_to_opx(input, output, options, report);
    return opx::open_dataset(output);
}

void expect_count(TestContext& context,
                  const opx::Dataset& dataset,
                  std::uint64_t expected) {
    context.expect(dataset.count_points(wide_bounds()) == expected,
                   "imported dataset point count mismatch");
}

void write_xyz_fixture(const std::filesystem::path& path) {
    write_text(path, "0 0 0\n1 2 3\n4 5 6\n");
}

void write_csv_fixture(const std::filesystem::path& path) {
    write_text(path,
               "X,Y,Z,intensity,red,green,blue,classification,gps_time\n"
               "1,2,3,100,10,20,30,2,1000.5\n"
               "4,5,6,200,40,50,60,6,1001.5\n");
}

void write_large_csv_fixture(const std::filesystem::path& path,
                             std::uint64_t point_count) {
    std::array<char, 64 * 1024> buffer{};
    std::ofstream output;
    output.rdbuf()->pubsetbuf(buffer.data(),
                             static_cast<std::streamsize>(buffer.size()));
    output.open(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        throw std::runtime_error("failed to write " + path.string());
    }
    output << "x,y,z,intensity,red,green,blue,classification\n";
    for (std::uint64_t i = 0; i < point_count; ++i) {
        output << 500'000'000ULL + i % 1'000ULL << ','
               << 5'700'000'000ULL + i / 1'000ULL << ','
               << i % 257ULL << ','
               << i % 4'096ULL << ','
               << i % 65'536ULL << ','
               << (i * 3ULL) % 65'536ULL << ','
               << (i * 7ULL) % 65'536ULL << ','
               << i % 32ULL << '\n';
    }
}

void write_semicolon_fixture(const std::filesystem::path& path) {
    write_text(path,
               "x;y;z;intensity\n"
               "1;2;3;11\n"
               "4;5;6;12\n");
}

void write_pts_fixture(const std::filesystem::path& path) {
    write_text(path,
               "2\n"
               "0 0 0 10 255 0 0\n"
               "1 1 1 20 0 255 0\n"
               "1\n"
               "2 2 2 30\n");
}

void write_ptx_fixture(const std::filesystem::path& path) {
    write_text(path,
               "2\n"
               "2\n"
               "0 0 0\n"
               "1 0 0\n"
               "0 1 0\n"
               "0 0 1\n"
               "1 0 0 0\n"
               "0 1 0 0\n"
               "0 0 1 0\n"
               "0 0 0 1\n"
               "0 0 0 0\n"
               "1 2 3 10 255 0 0\n"
               "4 5 6 20 0 255 0\n"
               "7 8 9 30\n");
}

void write_ply_fixture(const std::filesystem::path& path) {
    write_text(path,
               "ply\n"
               "format ascii 1.0\n"
               "element vertex 2\n"
               "property float x\n"
               "property float y\n"
               "property float z\n"
               "property uchar red\n"
               "property uchar green\n"
               "property uchar blue\n"
               "property float nx\n"
               "property float ny\n"
               "property float nz\n"
               "end_header\n"
               "0 0 0 255 0 0 0 0 1\n"
               "1 1 1 0 255 0 0 1 0\n");
}

void write_u8(std::ostream& output, std::uint8_t value) {
    output.put(static_cast<char>(value));
}

void write_le_u16(std::vector<std::uint8_t>& bytes,
                  std::size_t offset,
                  std::uint16_t value) {
    bytes.at(offset) = static_cast<std::uint8_t>(value & 0xffU);
    bytes.at(offset + 1U) = static_cast<std::uint8_t>((value >> 8U) & 0xffU);
}

void write_le_u32(std::vector<std::uint8_t>& bytes,
                  std::size_t offset,
                  std::uint32_t value) {
    for (std::size_t i = 0; i < 4U; ++i) {
        bytes.at(offset + i) =
            static_cast<std::uint8_t>((value >> (i * 8U)) & 0xffU);
    }
}

void write_minimal_laz_header_fixture(const std::filesystem::path& path,
                                      std::uint32_t point_count) {
    std::vector<std::uint8_t> bytes(opx::kLas12HeaderSize, 0);
    bytes[0] = 'L';
    bytes[1] = 'A';
    bytes[2] = 'S';
    bytes[3] = 'F';
    bytes[24] = opx::kSupportedLasVersionMajor;
    bytes[25] = opx::kSupportedLasVersionMinor;
    write_le_u16(bytes, 94, opx::kLas12HeaderSize);
    write_le_u32(bytes, 96, opx::kLas12HeaderSize);
    bytes[104] = 0x80U; // LASzip compressed point format 0 marker.
    write_le_u16(bytes, 105, 20);
    write_le_u32(bytes, 107, point_count);

    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        throw std::runtime_error("failed to write " + path.string());
    }
    output.write(reinterpret_cast<const char*>(bytes.data()),
                 static_cast<std::streamsize>(bytes.size()));
}

void write_f32(std::ostream& output, float value, bool big_endian) {
    std::uint32_t raw = 0;
    std::memcpy(&raw, &value, sizeof(raw));
    std::array<unsigned char, 4> bytes{};
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        const std::size_t shift =
            big_endian ? (bytes.size() - 1U - i) * 8U : i * 8U;
        bytes[i] = static_cast<unsigned char>((raw >> shift) & 0xffU);
    }
    output.write(reinterpret_cast<const char*>(bytes.data()),
                 static_cast<std::streamsize>(bytes.size()));
}

void write_binary_ply_fixture(const std::filesystem::path& path,
                              bool big_endian) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        throw std::runtime_error("failed to write " + path.string());
    }
    output << "ply\n"
           << (big_endian ? "format binary_big_endian 1.0\n"
                          : "format binary_little_endian 1.0\n")
           << "element vertex 2\n"
           << "property float x\n"
           << "property float y\n"
           << "property float z\n"
           << "property uchar red\n"
           << "property uchar green\n"
           << "property uchar blue\n"
           << "property float nx\n"
           << "property float ny\n"
           << "property float nz\n"
           << "property float intensity\n"
           << "end_header\n";

    const struct Vertex {
        float x;
        float y;
        float z;
        std::uint8_t red;
        std::uint8_t green;
        std::uint8_t blue;
        float nx;
        float ny;
        float nz;
        float intensity;
    } vertices[] = {
        {0.0F, 0.0F, 0.0F, 255, 0, 0, 0.0F, 0.0F, 1.0F, 42.0F},
        {1.0F, 2.0F, 3.0F, 0, 255, 0, 0.0F, 1.0F, 0.0F, 77.0F}};

    for (const Vertex& vertex : vertices) {
        write_f32(output, vertex.x, big_endian);
        write_f32(output, vertex.y, big_endian);
        write_f32(output, vertex.z, big_endian);
        write_u8(output, vertex.red);
        write_u8(output, vertex.green);
        write_u8(output, vertex.blue);
        write_f32(output, vertex.nx, big_endian);
        write_f32(output, vertex.ny, big_endian);
        write_f32(output, vertex.nz, big_endian);
        write_f32(output, vertex.intensity, big_endian);
    }
}

void test_xyz_import(TestContext& context) {
    const auto input = test_path("import.xyz");
    const auto output = test_path("import-xyz.opx");
    write_xyz_fixture(input);
    opx::PointCloudImportReport report;
    const opx::Dataset dataset =
        import_file(input, output, default_options(), &report);
    expect_count(context, dataset, 3);
    context.expect(report.detected_format == opx::DetectedPointCloudFormat::XYZ,
                   "XYZ format was not detected");
}

void test_csv_header_rgb_intensity(TestContext& context) {
    const auto input = test_path("import.csv");
    const auto output = test_path("import-csv.opx");
    write_csv_fixture(input);
    opx::PointCloudImportReport report;
    opx::PointCloudImportOptions options = default_options();
    options.has_header = true;
    const opx::Dataset dataset = import_file(input, output, options, &report);
    expect_count(context, dataset, 2);
    context.expect(report.color_status == "imported",
                   "CSV RGB was not imported");
    context.expect(report.intensity_status == "imported",
                   "CSV intensity was not imported");
    const std::string json = opx::pointcloud_import_report_to_json(report);
    context.expect(json.find("\"detected_format\":\"XYZ\"") !=
                       std::string::npos,
                   "report JSON did not include format");
}

void test_semicolon_csv(TestContext& context) {
    const auto input = test_path("import-semicolon.csv");
    const auto output = test_path("import-semicolon.opx");
    write_semicolon_fixture(input);
    opx::PointCloudImportOptions options = default_options();
    options.delimiter = opx::PointCloudTextDelimiter::Semicolon;
    options.has_header = true;
    expect_count(context, import_file(input, output, options), 2);
}

void test_auto_header_after_blank_lines(TestContext& context) {
    const auto input = test_path("import-leading-blank.csv");
    const auto output = test_path("import-leading-blank.opx");
    write_text(input,
               "\n  \n"
               "x,y,z,intensity\n"
               "0,0,0,10\n"
               "1,2,3,20\n");
    opx::PointCloudImportReport report;
    expect_count(context,
                 import_file(input, output, default_options(), &report),
                 2);
    context.expect(report.declared_point_count == 2,
                   "preflight should detect the first non-empty row as a "
                   "header");
    context.expect(report.point_count_status == "matched",
                   "leading blank rows should not produce a point-count "
                   "mismatch");
}

void test_fast_numeric_text_parser(TestContext& context) {
    const auto input = test_path("import-fast-numeric.csv");
    const auto output = test_path("import-fast-numeric.opx");
    write_text(input,
               "x,y,z\n"
               " +1.25e2 , -2.5E1 , 3.0 \n"
               "-0.5,+0.25,1e-3\n");
    opx::PointCloudImportOptions options = default_options();
    options.has_header = true;
    const opx::Dataset dataset = import_file(input, output, options);
    expect_count(context, dataset, 2);

    std::vector<std::int64_t> x_coordinates;
    for (const opx::PointBatch& batch : dataset.query_points(wide_bounds())) {
        x_coordinates.insert(x_coordinates.end(),
                             batch.x().begin(),
                             batch.x().end());
    }
    std::sort(x_coordinates.begin(), x_coordinates.end());
    context.expect(x_coordinates ==
                       std::vector<std::int64_t>{-500, 125'000},
                   "fast numeric parser changed coordinate values");
}

void test_malformed_row_warning(TestContext& context) {
    const auto input = test_path("import-malformed.xyz");
    const auto output = test_path("import-malformed.opx");
    write_text(input, "x y z\n0 0 0\nbad row\n1 1 1\n");
    opx::PointCloudImportOptions options = default_options();
    options.has_header = true;
    opx::PointCloudImportReport report;
    expect_count(context, import_file(input, output, options, &report), 2);
    context.expect(!report.warnings.empty(),
                   "malformed row did not produce a warning");
    context.expect(report.declared_point_count > report.point_count,
                   "malformed row test should preserve declared count");
    context.expect(std::any_of(report.warnings.begin(),
                               report.warnings.end(),
                               [](const std::string& warning) {
                                   return warning.find("Imported 2 of") !=
                                       std::string::npos;
                               }),
                   "partial import warning should mention imported and "
                   "declared point counts");
}

void test_pts_import(TestContext& context) {
    const auto input = test_path("import.pts");
    const auto output = test_path("import-pts.opx");
    write_pts_fixture(input);
    opx::PointCloudImportOptions options = default_options();
    options.format = opx::DetectedPointCloudFormat::PTS;
    opx::PointCloudImportReport report;
    expect_count(context, import_file(input, output, options, &report), 3);
    context.expect(report.scanner_setup_status == "metadata preserved",
                   "PTS scan metadata status missing");
}

void test_ptx_import(TestContext& context) {
    const auto input = test_path("import.ptx");
    const auto output = test_path("import-ptx.opx");
    write_ptx_fixture(input);
    opx::PointCloudImportOptions options = default_options();
    options.format = opx::DetectedPointCloudFormat::PTX;
    opx::PointCloudImportReport report;
    expect_count(context, import_file(input, output, options, &report), 3);
    context.expect(!report.warnings.empty(),
                   "PTX invalid point skip warning missing");
}

void test_ply_import(TestContext& context) {
    const auto input = test_path("import.ply");
    const auto output = test_path("import-ply.opx");
    write_ply_fixture(input);
    opx::PointCloudImportOptions options = default_options();
    options.format = opx::DetectedPointCloudFormat::PLY;
    opx::PointCloudImportReport report;
    expect_count(context, import_file(input, output, options, &report), 2);
    const auto found = std::find(report.imported_attributes.begin(),
                                 report.imported_attributes.end(),
                                 "normal_z");
    context.expect(found != report.imported_attributes.end(),
                   "PLY normals were not imported as attributes");
}

void test_binary_ply_little_endian_import(TestContext& context) {
    const auto input = test_path("import-binary-le.ply");
    const auto output = test_path("import-binary-le.opx");
    write_binary_ply_fixture(input, false);
    opx::PointCloudImportOptions options = default_options();
    options.format = opx::DetectedPointCloudFormat::PLY;
    opx::PointCloudImportReport report;
    expect_count(context, import_file(input, output, options, &report), 2);
    context.expect(report.color_status == "imported",
                   "Binary PLY RGB was not imported");
    context.expect(report.intensity_status == "imported",
                   "Binary PLY intensity was not imported");
    context.expect(std::find(report.imported_attributes.begin(),
                             report.imported_attributes.end(),
                             "normal_z") != report.imported_attributes.end(),
                   "Binary PLY normals were not imported");
}

void test_binary_ply_big_endian_import(TestContext& context) {
    const auto input = test_path("import-binary-be.ply");
    const auto output = test_path("import-binary-be.opx");
    write_binary_ply_fixture(input, true);
    opx::PointCloudImportOptions options = default_options();
    options.format = opx::DetectedPointCloudFormat::PLY;
    opx::PointCloudImportReport report;
    expect_count(context, import_file(input, output, options, &report), 2);
    context.expect(report.color_status == "imported",
                   "Big-endian binary PLY RGB was not imported");
}

void test_chunked_generic_pointcloud_staging(TestContext& context) {
    const std::filesystem::path temp_dir =
        test_path("opx-generic-chunk-staging");
    std::filesystem::remove_all(temp_dir);

    auto verify = [&](const std::filesystem::path& input,
                      const std::filesystem::path& output,
                      opx::PointCloudImportOptions options,
                      std::uint64_t expected_points,
                      const char* format_name) {
        options.e57_chunk_size = 1;
        options.max_points_per_tile = 1;
        options.layout_profile = opx::LayoutProfile::CloudOptimized;
        options.with_integrity = true;
        options.temp_dir = temp_dir;
        opx::PointCloudImportReport report;
        const opx::Dataset dataset =
            import_file(input, output, options, &report);
        expect_count(context, dataset, expected_points);
        context.expect(dataset.point_tile_blocks().size() == expected_points,
                       "chunked generic import did not create bounded tiles");
        context.expect(report.point_tile_chunk_count == expected_points,
                       "chunked generic report lost tile count");
        context.expect(report.tile_strategy == "external_spatial_grid",
                       "chunked generic report lost tile strategy");
        context.expect(report.spatial_grid_cells_per_axis == 2,
                       "chunked generic report lost spatial grid axis");
        context.expect(report.spatial_grid_non_empty_cells != 0,
                       "chunked generic report lost non-empty cells");
        context.expect(report.streaming_status.find(
                           "chunked staged PointTiles") != std::string::npos,
                       "chunked generic report lost streaming status");
        context.expect(report.estimated_chunk_memory_bytes != 0,
                       "chunked generic report lost chunk memory estimate");
        context.expect(report.estimated_temp_storage_bytes != 0,
                       "chunked generic report lost staging estimate");
        context.expect(!dataset.integrity_blocks().empty(),
                       "chunked generic import did not write integrity block");
        context.expect(report.detected_format !=
                           opx::DetectedPointCloudFormat::Unknown,
                       format_name);
        context.expect(std::filesystem::is_empty(temp_dir),
                       "chunked generic import left temporary payloads");
    };

    const auto xyz = test_path("chunked-generic.xyz");
    write_xyz_fixture(xyz);
    verify(xyz,
           test_path("chunked-generic-xyz.opx"),
           default_options(),
           3,
           "chunked XYZ format detection failed");

    const auto csv = test_path("chunked-generic.csv");
    write_csv_fixture(csv);
    opx::PointCloudImportOptions csv_options = default_options();
    csv_options.has_header = true;
    verify(csv,
           test_path("chunked-generic-csv.opx"),
           csv_options,
           2,
           "chunked CSV format detection failed");

    const auto pts = test_path("chunked-generic.pts");
    write_pts_fixture(pts);
    opx::PointCloudImportOptions pts_options = default_options();
    pts_options.format = opx::DetectedPointCloudFormat::PTS;
    verify(pts,
           test_path("chunked-generic-pts.opx"),
           pts_options,
           3,
           "chunked PTS format detection failed");

    const auto ptx = test_path("chunked-generic.ptx");
    write_ptx_fixture(ptx);
    opx::PointCloudImportOptions ptx_options = default_options();
    ptx_options.format = opx::DetectedPointCloudFormat::PTX;
    verify(ptx,
           test_path("chunked-generic-ptx.opx"),
           ptx_options,
           3,
           "chunked PTX format detection failed");

    const auto ply = test_path("chunked-generic.ply");
    write_ply_fixture(ply);
    opx::PointCloudImportOptions ply_options = default_options();
    ply_options.format = opx::DetectedPointCloudFormat::PLY;
    verify(ply,
           test_path("chunked-generic-ply.opx"),
           ply_options,
           2,
           "chunked PLY format detection failed");

    const auto binary_ply = test_path("chunked-generic-binary.ply");
    write_binary_ply_fixture(binary_ply, false);
    verify(binary_ply,
           test_path("chunked-generic-binary-ply.opx"),
           ply_options,
           2,
           "chunked binary PLY format detection failed");

    std::filesystem::remove_all(temp_dir);
}

void test_chunked_generic_spatial_locality(TestContext& context) {
    const auto input = test_path("chunked-spatial-locality.csv");
    const auto output = test_path("chunked-spatial-locality.opx");
    write_text(input,
               "x,y,z,classification,normal_x,normal_y,normal_z\n"
               "0,0,0,2,1,0,0\n"
               "1000,0,0,6,0,1,0\n"
               "1,0,0,2,1,0,0\n"
               "1001,0,0,6,0,1,0\n"
               "2,0,0,2,1,0,0\n"
               "1002,0,0,6,0,1,0\n"
               "3,0,0,2,1,0,0\n"
               "1003,0,0,6,0,1,0\n");

    opx::PointCloudImportOptions options = default_options();
    options.has_header = true;
    options.e57_chunk_size = 2;
    options.max_points_per_tile = 2;
    options.tiles_per_axis = 2;
    std::uint64_t staged_progress_updates = 0;
    options.progress_callback =
        [&](const opx::PointCloudImportProgress& progress) {
            if (progress.phase ==
                    opx::PointCloudImportProgressPhase::ChunkImport &&
                progress.imported_points != 0) {
                ++staged_progress_updates;
            }
        };
    opx::PointCloudImportReport report;
    const opx::Dataset dataset =
        import_file(input, output, options, &report);

    context.expect(dataset.point_tile_blocks().size() == 4,
                   "spatial staging did not enforce per-cell tile limits");
    context.expect(report.tile_strategy == "external_spatial_grid",
                   "spatial staging report lost strategy");
    context.expect(report.spatial_grid_non_empty_cells == 2,
                   "spatial staging did not isolate distant clusters");
    context.expect(std::find(report.imported_attributes.begin(),
                             report.imported_attributes.end(),
                             "classification") !=
                       report.imported_attributes.end(),
                   "spatial staging lost standard attribute reporting");
    context.expect(std::find(report.imported_attributes.begin(),
                             report.imported_attributes.end(),
                             "normal_x") != report.imported_attributes.end(),
                   "spatial staging lost custom attribute reporting");
    context.expect(staged_progress_updates >= 4,
                   "spatial staging did not report batch progress");

    const opx::Box3i left_bounds{
        opx::IntVector3{-1, -1, -1},
        opx::IntVector3{4'000, 1, 1}};
    const opx::Box3i right_bounds{
        opx::IntVector3{999'000, -1, -1},
        opx::IntVector3{1'004'000, 1, 1}};
    const auto left_tiles = dataset.query_tiles(left_bounds);
    const auto right_tiles = dataset.query_tiles(right_bounds);
    context.expect(left_tiles.size() == 2,
                   "left bbox query did not isolate left spatial tiles");
    context.expect(right_tiles.size() == 2,
                   "right bbox query did not isolate right spatial tiles");
    for (const opx::SpatialNodeDescriptor& node : left_tiles) {
        const opx::PointTile tile = dataset.read_point_tile(node);
        context.expect(tile.schema.find("classification") != nullptr,
                       "spatial staging lost classification schema");
        context.expect(tile.schema.find("normal_x") != nullptr &&
                           tile.schema.find("normal_y") != nullptr &&
                           tile.schema.find("normal_z") != nullptr,
                       "spatial staging lost normal attributes");
        const auto normal_x = std::find_if(
            tile.attribute_streams.begin(),
            tile.attribute_streams.end(),
            [](const opx::AttributeValueStream& stream) {
                return stream.attribute_name == "normal_x";
            });
        context.expect(normal_x != tile.attribute_streams.end() &&
                           std::all_of(normal_x->float_values.begin(),
                                       normal_x->float_values.end(),
                                       [](double value) {
                                           return value == 1.0;
                                       }),
                       "spatial staging changed normal values");
    }

    std::filesystem::remove(input);
    std::filesystem::remove(output);
}

void test_malformed_row_warnings_are_bounded(TestContext& context) {
    const auto input = test_path("bounded-malformed.xyz");
    const auto output = test_path("bounded-malformed.opx");
    std::ofstream fixture(input, std::ios::binary | std::ios::trunc);
    fixture << "0 0 0\n";
    for (std::uint32_t index = 0; index < 250U; ++index) {
        fixture << "invalid point row " << index << "\n";
    }
    fixture << "1 1 1\n";
    fixture.close();

    opx::PointCloudImportOptions options = default_options();
    options.e57_chunk_size = 1;
    options.max_points_per_tile = 1;
    opx::PointCloudImportReport report;
    expect_count(context, import_file(input, output, options, &report), 2);
    context.expect(report.warnings.size() <= 103U,
                   "malformed-row details grew without a bound");
    context.expect(std::find_if(
                       report.warnings.begin(),
                       report.warnings.end(),
                       [](const std::string& warning) {
                           return warning.find("warnings suppressed") !=
                                  std::string::npos;
                       }) != report.warnings.end(),
                   "malformed-row warning suppression was not reported");
    const opx::Dataset dataset = opx::open_dataset(output);
    context.expect(dataset.metadata().has_value(),
                   "malformed-row import omitted metadata");
    context.expect(dataset.metadata()->get_uint64(
                       "import.malformed_row_warnings") == 250U,
                       "malformed-row metadata lost the total count");
}

void test_temp_storage_guard_fails_before_staging(TestContext& context) {
    const auto input = test_path("temp-storage-guard.xyz");
    const auto output = test_path("temp-storage-guard.opx");
    write_xyz_fixture(input);
    std::filesystem::remove(output);

    opx::PointCloudImportOptions options = default_options();
    options.e57_chunk_size = 1;
    options.max_points_per_tile = 1;
    opx::PointCloudImportReport report;
    bool failed_clearly = false;
    set_env_var("OPX_IMPORT_AVAILABLE_TEMP_BYTES", "1");
    try {
        import_file(input, output, options, &report);
    } catch (const opx::PointCloudImportError& error) {
        failed_clearly =
            std::string(error.what()).find("temporary staging storage") !=
            std::string::npos;
    } catch (...) {
        unset_env_var("OPX_IMPORT_AVAILABLE_TEMP_BYTES");
        throw;
    }
    unset_env_var("OPX_IMPORT_AVAILABLE_TEMP_BYTES");

    context.expect(failed_clearly,
                   "temp storage guard did not fail with a clear error");
    context.expect(report.available_temp_storage_bytes == 1,
                   "temp storage guard report lost available bytes");
    context.expect(report.estimated_temp_storage_bytes >
                       report.available_temp_storage_bytes,
                   "temp storage guard report lost required bytes");
    context.expect(!std::filesystem::exists(output),
                   "temp storage guard created a partial output");
}

void test_ply_missing_vertex_fails(TestContext& context) {
    const auto input = test_path("bad.ply");
    const auto output = test_path("bad-ply.opx");
    write_text(input,
               "ply\nformat ascii 1.0\nelement face 1\nend_header\n");
    opx::PointCloudImportOptions options = default_options();
    options.format = opx::DetectedPointCloudFormat::PLY;
    bool failed = false;
    try {
        import_file(input, output, options);
    } catch (const opx::PointCloudImportError&) {
        failed = true;
    }
    context.expect(failed, "PLY without vertex element should fail");
}

void test_e57_laz_unsupported(TestContext& context) {
    const auto e57 = test_path("unsupported.e57");
    const auto laz = test_path("unsupported.laz");
    write_text(e57, "ASTM-E57");
    write_text(laz, "LASF");
    context.expect(opx::detect_pointcloud_format(e57) ==
                       opx::DetectedPointCloudFormat::E57,
                   "E57 detection failed");
    context.expect(opx::detect_pointcloud_format(laz) ==
                       opx::DetectedPointCloudFormat::LAZ,
                   "LAZ detection failed");
    context.expect(opx::laz_support_built() ||
                       opx::laz_backend() == opx::LazBackend::None,
                   "LAZ backend status is inconsistent");
    context.expect(!opx::laz_backend_name().empty(),
                   "LAZ backend name should be printable");
    bool e57_failed = false;
    bool laz_failed = false;
    opx::PointCloudImportReport e57_report;
    opx::PointCloudImportOptions e57_options = default_options();
    e57_options.e57_chunk_size = 1234;
    try {
        import_file(e57, test_path("unsupported-e57.opx"),
                    e57_options, &e57_report);
    } catch (const opx::PointCloudImportError& error) {
        if (opx::e57_support_built()) {
            e57_failed = true;
        } else {
            e57_failed =
                std::string(error.what()).find("E57 support is not built") !=
                std::string::npos;
        }
    }
    context.expect(e57_report.detected_format ==
                       opx::DetectedPointCloudFormat::E57,
                   "failed E57 import report lost detected format");
    const std::string e57_json =
        opx::pointcloud_import_report_to_json(e57_report);
    context.expect(e57_json.find("\"detected_format\":\"E57\"") !=
                       std::string::npos,
                   "failed E57 import JSON lost detected format");
    context.expect(e57_json.find("\"max_points_per_tile\":100000") !=
                       std::string::npos,
                   "failed E57 import JSON lost tile point budget");
    context.expect(e57_json.find("\"spatial_grid_cells_per_axis\":") !=
                       std::string::npos,
                   "failed E57 import JSON lost spatial grid diagnostics");
    try {
        import_file(laz, test_path("unsupported-laz.opx"),
                    default_options());
    } catch (const opx::PointCloudImportError& error) {
        if (opx::laz_support_built()) {
            laz_failed = true;
        } else {
            laz_failed =
                std::string(error.what()).find("LAZ support is not built") !=
                std::string::npos;
        }
    }
    context.expect(e57_failed, "E57 unsupported error was not clear");
    context.expect(laz_failed, "LAZ unsupported or invalid error was not clear");
}

void test_progress_callback_and_memory_report(TestContext& context) {
    const auto input = test_path("progress.xyz");
    const auto output = test_path("progress.opx");
    write_xyz_fixture(input);

    opx::PointCloudImportOptions options = default_options();
    options.max_memory_mb = 512;
    options.temp_dir = test_path("opx-progress-temp");
    std::vector<std::string> phases;
    options.progress_callback =
        [&](const opx::PointCloudImportProgress& progress) {
            phases.push_back(
                opx::pointcloud_import_progress_phase_name(progress.phase));
        };

    opx::PointCloudImportReport report;
    expect_count(context, import_file(input, output, options, &report), 3);
    context.expect(!phases.empty(), "progress callback was not invoked");
    context.expect(report.max_memory_mb == 512,
                   "max-memory option was not copied to report");
    context.expect(report.temp_dir == options.temp_dir,
                   "temp-dir option was not copied to report");
    context.expect(report.memory_guard_limit_bytes ==
                       512ULL * 1024ULL * 1024ULL,
                   "explicit memory guard limit was not copied to report");
    context.expect(report.memory_guard_source == "explicit",
                   "explicit memory guard source was not copied to report");
    const std::string json = opx::pointcloud_import_report_to_json(report);
    context.expect(json.find("\"max_memory_mb\":512") != std::string::npos,
                   "import report JSON did not include max_memory_mb");
    context.expect(json.find("\"memory_guard_source\":\"explicit\"") !=
                       std::string::npos,
                   "import report JSON did not include memory guard source");
    context.expect(json.find("\"memory_guard_limit_bytes\":536870912") !=
                       std::string::npos,
                   "import report JSON did not include memory guard limit");
}

void test_converter_failed_report_preserves_diagnostics(TestContext& context) {
    const auto input = test_path("converter-failed.e57");
    const auto output = test_path("converter-failed.opx");
    const auto report_path = test_path("converter-failed.json");
    write_text(input, "ASTM-E57");
    std::filesystem::remove(output);
    std::filesystem::remove(report_path);

    opx::ConverterOptions options;
    options.import_options.format = opx::DetectedPointCloudFormat::E57;
    options.import_options.e57_chunk_size = 1234;
    options.import_options.max_memory_mb = 64;
    options.incremental_report_path = report_path;
    const opx::ConverterJobReport report =
        opx::convert_pointcloud_file(input, output, options);
    context.expect(!report.success, "invalid E57 conversion should fail");
    context.expect(report.detected_format == opx::DetectedPointCloudFormat::E57,
                   "failed converter report lost E57 format");
    context.expect(report.chunk_size == 1234,
                   "failed converter report lost chunk size");
    context.expect(std::filesystem::exists(report_path),
                   "failed conversion did not write diagnostic report");
    std::ifstream json_file(report_path, std::ios::binary);
    const std::string json((std::istreambuf_iterator<char>(json_file)),
                           std::istreambuf_iterator<char>());
    context.expect(json.find("\"detected_format\":\"E57\"") !=
                       std::string::npos,
                   "failed converter JSON lost detected format");
    context.expect(json.find("\"max_memory_mb\":64") != std::string::npos,
                   "failed converter JSON lost max_memory_mb");
    context.expect(json.find("\"memory_guard_source\":\"explicit\"") !=
                       std::string::npos,
                   "failed converter JSON lost memory guard source");
}

void test_converter_chunk_memory_estimate_saturates(TestContext& context) {
    const auto input = test_path("converter-huge-chunk.e57");
    const auto output = test_path("converter-huge-chunk.opx");
    write_text(input, "ASTM-E57");
    std::filesystem::remove(output);

    opx::ConverterOptions options;
    options.import_options.format = opx::DetectedPointCloudFormat::E57;
    options.import_options.e57_chunk_size =
        std::numeric_limits<std::uint64_t>::max();
    const opx::ConverterJobReport report =
        opx::convert_pointcloud_file(input, output, options);

    context.expect(!report.success,
                   "invalid huge-chunk E57 conversion should fail");
    context.expect(report.estimated_chunk_memory_bytes ==
                       std::numeric_limits<std::uint64_t>::max(),
                   "converter chunk memory estimate wrapped uint64");
    context.expect(!std::filesystem::exists(output),
                   "huge-chunk failure unexpectedly committed output");
}

void test_converter_commits_output_atomically(TestContext& context) {
    const auto input = test_path("converter-atomic.xyz");
    const auto output = test_path("converter-atomic.opx");
    std::filesystem::path partial = output;
    partial += ".partial";
    write_xyz_fixture(input);
    write_text(output, "previous output");
    write_text(partial, "stale partial output");

    opx::ConverterOptions options;
    options.validate_output = true;
    const opx::ConverterJobReport report =
        opx::convert_pointcloud_file(input, output, options);
    context.expect(report.success, "atomic converter output should succeed");
    context.expect(report.output_commit_status == "committed",
                   "successful converter output was not committed");
    context.expect(!std::filesystem::exists(partial),
                   "successful converter left a partial output file");
    context.expect(opx::open_dataset(output).count_points(wide_bounds()) == 3,
                   "atomically committed converter output is invalid");
    const std::string json = opx::converter_job_report_to_json(report);
    context.expect(json.find("\"output_commit_status\":\"committed\"") !=
                       std::string::npos,
                   "converter JSON omitted atomic commit status");
}

void test_converter_failure_preserves_existing_output(TestContext& context) {
    const auto input = test_path("converter-atomic-failure.ply");
    const auto output = test_path("converter-atomic-failure.opx");
    std::filesystem::path partial = output;
    partial += ".partial";
    const std::string original = "known-good-existing-output";
    write_text(input,
               "ply\n"
               "format ascii 1.0\n"
               "element vertex 2\n"
               "property float x\n"
               "property float y\n"
               "property float z\n"
               "end_header\n");
    write_text(output, original);
    write_text(partial, "stale partial output");

    const opx::ConverterJobReport report =
        opx::convert_pointcloud_file(input, output, {});
    context.expect(!report.success,
                   "truncated converter input should fail");
    context.expect(report.output_commit_status == "discarded after failure",
                   "failed converter output did not report discard status");
    context.expect(!std::filesystem::exists(partial),
                   "failed converter left a partial output file");
    std::ifstream existing(output, std::ios::binary);
    const std::string contents((std::istreambuf_iterator<char>(existing)),
                               std::istreambuf_iterator<char>());
    context.expect(contents == original,
                   "failed conversion replaced the existing output");
}

void test_converter_rejects_input_output_collision(TestContext& context) {
    const auto input = test_path("converter-path-collision.xyz");
    write_xyz_fixture(input);
    std::ifstream before_stream(input, std::ios::binary);
    const std::string before((std::istreambuf_iterator<char>(before_stream)),
                             std::istreambuf_iterator<char>());

    const opx::ConverterJobReport report =
        opx::convert_pointcloud_file(input, input, {});
    context.expect(!report.success,
                   "converter accepted identical input and output paths");
    context.expect(report.error.find("must be different") !=
                       std::string::npos,
                   "path collision did not produce a clear error");

    std::ifstream after_stream(input, std::ios::binary);
    const std::string after((std::istreambuf_iterator<char>(after_stream)),
                            std::istreambuf_iterator<char>());
    context.expect(after == before,
                   "path collision modified the converter input");
}

void test_converter_rejects_staged_path_collision(TestContext& context) {
    const auto output = test_path("converter-staged-collision.opx");
    std::filesystem::path input = output;
    input += ".partial";
    write_xyz_fixture(input);
    std::ifstream before_stream(input, std::ios::binary);
    const std::string before((std::istreambuf_iterator<char>(before_stream)),
                             std::istreambuf_iterator<char>());

    opx::ConverterOptions options;
    options.import_options.format = opx::DetectedPointCloudFormat::XYZ;
    const opx::ConverterJobReport report =
        opx::convert_pointcloud_file(input, output, options);
    context.expect(!report.success,
                   "converter accepted input at staged output path");
    context.expect(report.error.find("staged output path") !=
                       std::string::npos,
                   "staged path collision did not produce a clear error");

    std::ifstream after_stream(input, std::ios::binary);
    const std::string after((std::istreambuf_iterator<char>(after_stream)),
                            std::istreambuf_iterator<char>());
    context.expect(after == before,
                   "staged path collision deleted or modified the input");
}

void test_converter_cancellation_preserves_existing_output(
    TestContext& context) {
    const auto input = test_path("converter-cancel.xyz");
    const auto output = test_path("converter-cancel.opx");
    std::filesystem::path partial = output;
    partial += ".partial";
    const std::string original = "known-good-output-before-cancel";
    write_xyz_fixture(input);
    write_text(output, original);
    std::filesystem::remove(partial);

    opx::ConverterOptions options;
    options.import_options.cancellation_requested = [] { return true; };
    const opx::ConverterJobReport report =
        opx::convert_pointcloud_file(input, output, options);

    context.expect(!report.success,
                   "cancelled converter operation should not succeed");
    context.expect(report.cancelled,
                   "converter report should identify cancellation");
    context.expect(report.progress_phase == "cancelled",
                   "cancelled converter should expose cancelled phase");
    context.expect(report.output_commit_status ==
                       "discarded after cancellation",
                   "cancelled converter should report partial discard");
    context.expect(!std::filesystem::exists(partial),
                   "cancelled converter left a partial output file");
    std::ifstream existing(output, std::ios::binary);
    const std::string contents((std::istreambuf_iterator<char>(existing)),
                               std::istreambuf_iterator<char>());
    context.expect(contents == original,
                   "cancelled conversion replaced the existing output");
    const std::string json = opx::converter_job_report_to_json(report);
    context.expect(json.find("\"cancelled\":true") != std::string::npos,
                   "converter JSON omitted cancellation status");
}

void test_converter_cancels_during_streaming_parse(TestContext& context) {
    const auto input = test_path("converter-stream-cancel.xyz");
    const auto output = test_path("converter-stream-cancel.opx");
    std::filesystem::path partial = output;
    partial += ".partial";
    const std::string original = "known-good-output-before-stream-cancel";

    {
        std::ofstream stream(input, std::ios::binary | std::ios::trunc);
        if (!stream) {
            throw std::runtime_error("failed to write streaming fixture");
        }
        for (std::uint64_t i = 0; i < 12'000; ++i) {
            stream << i << ' ' << (i % 101) << ' ' << (i % 17) << '\n';
        }
    }
    write_text(output, original);
    std::filesystem::remove(partial);

    std::uint64_t cancellation_polls = 0;
    opx::ConverterOptions options;
    options.import_options.cancellation_requested = [&] {
        ++cancellation_polls;
        return cancellation_polls >= 3;
    };
    const opx::ConverterJobReport report =
        opx::convert_pointcloud_file(input, output, options);

    context.expect(cancellation_polls >= 3,
                   "streaming import did not poll cancellation repeatedly");
    context.expect(!report.success && report.cancelled,
                   "mid-stream cancellation was not reported cleanly");
    context.expect(report.output_commit_status ==
                       "discarded after cancellation",
                   "mid-stream cancellation did not discard staged output");
    context.expect(!std::filesystem::exists(partial),
                   "mid-stream cancellation left a partial output file");
    std::ifstream existing(output, std::ios::binary);
    const std::string contents((std::istreambuf_iterator<char>(existing)),
                               std::istreambuf_iterator<char>());
    context.expect(contents == original,
                   "mid-stream cancellation replaced the existing output");
}

void test_converter_throttles_incremental_report_writes(
    TestContext& context) {
    const auto input = test_path("converter-report-throttle.csv");
    const auto output = test_path("converter-report-throttle.opx");
    const auto report_path = test_path("converter-report-throttle.json");
    write_large_csv_fixture(input, 12'000);
    std::filesystem::remove(output);
    std::filesystem::remove(report_path);

    std::uint64_t callback_count = 0;
    opx::ConverterOptions options;
    options.incremental_report_path = report_path;
    options.import_options.e57_chunk_size = 100;
    options.import_options.max_points_per_tile = 100;
    options.import_options.tiles_per_axis = 2;
    options.import_options.progress_callback =
        [&](const opx::PointCloudImportProgress&) { ++callback_count; };

    const opx::ConverterJobReport report =
        opx::convert_pointcloud_file(input, output, options);
    context.expect(report.success,
                   "incremental report throttle conversion should succeed");
    context.expect(callback_count > 100,
                   "throttle fixture did not generate enough progress updates");
    context.expect(report.progress_update_count == callback_count,
                   "converter did not forward every progress callback");
    context.expect(report.incremental_report_write_count > 0,
                   "converter did not write incremental diagnostics");
    context.expect(report.incremental_report_write_count < callback_count,
                   "incremental report writes were not throttled");
    context.expect(std::filesystem::is_regular_file(report_path),
                   "throttled final report is missing");

    std::ifstream report_input(report_path, std::ios::binary);
    const std::string json((std::istreambuf_iterator<char>(report_input)),
                           std::istreambuf_iterator<char>());
    context.expect(json.find("\"success\":true") != std::string::npos,
                   "throttled report did not preserve final success state");
    context.expect(json.find("\"progress_update_count\":") !=
                       std::string::npos,
                   "throttled report omitted progress update count");
    context.expect(json.find("\"incremental_report_write_count\":") !=
                       std::string::npos,
                   "throttled report omitted report write count");
}

void test_converter_inspect_e57_preserves_format(TestContext& context) {
    const auto input = test_path("inspect-e57.e57");
    write_text(input, "ASTM-E57");

    opx::ConverterOptions options;
    options.import_options.e57_chunk_size = 1234;
    options.import_options.max_memory_mb = 64;
    const opx::ConverterJobReport report =
        opx::inspect_pointcloud_file(input, options);

    context.expect(report.detected_format == opx::DetectedPointCloudFormat::E57,
                   "E57 inspect lost detected format");
    context.expect(report.chunk_size == 1234,
                   "E57 inspect lost chunk size");
    context.expect(report.max_memory_mb == 64,
                   "E57 inspect lost max memory");
    context.expect(report.memory_guard_limit_bytes ==
                       64ULL * 1024ULL * 1024ULL,
                   "E57 inspect lost memory guard limit");
    context.expect(report.memory_guard_source == "explicit",
                   "E57 inspect lost memory guard source");
    if (opx::e57_support_built()) {
        context.expect(!report.success,
                       "invalid E57 inspect should fail when backend exists");
        context.expect(!report.error.empty(),
                       "invalid E57 inspect should preserve error");
    } else {
        context.expect(report.success,
                       "E57 inspect should keep format-only diagnostics when "
                       "backend is not built");
        context.expect(!report.warnings.empty(),
                       "E57 inspect should warn when backend is not built");
    }
    const std::string json = opx::converter_job_report_to_json(report);
    context.expect(json.find("\"detected_format\":\"E57\"") !=
                       std::string::npos,
                   "E57 inspect JSON lost detected format");
    context.expect(json.find("\"chunk_size\":1234") != std::string::npos,
                   "E57 inspect JSON lost chunk size");
    context.expect(json.find("\"max_points_per_tile\":100000") !=
                       std::string::npos,
                   "E57 inspect JSON lost tile point budget");
    context.expect(json.find("\"spatial_grid_cells_per_axis\":") !=
                       std::string::npos,
                   "E57 inspect JSON lost spatial grid diagnostics");
}

void test_converter_reports_tile_payload_diagnostics(TestContext& context) {
    const auto input = test_path("converter-diagnostics.xyz");
    const auto output = test_path("converter-diagnostics.opx");
    write_xyz_fixture(input);
    std::filesystem::remove(output);

    opx::ConverterOptions options;
    opx::apply_converter_preset(options, opx::ConverterPreset::Viewer);
    const opx::ConverterJobReport report =
        opx::convert_pointcloud_file(input, output, options);
    context.expect(report.success, "diagnostic conversion should succeed");
    context.expect(report.output_file_size != 0,
                   "converter report includes output file size");
    context.expect(report.input_file_size != 0,
                   "converter report includes input file size");
    context.expect(report.points_per_second > 0.0,
                   "converter report includes point throughput");
    context.expect(report.import_seconds > 0.0,
                   "converter report includes import phase timing");
    context.expect(report.output_analysis_seconds > 0.0,
                   "converter report includes output analysis timing");
    context.expect(report.output_commit_seconds > 0.0,
                   "converter report includes output commit timing");
    context.expect(report.output_mib_per_second > 0.0,
                   "converter report includes output throughput");
    context.expect(report.input_mib_per_second > 0.0,
                   "converter report includes input throughput");
    if (report.process_peak_resident_memory_bytes != 0) {
        context.expect(report.process_peak_resident_memory_source !=
                           "unavailable",
                       "converter report includes process peak memory source");
    }
    context.expect(report.tile_count != 0,
                   "converter report includes tile count");
    context.expect(report.total_point_tile_payload_bytes != 0,
                   "converter report includes PointTile payload bytes");
    context.expect(report.point_tile_payload_mib_per_second > 0.0,
                   "converter report includes PointTile payload throughput");
    context.expect(report.average_tile_payload_bytes != 0,
                   "converter report includes average tile payload bytes");
    context.expect(!report.compression_status.empty(),
                   "converter report includes compression status");
    context.expect(report.tile_strategy ==
                       "dataset_builder_staged_point_tile_payloads",
                   "converter report includes tile strategy");
    context.expect(report.point_count_status == "matched",
                   "converter report marks full point count match");
    context.expect(report.external_dependency_status == "none",
                   "converter report includes dependency status");
    context.expect(report.streaming_status ==
                       "line-by-line parse with in-memory tile build",
                   "converter report includes streaming status");
    context.expect(report.viewer_ready,
                   "small viewer-preset conversion should be viewer-ready");
    context.expect(report.viewer_largest_startup_payload_bytes != 0,
                   "converter report includes startup block size");
    context.expect(report.viewer_overview_payload_budget_bytes ==
                       128ULL * 1024ULL * 1024ULL,
                   "converter report includes viewer payload budget");
    context.expect(report.viewer_selected_overview_payload_bytes != 0,
                   "converter report includes selected overview payload");
    context.expect(report.viewer_selected_overview_payload_bytes <=
                       report.viewer_overview_payload_budget_bytes,
                   "selected overview respects viewer payload budget");
    context.expect(report.lod_summary_block_count != 0,
                   "viewer-preset report includes LodSummary block count");
    context.expect(report.lod_summary_payload_bytes != 0,
                   "viewer-preset report includes LodSummary payload bytes");
    context.expect(report.largest_lod_summary_payload_bytes != 0,
                   "viewer-preset report includes largest LodSummary payload");
    context.expect(report.lod_summary_status == "compact",
                   "small viewer-preset LodSummary should be compact");
    const std::string json = opx::converter_job_report_to_json(report);
    context.expect(json.find("\"tile_count\":") != std::string::npos,
                   "converter JSON includes tile_count");
    context.expect(json.find("\"points_per_second\":") !=
                       std::string::npos,
                   "converter JSON includes point throughput");
    context.expect(json.find("\"import_seconds\":") != std::string::npos,
                   "converter JSON includes import phase timing");
    context.expect(json.find("\"output_analysis_seconds\":") !=
                       std::string::npos,
                   "converter JSON includes output analysis timing");
    context.expect(json.find("\"validation_seconds\":") !=
                       std::string::npos,
                   "converter JSON includes validation timing");
    context.expect(json.find("\"output_commit_seconds\":") !=
                       std::string::npos,
                   "converter JSON includes output commit timing");
    context.expect(json.find("\"output_mib_per_second\":") !=
                       std::string::npos,
                   "converter JSON includes output throughput");
    context.expect(json.find("\"input_file_size\":") !=
                       std::string::npos,
                   "converter JSON includes input file size");
    context.expect(json.find("\"input_mib_per_second\":") !=
                       std::string::npos,
                   "converter JSON includes input throughput");
    context.expect(json.find("\"process_peak_resident_memory_bytes\":") !=
                       std::string::npos,
                   "converter JSON includes process peak memory bytes");
    context.expect(json.find("\"process_peak_resident_memory_source\":") !=
                       std::string::npos,
                   "converter JSON includes process peak memory source");
    context.expect(json.find("\"point_tile_payload_mib_per_second\":") !=
                       std::string::npos,
                   "converter JSON includes PointTile throughput");
    context.expect(json.find("\"average_tile_payload_bytes\":") !=
                       std::string::npos,
                   "converter JSON includes average tile payload");
    context.expect(json.find("\"tile_strategy\":\"dataset_builder_staged_point_tile_payloads\"") !=
                       std::string::npos,
                   "converter JSON includes tile strategy");
    context.expect(json.find("\"point_count_status\":\"matched\"") !=
                       std::string::npos,
                   "converter JSON includes point count status");
    context.expect(json.find("\"external_dependency_status\":\"none\"") !=
                       std::string::npos,
                   "converter JSON includes dependency status");
    context.expect(json.find("\"streaming_status\":\"line-by-line parse with "
                             "in-memory tile build\"") != std::string::npos,
                   "converter JSON includes streaming status");
    context.expect(json.find("\"skipped_attributes\":") !=
                       std::string::npos,
                   "converter JSON includes skipped attributes");
    context.expect(json.find("\"max_points_per_tile\":100000") !=
                       std::string::npos,
                   "converter JSON includes tile point budget");
    context.expect(json.find("\"point_tile_chunk_count\":") !=
                       std::string::npos,
                   "converter JSON includes PointTile chunk count diagnostic");
    context.expect(json.find("\"viewer_ready\":true") != std::string::npos,
                   "converter JSON includes viewer readiness");
    context.expect(json.find("\"viewer_largest_startup_payload_bytes\":") !=
                       std::string::npos,
                   "converter JSON includes startup block size");
    context.expect(json.find("\"viewer_overview_payload_budget_bytes\":") !=
                       std::string::npos,
                   "converter JSON includes viewer payload budget");
    context.expect(json.find("\"viewer_selected_overview_payload_bytes\":") !=
                       std::string::npos,
                   "converter JSON includes selected overview payload");
    context.expect(json.find("\"lod_summary_block_count\":") !=
                       std::string::npos,
                   "converter JSON includes LodSummary count");
    context.expect(json.find("\"lod_summary_payload_bytes\":") !=
                       std::string::npos,
                   "converter JSON includes LodSummary payload bytes");
    context.expect(json.find("\"lod_summary_status\":\"compact\"") !=
                       std::string::npos,
                   "converter JSON includes LodSummary status");
}

void test_converter_viewer_ready_requires_lod_summary(TestContext& context) {
    const auto input = test_path("converter-no-lod.xyz");
    const auto output = test_path("converter-no-lod.opx");
    write_xyz_fixture(input);
    std::filesystem::remove(output);

    const opx::ConverterJobReport report =
        opx::convert_pointcloud_file(input, output);
    context.expect(report.success, "no-LOD conversion should succeed");
    context.expect(!report.viewer_ready,
                   "converter report should require LodSummary for viewer readiness");
    context.expect(report.lod_summary_block_count == 0,
                   "no-LOD report should have zero LodSummary blocks");
    context.expect(report.lod_summary_status == "none",
                   "no-LOD report should mark LodSummary status as none");
    const bool saw_lod_warning = std::any_of(
        report.warnings.begin(), report.warnings.end(),
        [](const std::string& warning) {
            return warning.find("LodSummary") != std::string::npos;
        });
    context.expect(saw_lod_warning,
                   "converter report should explain missing LodSummary");
    const std::string json = opx::converter_job_report_to_json(report);
    context.expect(json.find("\"viewer_ready\":false") != std::string::npos,
                   "converter JSON should include false viewer readiness");
    context.expect(json.find("LodSummary") != std::string::npos,
                   "converter JSON should include LodSummary warning");
}

void test_non_streaming_memory_guard_fails_early(TestContext& context) {
    const auto input = test_path("huge-memory-guard.ply");
    const auto output = test_path("huge-memory-guard.opx");
    write_text(input,
               "ply\n"
               "format ascii 1.0\n"
               "element vertex 100000000\n"
               "property float x\n"
               "property float y\n"
               "property float z\n"
               "end_header\n");

    opx::PointCloudImportOptions options = default_options();
    options.format = opx::DetectedPointCloudFormat::PLY;
    options.max_memory_mb = 1;
    opx::PointCloudImportReport report;
    bool failed = false;
    try {
        import_file(input, output, options, &report);
    } catch (const opx::PointCloudImportError& error) {
        failed = std::string(error.what()).find("memory estimate") !=
            std::string::npos;
    }
    context.expect(failed, "non-streaming memory guard should fail early");
    context.expect(report.detected_format == opx::DetectedPointCloudFormat::PLY,
                   "memory guard report preserves detected format");
    context.expect(report.declared_point_count == 100000000ULL,
                   "memory guard report preserves declared point count");
    context.expect(report.point_count_status == "declared_only",
                   "memory guard report marks declared-only point count");
    context.expect(report.estimated_import_memory_bytes != 0,
                   "memory guard report includes import memory estimate");
    context.expect(report.memory_guard_limit_bytes == 1024ULL * 1024ULL,
                   "explicit memory guard limit is reported");
    context.expect(report.memory_guard_source == "explicit",
                   "explicit memory guard source is reported");
    const std::string json = opx::pointcloud_import_report_to_json(report);
    context.expect(json.find("\"estimated_import_memory_bytes\":") !=
                       std::string::npos,
                   "memory guard JSON includes import memory estimate");
    context.expect(json.find("\"estimated_temp_storage_bytes\":") !=
                       std::string::npos,
                   "memory guard JSON includes temp storage estimate");
    context.expect(json.find("\"available_temp_storage_bytes\":") !=
                       std::string::npos,
                   "memory guard JSON includes available temp storage");
    context.expect(json.find("\"memory_guard_source\":\"explicit\"") !=
                       std::string::npos,
                   "memory guard JSON includes source");

    opx::ConverterOptions converter_options;
    converter_options.import_options = options;
    const opx::ConverterJobReport job =
        opx::convert_pointcloud_file(input, output, converter_options);
    context.expect(!job.success,
                   "converter should report memory guard failure");
    context.expect(job.estimated_import_memory_bytes != 0,
                   "converter report includes import memory estimate");
    context.expect(job.memory_guard_limit_bytes == 1024ULL * 1024ULL,
                   "converter report includes memory guard limit");
    context.expect(job.memory_guard_source == "explicit",
                   "converter report includes memory guard source");
    context.expect(job.point_count_status == "declared_only",
                   "converter report preserves declared-only status");
    const std::string job_json = opx::converter_job_report_to_json(job);
    context.expect(job_json.find("\"estimated_temp_storage_bytes\":") !=
                       std::string::npos,
                   "converter JSON includes temp storage estimate");
    context.expect(job_json.find("\"available_temp_storage_bytes\":") !=
                       std::string::npos,
                   "converter JSON includes available temp storage");
    context.expect(job.error.find("memory estimate") != std::string::npos,
                   "converter error reports memory estimate");
}

void test_laz_memory_guard_uses_public_header(TestContext& context) {
    const auto input = test_path("huge-memory-guard.laz");
    const auto output = test_path("huge-memory-guard-laz.opx");
    write_minimal_laz_header_fixture(input, 100000000U);

    opx::PointCloudImportOptions options = default_options();
    options.format = opx::DetectedPointCloudFormat::LAZ;
    options.max_memory_mb = 1;
    opx::PointCloudImportReport report;
    bool failed = false;
    try {
        import_file(input, output, options, &report);
    } catch (const opx::PointCloudImportError& error) {
        failed = std::string(error.what()).find("memory estimate") !=
            std::string::npos;
    }
    context.expect(failed, "LAZ memory guard should fail from public header");
    context.expect(report.detected_format == opx::DetectedPointCloudFormat::LAZ,
                   "LAZ memory guard report preserves detected format");
    context.expect(report.declared_point_count == 100000000ULL,
                   "LAZ memory guard reads declared public-header count");
    context.expect(report.point_count_status == "declared_only",
                   "LAZ memory guard report marks declared-only point count");
    context.expect(report.estimated_import_memory_bytes != 0,
                   "LAZ memory guard includes import memory estimate");
    context.expect(report.memory_guard_limit_bytes == 1024ULL * 1024ULL,
                   "LAZ memory guard includes explicit limit");
    context.expect(report.memory_guard_source == "explicit",
                   "LAZ memory guard includes explicit source");
}

void test_failed_import_preserves_preflight_report(TestContext& context) {
    const auto input = test_path("truncated-preflight-report.ply");
    const auto output = test_path("truncated-preflight-report.opx");
    write_text(input,
               "ply\n"
               "format ascii 1.0\n"
               "element vertex 3\n"
               "property float x\n"
               "property float y\n"
               "property float z\n"
               "end_header\n");

    opx::PointCloudImportOptions options = default_options();
    options.format = opx::DetectedPointCloudFormat::PLY;
    opx::PointCloudImportReport report;
    bool failed = false;
    try {
        import_file(input, output, options, &report);
    } catch (const opx::PointCloudImportError& error) {
        failed = std::string(error.what()).find("Truncated ASCII PLY") !=
            std::string::npos;
    }

    context.expect(failed, "truncated PLY import should fail");
    context.expect(report.detected_format == opx::DetectedPointCloudFormat::PLY,
                   "failed import report preserves preflight format");
    context.expect(report.declared_point_count == 3,
                   "failed import report preserves declared point count");
    context.expect(report.point_count_status == "declared_only",
                   "failed import report marks declared-only point count");
    context.expect(report.estimated_import_memory_bytes != 0,
                   "failed import report preserves memory estimate");
}

void test_laz_backend_failure_preserves_preflight_warning(TestContext& context) {
    const auto input = test_path("laz-preflight-warning.laz");
    const auto output = test_path("laz-preflight-warning.opx");
    write_minimal_laz_header_fixture(input, 2U);

    opx::PointCloudImportOptions options = default_options();
    options.format = opx::DetectedPointCloudFormat::LAZ;
    opx::PointCloudImportReport report;
    bool failed = false;
    try {
        import_file(input, output, options, &report);
    } catch (const opx::PointCloudImportError& error) {
        failed = std::string(error.what()).find("LAZ support") !=
            std::string::npos;
    }

    if (!opx::laz_support_built()) {
        context.expect(failed, "LAZ backend-disabled import should fail");
        context.expect(report.estimated_import_memory_bytes != 0,
                       "LAZ backend failure preserves chunk memory estimate");
        context.expect(
            std::none_of(report.warnings.begin(),
                         report.warnings.end(),
                         [](const std::string& warning) {
                             return warning.find("in-memory tile build") !=
                                 std::string::npos;
                         }),
            "LAZ backend failure does not report obsolete in-memory path");
    }
}

void test_auto_memory_guard_fails_before_laz_backend(TestContext& context) {
    const auto input = test_path("auto-memory-guard.laz");
    const auto output = test_path("auto-memory-guard.opx");
    write_minimal_laz_header_fixture(input, 100000000U);

    opx::PointCloudImportOptions options = default_options();
    options.format = opx::DetectedPointCloudFormat::LAZ;
    options.max_memory_mb = 0;
    opx::PointCloudImportReport report;
    bool failed = false;
    set_env_var("OPX_IMPORT_AVAILABLE_MEMORY_MB", "1");
    try {
        import_file(input, output, options, &report);
    } catch (const opx::PointCloudImportError& error) {
        failed = std::string(error.what())
                         .find("automatic available-memory guard") !=
            std::string::npos;
    }
    unset_env_var("OPX_IMPORT_AVAILABLE_MEMORY_MB");

    context.expect(failed,
                   "automatic memory guard should fail before LAZ backend");
    context.expect(report.detected_format == opx::DetectedPointCloudFormat::LAZ,
                   "automatic memory guard report preserves format");
    context.expect(report.declared_point_count == 100000000ULL,
                   "automatic memory guard reads LAZ public-header count");
    context.expect(report.point_count_status == "declared_only",
                   "automatic memory guard report marks declared-only count");
    context.expect(report.estimated_import_memory_bytes != 0,
                   "automatic memory guard includes import memory estimate");
    context.expect(report.memory_guard_limit_bytes != 0,
                   "automatic memory guard includes limit");
    context.expect(report.memory_guard_source == "automatic",
                   "automatic memory guard includes source");
    const std::string json = opx::pointcloud_import_report_to_json(report);
    context.expect(json.find("\"memory_guard_source\":\"automatic\"") !=
                       std::string::npos,
                   "automatic memory guard JSON includes source");
    context.expect(json.find("\"point_count_status\":\"declared_only\"") !=
                       std::string::npos,
                   "automatic memory guard JSON includes point count status");
}

void test_viewer_preset_is_viewer_compatible(TestContext& context) {
    opx::ConverterOptions options;
    opx::apply_converter_preset(options, opx::ConverterPreset::Viewer);
    context.expect(options.import_options.layout_profile ==
                       opx::LayoutProfile::CloudOptimized,
                   "viewer preset should use cloud layout");
    context.expect(options.import_options.tiling_mode ==
                       opx::TilingMode::AdaptiveOctree,
                   "viewer preset should use adaptive octree");
    context.expect(options.import_options.with_lod,
                   "viewer preset should enable LOD");
    context.expect(options.import_options.point_tile_attribute_compression ==
                       opx::CompressionCodec::None,
                   "viewer preset should avoid ZSTD by default");
}

void test_archive_preset_is_preservation_oriented(TestContext& context) {
    opx::ConverterOptions options;
    opx::apply_converter_preset(options, opx::ConverterPreset::Archive);
    context.expect(options.import_options.layout_profile ==
                       opx::LayoutProfile::LocalOptimized,
                   "archive preset should use local layout");
    context.expect(options.import_options.tiling_mode ==
                       opx::TilingMode::FixedGrid,
                   "archive preset should use fixed-grid tiling");
    context.expect(options.import_options.with_integrity,
                   "archive preset should enable integrity");
    context.expect(!options.import_options.with_lod,
                   "archive preset should avoid sampled LOD summaries");
    context.expect(options.import_options.point_tile_attribute_compression ==
                       opx::CompressionCodec::None,
                   "archive preset should remain dependency-free and lossless");
}

void test_exchange_preset_is_portable(TestContext& context) {
    opx::ConverterOptions options;
    opx::apply_converter_preset(options, opx::ConverterPreset::Exchange);
    context.expect(options.import_options.layout_profile ==
                       opx::LayoutProfile::LocalOptimized,
                   "exchange preset should use local layout");
    context.expect(options.import_options.tiling_mode ==
                       opx::TilingMode::FixedGrid,
                   "exchange preset should use fixed-grid tiling");
    context.expect(options.import_options.with_lod,
                   "exchange preset should include LOD summaries");
    context.expect(options.import_options.point_tile_attribute_compression ==
                       opx::CompressionCodec::RleUInt8,
                   "exchange preset should use built-in RLE compression");
}

int generate(int argc, char** argv) {
    if (argc < 4 || argc > 5) {
        std::cerr << "Usage: opx-test-pointcloud-import generate "
                     "<xyz|csv|csv-large|pts|ptx|ply|ply-binary-le|"
                     "ply-binary-be|e57|laz> <output> [point-count]\n";
        return 2;
    }
    const std::string kind(argv[2]);
    const std::filesystem::path path(argv[3]);
    if (kind == "csv-large") {
        if (argc != 5) {
            std::cerr << "csv-large requires a point count.\n";
            return 2;
        }
        write_large_csv_fixture(path, std::stoull(argv[4]));
    } else if (argc != 4) {
        std::cerr << kind << " does not accept a point count.\n";
        return 2;
    } else if (kind == "xyz") {
        write_xyz_fixture(path);
    } else if (kind == "csv") {
        write_csv_fixture(path);
    } else if (kind == "pts") {
        write_pts_fixture(path);
    } else if (kind == "ptx") {
        write_ptx_fixture(path);
    } else if (kind == "ply") {
        write_ply_fixture(path);
    } else if (kind == "ply-binary-le") {
        write_binary_ply_fixture(path, false);
    } else if (kind == "ply-binary-be") {
        write_binary_ply_fixture(path, true);
    } else if (kind == "e57") {
        write_text(path, "ASTM-E57");
    } else if (kind == "laz") {
        write_minimal_laz_header_fixture(path, 100'000'000U);
    } else {
        return 2;
    }
    std::cout << "Generated point cloud fixture: " << path.string() << '\n';
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    try {
        if (argc >= 2 && std::string(argv[1]) == "generate") {
            return generate(argc, argv);
        }

        TestContext context;
        test_xyz_import(context);
        test_csv_header_rgb_intensity(context);
        test_semicolon_csv(context);
        test_auto_header_after_blank_lines(context);
        test_fast_numeric_text_parser(context);
        test_malformed_row_warning(context);
        test_pts_import(context);
        test_ptx_import(context);
        test_ply_import(context);
        test_binary_ply_little_endian_import(context);
        test_binary_ply_big_endian_import(context);
        test_chunked_generic_pointcloud_staging(context);
        test_chunked_generic_spatial_locality(context);
        test_malformed_row_warnings_are_bounded(context);
        test_temp_storage_guard_fails_before_staging(context);
        test_ply_missing_vertex_fails(context);
        test_e57_laz_unsupported(context);
        test_progress_callback_and_memory_report(context);
        test_converter_failed_report_preserves_diagnostics(context);
        test_converter_chunk_memory_estimate_saturates(context);
        test_converter_commits_output_atomically(context);
        test_converter_failure_preserves_existing_output(context);
        test_converter_rejects_input_output_collision(context);
        test_converter_rejects_staged_path_collision(context);
        test_converter_cancellation_preserves_existing_output(context);
        test_converter_cancels_during_streaming_parse(context);
        test_converter_throttles_incremental_report_writes(context);
        test_converter_inspect_e57_preserves_format(context);
        test_converter_reports_tile_payload_diagnostics(context);
        test_converter_viewer_ready_requires_lod_summary(context);
        test_non_streaming_memory_guard_fails_early(context);
        test_laz_memory_guard_uses_public_header(context);
        test_failed_import_preserves_preflight_report(context);
        test_laz_backend_failure_preserves_preflight_warning(context);
        test_auto_memory_guard_fails_before_laz_backend(context);
        test_viewer_preset_is_viewer_compatible(context);
        test_archive_preset_is_preservation_oriented(context);
        test_exchange_preset_is_portable(context);
        return context.failures == 0 ? 0 : 1;
    } catch (const std::exception& error) {
        std::cerr << "opx-test-pointcloud-import: " << error.what() << '\n';
        return 1;
    }
}
