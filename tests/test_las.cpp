#include <opx/opx.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <fstream>
#include <filesystem>
#include <iostream>
#include <sstream>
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

std::string serialize_las(const opx::LasFile& las) {
    std::ostringstream output(std::ios::out | std::ios::binary);
    opx::write_las(output, las);
    return output.str();
}

opx::LasFile deserialize_las(const std::string& bytes) {
    std::istringstream input(bytes, std::ios::in | std::ios::binary);
    return opx::read_las(input, static_cast<std::uint64_t>(bytes.size()));
}

opx::LasFile make_format0_las() {
    opx::LasFile las;
    las.header.system_identifier = "OPX test";
    las.header.generating_software = "test_las";
    las.header.scale_x = 0.01;
    las.header.scale_y = 0.01;
    las.header.scale_z = 0.001;
    las.header.offset_x = 1000.0;
    las.header.offset_y = 2000.0;
    las.header.offset_z = 10.0;
    las.header.point_data_format = opx::LasPointFormat::Format0;

    opx::LasPoint point;
    point.x = 100;
    point.y = 200;
    point.z = 300;
    point.intensity = 42;
    point.return_number = 1;
    point.number_of_returns = 2;
    point.classification = 5;
    point.scan_angle_rank = -3;
    point.user_data = 7;
    point.point_source_id = 9;
    las.points.push_back(point);
    return las;
}

opx::LasFile make_format3_las() {
    opx::LasFile las = make_format0_las();
    las.header.point_data_format = opx::LasPointFormat::Format3;
    las.points.front().gps_time = 12345.5;
    las.points.front().rgb = std::array<std::uint16_t, 3>{100, 200, 300};

    opx::LasPoint second = las.points.front();
    second.x = 400;
    second.y = 500;
    second.z = 600;
    second.intensity = 84;
    second.return_number = 2;
    second.number_of_returns = 2;
    second.classification = 2;
    second.gps_time = 12346.5;
    second.rgb = std::array<std::uint16_t, 3>{400, 500, 600};
    las.points.push_back(second);
    return las;
}

opx::LasFile make_format1_las() {
    opx::LasFile las = make_format0_las();
    las.header.point_data_format = opx::LasPointFormat::Format1;
    las.points.front().gps_time = 501.25;
    return las;
}

opx::LasFile make_format2_las() {
    opx::LasFile las = make_format0_las();
    las.header.point_data_format = opx::LasPointFormat::Format2;
    las.points.front().rgb = std::array<std::uint16_t, 3>{11, 22, 33};
    return las;
}

void append_u16(std::vector<std::uint8_t>& bytes, std::uint16_t value) {
    bytes.push_back(static_cast<std::uint8_t>(value & 0xffU));
    bytes.push_back(static_cast<std::uint8_t>((value >> 8U) & 0xffU));
}

void append_u32(std::vector<std::uint8_t>& bytes, std::uint32_t value) {
    bytes.push_back(static_cast<std::uint8_t>(value & 0xffU));
    bytes.push_back(static_cast<std::uint8_t>((value >> 8U) & 0xffU));
    bytes.push_back(static_cast<std::uint8_t>((value >> 16U) & 0xffU));
    bytes.push_back(static_cast<std::uint8_t>((value >> 24U) & 0xffU));
}

void append_u64(std::vector<std::uint8_t>& bytes, std::uint64_t value) {
    for (std::size_t i = 0; i < 8U; ++i) {
        bytes.push_back(static_cast<std::uint8_t>((value >> (i * 8U)) &
                                                  0xffU));
    }
}

void append_i32(std::vector<std::uint8_t>& bytes, std::int32_t value) {
    append_u32(bytes, std::bit_cast<std::uint32_t>(value));
}

void append_f64(std::vector<std::uint8_t>& bytes, double value) {
    const std::uint64_t raw = std::bit_cast<std::uint64_t>(value);
    for (std::size_t i = 0; i < 8U; ++i) {
        bytes.push_back(static_cast<std::uint8_t>((raw >> (i * 8U)) & 0xffU));
    }
}

void append_fixed_string(std::vector<std::uint8_t>& bytes,
                         const std::string& text,
                         std::size_t byte_count) {
    const std::size_t copy_count = std::min(text.size(), byte_count);
    bytes.insert(bytes.end(), text.begin(),
                 text.begin() + static_cast<std::ptrdiff_t>(copy_count));
    bytes.resize(bytes.size() + (byte_count - copy_count), 0);
}

void append_fixed(std::vector<std::uint8_t>& bytes,
                  const std::string& text,
                  std::size_t byte_count) {
    const std::size_t copy_count = std::min(text.size(), byte_count);
    bytes.insert(bytes.end(), text.begin(),
                 text.begin() + static_cast<std::ptrdiff_t>(copy_count));
    bytes.resize(bytes.size() + (byte_count - copy_count), 0);
}

std::uint16_t fixture_record_length(opx::LasPointFormat format) {
    switch (format) {
    case opx::LasPointFormat::Format0:
        return 20;
    case opx::LasPointFormat::Format1:
        return 28;
    case opx::LasPointFormat::Format2:
        return 26;
    case opx::LasPointFormat::Format3:
        return 34;
    case opx::LasPointFormat::Format6:
    case opx::LasPointFormat::Format7:
    case opx::LasPointFormat::Format8:
    case opx::LasPointFormat::Format9:
    case opx::LasPointFormat::Format10:
        return 30;
    }
    return 20;
}

std::string serialize_las_read_fixture(opx::LasFile las) {
    const std::uint16_t record_length =
        fixture_record_length(las.header.point_data_format);
    const bool las14 =
        las.header.version_minor == opx::kSupportedLas14VersionMinor;
    las.header.header_size = las14 ? opx::kLas14HeaderSize
                                   : opx::kLas12HeaderSize;
    las.header.point_data_offset = las.header.header_size;
    for (const opx::LasVlr& vlr : las.vlrs) {
        las.header.point_data_offset +=
            static_cast<std::uint32_t>(54U + vlr.payload.size());
    }
    las.header.variable_length_record_count =
        static_cast<std::uint32_t>(las.vlrs.size());
    las.header.point_data_record_length = record_length;
    las.header.point_count = static_cast<std::uint32_t>(las.points.size());
    if (las14) {
        las.header.extended_number_of_point_records = las.points.size();
        las.header.number_of_extended_variable_length_records =
            static_cast<std::uint32_t>(las.evlrs.size());
        las.header.start_of_first_extended_variable_length_record =
            las.evlrs.empty()
                ? 0
                : static_cast<std::uint64_t>(las.header.point_data_offset) +
                      static_cast<std::uint64_t>(record_length) *
                          las.points.size();
    }

    std::vector<std::uint8_t> bytes;
    bytes.insert(bytes.end(), {'L', 'A', 'S', 'F'});
    append_u16(bytes, las.header.file_source_id);
    append_u16(bytes, las.header.global_encoding);
    bytes.insert(bytes.end(), las.header.project_id.begin(),
                 las.header.project_id.end());
    bytes.push_back(las.header.version_major);
    bytes.push_back(las.header.version_minor);
    append_fixed_string(bytes, las.header.system_identifier, 32);
    append_fixed_string(bytes, las.header.generating_software, 32);
    append_u16(bytes, las.header.file_creation_day_of_year);
    append_u16(bytes, las.header.file_creation_year);
    append_u16(bytes, las.header.header_size);
    append_u32(bytes, las.header.point_data_offset);
    append_u32(bytes, las.header.variable_length_record_count);
    bytes.push_back(opx::las_point_format_value(las.header.point_data_format));
    append_u16(bytes, las.header.point_data_record_length);
    append_u32(bytes, las.header.point_count);
    for (const std::uint32_t count : las.header.points_by_return) {
        append_u32(bytes, count);
    }
    append_f64(bytes, las.header.scale_x);
    append_f64(bytes, las.header.scale_y);
    append_f64(bytes, las.header.scale_z);
    append_f64(bytes, las.header.offset_x);
    append_f64(bytes, las.header.offset_y);
    append_f64(bytes, las.header.offset_z);
    append_f64(bytes, las.header.max_x);
    append_f64(bytes, las.header.min_x);
    append_f64(bytes, las.header.max_y);
    append_f64(bytes, las.header.min_y);
    append_f64(bytes, las.header.max_z);
    append_f64(bytes, las.header.min_z);
    if (las14) {
        append_u64(bytes, las.header.start_of_waveform_data_packet_record);
        append_u64(bytes,
                   las.header.start_of_first_extended_variable_length_record);
        append_u32(bytes,
                   las.header.number_of_extended_variable_length_records);
        append_u64(bytes, las.header.extended_number_of_point_records);
        for (const std::uint64_t count :
             las.header.extended_number_of_points_by_return) {
            append_u64(bytes, count);
        }
    }

    for (const opx::LasVlr& vlr : las.vlrs) {
        append_u16(bytes, vlr.reserved);
        append_fixed_string(bytes, vlr.user_id, 16);
        append_u16(bytes, vlr.record_id);
        append_u16(bytes, static_cast<std::uint16_t>(vlr.payload.size()));
        append_fixed_string(bytes, vlr.description, 32);
        bytes.insert(bytes.end(), vlr.payload.begin(), vlr.payload.end());
    }

    for (const opx::LasPoint& point : las.points) {
        append_i32(bytes, point.x);
        append_i32(bytes, point.y);
        append_i32(bytes, point.z);
        append_u16(bytes, point.intensity);
        bytes.push_back(static_cast<std::uint8_t>(
            (point.return_number & 0x07U) |
            ((point.number_of_returns & 0x07U) << 3U)));
        bytes.push_back(point.classification);
        bytes.push_back(std::bit_cast<std::uint8_t>(point.scan_angle_rank));
        bytes.push_back(point.user_data);
        append_u16(bytes, point.point_source_id);
        if (point.gps_time) {
            append_f64(bytes, *point.gps_time);
        }
        if (point.rgb) {
            append_u16(bytes, (*point.rgb)[0]);
            append_u16(bytes, (*point.rgb)[1]);
            append_u16(bytes, (*point.rgb)[2]);
        }
        bytes.insert(bytes.end(), point.extra_bytes.begin(),
                     point.extra_bytes.end());
    }

    for (const opx::LasEvlr& evlr : las.evlrs) {
        append_u16(bytes, evlr.reserved);
        append_fixed_string(bytes, evlr.user_id, 16);
        append_u16(bytes, evlr.record_id);
        append_u64(bytes, evlr.payload.size());
        append_fixed_string(bytes, evlr.description, 32);
        bytes.insert(bytes.end(), evlr.payload.begin(), evlr.payload.end());
    }

    return std::string(bytes.begin(), bytes.end());
}

opx::LasVlr make_unknown_vlr() {
    opx::LasVlr vlr;
    vlr.reserved = 43707;
    vlr.user_id = "OPX_TEST";
    vlr.record_id = 42;
    vlr.description = "unknown test VLR";
    vlr.payload = {1, 2, 3, 4, 5};
    return vlr;
}

opx::LasEvlr make_unknown_evlr() {
    opx::LasEvlr evlr;
    evlr.reserved = 43707;
    evlr.user_id = "OPX_EVLR";
    evlr.record_id = 43;
    evlr.description = "unknown test EVLR";
    evlr.payload = {9, 8, 7, 6, 5};
    return evlr;
}

opx::LasVlr make_geokey_directory_vlr(
    const std::vector<opx::LasGeoTiffKeyEntry>& entries) {
    opx::LasVlr vlr;
    vlr.user_id = "LASF_Projection";
    vlr.record_id = 34735;
    vlr.description = "GeoTIFF GeoKeyDirectoryTag";
    append_u16(vlr.payload, 1);
    append_u16(vlr.payload, 1);
    append_u16(vlr.payload, 0);
    append_u16(vlr.payload, static_cast<std::uint16_t>(entries.size()));
    for (const opx::LasGeoTiffKeyEntry& entry : entries) {
        append_u16(vlr.payload, entry.key_id);
        append_u16(vlr.payload, entry.tiff_tag_location);
        append_u16(vlr.payload, entry.count);
        append_u16(vlr.payload, entry.value_offset);
    }
    return vlr;
}

opx::LasVlr make_ascii_vlr(const std::string& text) {
    opx::LasVlr vlr;
    vlr.user_id = "LASF_Projection";
    vlr.record_id = 34737;
    vlr.description = "GeoTIFF GeoAsciiParamsTag";
    vlr.payload.assign(text.begin(), text.end());
    return vlr;
}

opx::LasVlr make_wkt_vlr(const std::string& text) {
    opx::LasVlr vlr;
    vlr.user_id = "LASF_Projection";
    vlr.record_id = 2112;
    vlr.description = "OGC WKT CRS";
    vlr.payload.assign(text.begin(), text.end());
    return vlr;
}

opx::LasEvlr make_wkt_evlr(const std::string& text) {
    opx::LasEvlr evlr;
    evlr.user_id = "LASF_Projection";
    evlr.record_id = 2112;
    evlr.description = "OGC WKT CRS";
    evlr.payload.assign(text.begin(), text.end());
    return evlr;
}

void append_extra_descriptor(std::vector<std::uint8_t>& payload,
                             std::uint8_t data_type_code,
                             const std::string& name,
                             const std::string& description = {}) {
    payload.push_back(0);
    payload.push_back(0);
    payload.push_back(data_type_code);
    payload.push_back(0);
    append_fixed(payload, name, 32);
    payload.resize(payload.size() + 4U, 0);
    for (std::size_t i = 0; i < 15U; ++i) {
        append_f64(payload, 0.0);
    }
    append_fixed(payload, description.empty() ? name : description, 32);
}

opx::LasVlr make_extra_bytes_vlr(
    const std::vector<std::pair<std::uint8_t, std::string>>& descriptors) {
    opx::LasVlr vlr;
    vlr.user_id = "LASF_Spec";
    vlr.record_id = 4;
    vlr.description = "LAS Extra Bytes";
    for (const auto& [data_type, name] : descriptors) {
        append_extra_descriptor(vlr.payload, data_type, name);
    }
    return vlr;
}

std::string sample_wkt_epsg(std::uint32_t epsg) {
    return "PROJCRS[\"WKT test\",BASEGEOGCRS[\"WGS 84\","
           "ID[\"EPSG\",4326]],CS[Cartesian,2],"
           "AXIS[\"easting\",east],AXIS[\"northing\",north],"
           "LENGTHUNIT[\"metre\",1],ID[\"EPSG\"," +
           std::to_string(epsg) + "]]";
}

opx::LasFile make_projected_epsg_las(std::uint16_t epsg) {
    opx::LasFile las = make_format3_las();
    las.vlrs.push_back(make_geokey_directory_vlr({
        opx::LasGeoTiffKeyEntry{1024, 0, 1, 1},
        opx::LasGeoTiffKeyEntry{3072, 0, 1, epsg},
        opx::LasGeoTiffKeyEntry{3073, 34737, 10, 0},
    }));
    las.vlrs.push_back(make_ascii_vlr("EPSG test|"));
    return las;
}

opx::LasFile make_wkt_epsg_las(std::uint32_t epsg) {
    opx::LasFile las = make_format3_las();
    las.vlrs.push_back(make_wkt_vlr(sample_wkt_epsg(epsg)));
    return las;
}

opx::LasFile make_las14_format3_las() {
    opx::LasFile las = make_format3_las();
    las.header.version_minor = opx::kSupportedLas14VersionMinor;
    return las;
}

void write_bytes_file(const std::filesystem::path& path,
                      const std::string& bytes) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

void patch_u32(std::string& bytes, std::size_t offset, std::uint32_t value) {
    bytes[offset] = static_cast<char>(value & 0xffU);
    bytes[offset + 1U] = static_cast<char>((value >> 8U) & 0xffU);
    bytes[offset + 2U] = static_cast<char>((value >> 16U) & 0xffU);
    bytes[offset + 3U] = static_cast<char>((value >> 24U) & 0xffU);
}

void test_las_metadata_read_does_not_load_points(TestContext& context) {
    std::string bytes = serialize_las(make_format0_las());
    bytes.resize(opx::kLas12HeaderSize);
    constexpr std::uint32_t declared_points = 100'000'000U;
    patch_u32(bytes, 107U, declared_points);

    std::istringstream input(bytes, std::ios::in | std::ios::binary);
    const opx::LasFile metadata = opx::read_las_metadata(input, 0);
    context.expect(metadata.header.point_count == declared_points,
                   "LAS metadata read preserves large declared point count");
    context.expect(metadata.points.empty(),
                   "LAS metadata read does not load point records");
}

void test_import_las_memory_guard_fails_before_point_loading(
    TestContext& context) {
    const std::filesystem::path las_path =
        test_path("las-import-memory-guard.las");
    const std::filesystem::path opx_path =
        test_path("las-import-memory-guard.opx");
    std::filesystem::remove(las_path);
    std::filesystem::remove(opx_path);

    std::string bytes = serialize_las(make_format0_las());
    bytes.resize(opx::kLas12HeaderSize);
    constexpr std::uint32_t declared_points = 100'000'000U;
    patch_u32(bytes, 107U, declared_points);
    write_bytes_file(las_path, bytes);

    opx::LasImportOptions options;
    options.max_memory_mb = 1;
    opx::LasImportReport report;
    bool failed = false;
    try {
        (void)opx::import_las_file_to_opx(las_path,
                                          opx_path,
                                          options,
                                          &report);
    } catch (const opx::LasError& error) {
        failed =
            std::string(error.what()).find("memory estimate") !=
            std::string::npos;
    }
    context.expect(failed,
                   "LAS direct import memory guard should fail before "
                   "point loading");
    context.expect(report.input_point_count == declared_points,
                   "LAS guard report preserves declared point count");
    context.expect(report.estimated_import_memory_bytes != 0,
                   "LAS guard report includes memory estimate");
    context.expect(report.memory_guard_limit_bytes == 1024ULL * 1024ULL,
                   "LAS guard report includes explicit limit");
    context.expect(report.memory_guard_source == "explicit",
                   "LAS guard report includes explicit source");
    const std::string json = opx::las_import_report_to_json(report);
    context.expect(json.find("\"estimated_import_memory_bytes\":") !=
                       std::string::npos,
                   "LAS guard JSON includes memory estimate");
    context.expect(json.find("\"memory_guard_source\":\"explicit\"") !=
                       std::string::npos,
                   "LAS guard JSON includes memory guard source");

    std::filesystem::remove(las_path);
    std::filesystem::remove(opx_path);
}

void test_import_las_temp_storage_guard_fails_before_staging(
    TestContext& context) {
    const std::filesystem::path las_path =
        test_path("las-import-temp-storage-guard.las");
    const std::filesystem::path opx_path =
        test_path("las-import-temp-storage-guard.opx");
    const std::filesystem::path temp_path =
        test_path("las-import-temp-storage-guard-temp");
    std::filesystem::remove(las_path);
    std::filesystem::remove(opx_path);
    std::filesystem::remove_all(temp_path);
    std::filesystem::create_directories(temp_path);
    opx::write_las_file(las_path, make_format3_las());

    opx::LasImportOptions options;
    options.chunk_size = 1;
    options.temp_dir = temp_path;
    opx::LasImportReport report;
    bool failed_clearly = false;
    set_env_var("OPX_IMPORT_AVAILABLE_TEMP_BYTES", "1");
    try {
        (void)opx::import_las_file_to_opx(las_path,
                                          opx_path,
                                          options,
                                          &report);
    } catch (const opx::LasError& error) {
        failed_clearly =
            std::string(error.what()).find("temporary staging storage") !=
            std::string::npos;
    } catch (...) {
        unset_env_var("OPX_IMPORT_AVAILABLE_TEMP_BYTES");
        throw;
    }
    unset_env_var("OPX_IMPORT_AVAILABLE_TEMP_BYTES");

    context.expect(failed_clearly,
                   "LAS temp storage guard did not fail clearly");
    context.expect(report.available_temp_storage_bytes == 1,
                   "LAS temp storage report lost available bytes");
    context.expect(report.estimated_temp_storage_bytes >
                       report.available_temp_storage_bytes,
                   "LAS temp storage report lost required bytes");
    context.expect(!std::filesystem::exists(opx_path),
                   "LAS temp storage guard created a partial output");
    context.expect(std::filesystem::is_empty(temp_path),
                   "LAS temp storage guard left staged payloads");
    const std::string json = opx::las_import_report_to_json(report);
    context.expect(json.find("\"available_temp_storage_bytes\":1") !=
                       std::string::npos,
                   "LAS temp storage JSON lost available bytes");

    std::filesystem::remove(las_path);
    std::filesystem::remove(opx_path);
    std::filesystem::remove_all(temp_path);
}

void test_las_metadata_read_preserves_crs_vlrs(TestContext& context) {
    const std::string bytes = serialize_las(make_projected_epsg_las(32633));
    std::istringstream input(bytes, std::ios::in | std::ios::binary);
    const opx::LasFile metadata =
        opx::read_las_metadata(input,
                               static_cast<std::uint64_t>(bytes.size()));
    const opx::LasCrsMetadata crs = opx::extract_las_crs_metadata(metadata);
    context.expect(metadata.points.empty(),
                   "LAS metadata CRS read does not load point records");
    context.expect(crs.epsg_code && *crs.epsg_code == 32633U,
                   "LAS metadata read preserves GeoTIFF EPSG CRS");
}

void test_las_metadata_read_preserves_wkt_evlr(TestContext& context) {
    opx::LasFile las = make_las14_format3_las();
    las.evlrs.push_back(make_wkt_evlr(sample_wkt_epsg(32632)));
    const std::string bytes = serialize_las(las);
    std::istringstream input(bytes, std::ios::in | std::ios::binary);
    const opx::LasFile metadata =
        opx::read_las_metadata(input,
                               static_cast<std::uint64_t>(bytes.size()));
    const opx::LasCrsMetadata crs = opx::extract_las_crs_metadata(metadata);
    context.expect(metadata.points.empty(),
                   "LAS metadata WKT EVLR read does not load point records");
    context.expect(crs.has_wkt, "LAS metadata read finds WKT EVLR");
    context.expect(crs.epsg_code && *crs.epsg_code == 32632U,
                   "LAS metadata read preserves WKT EVLR EPSG CRS");
}

opx::LasFile roundtrip_las_through_opx(const opx::LasFile& input,
                                       const std::string& name,
                                       opx::LasExportOptions export_options =
                                           opx::LasExportOptions{}) {
    const std::filesystem::path las_input = test_path(name + "-input.las");
    const std::filesystem::path opx_path = test_path(name + ".opx");
    const std::filesystem::path las_output = test_path(name + "-output.las");
    std::filesystem::remove(las_input);
    std::filesystem::remove(opx_path);
    std::filesystem::remove(las_output);

    if (input.header.point_data_format == opx::LasPointFormat::Format0 ||
        input.header.point_data_format == opx::LasPointFormat::Format3) {
        opx::write_las_file(las_input, input);
    } else {
        write_bytes_file(las_input, serialize_las_read_fixture(input));
    }
    (void)opx::import_las_file_to_opx(las_input, opx_path);
    opx::export_opx_file_to_las(opx_path, las_output, export_options);
    opx::LasFile output = opx::read_las_file(las_output);

    std::filesystem::remove(las_input);
    std::filesystem::remove(opx_path);
    std::filesystem::remove(las_output);
    return output;
}

void test_las_header_roundtrip(TestContext& context) {
    opx::LasFile las;
    las.header.system_identifier = "header-test";
    las.header.generating_software = "opx-test";
    las.header.scale_x = 0.25;
    las.header.scale_y = 0.5;
    las.header.scale_z = 0.125;

    const opx::LasFile decoded = deserialize_las(serialize_las(las));
    context.expect(decoded.header.version_major == 1,
                   "LAS header roundtrip preserves version major");
    context.expect(decoded.header.version_minor == 2,
                   "LAS header roundtrip preserves version minor");
    context.expect(decoded.header.header_size == opx::kLas12HeaderSize,
                   "LAS header roundtrip writes LAS 1.2 header size");
    context.expect(decoded.header.system_identifier == "header-test",
                   "LAS header roundtrip preserves system identifier");
    context.expect(decoded.header.point_count == 0,
                   "LAS header roundtrip preserves zero point count");
}

void test_format0_read(TestContext& context) {
    const opx::LasFile decoded = deserialize_las(serialize_las(make_format0_las()));
    context.expect(decoded.header.point_data_format ==
                       opx::LasPointFormat::Format0,
                   "LAS format 0 read preserves point format");
    context.expect(decoded.points.size() == 1,
                   "LAS format 0 read preserves point count");
    context.expect(decoded.points.front().classification == 5,
                   "LAS format 0 read preserves classification");
    context.expect(decoded.points.front().scan_angle_rank == -3,
                   "LAS format 0 read preserves scan angle rank");
}

void test_format3_read_write(TestContext& context) {
    const opx::LasFile decoded = deserialize_las(serialize_las(make_format3_las()));
    context.expect(decoded.header.point_data_format ==
                       opx::LasPointFormat::Format3,
                   "LAS format 3 roundtrip preserves point format");
    context.expect(decoded.points.size() == 2,
                   "LAS format 3 roundtrip preserves point count");
    context.expect(decoded.points[0].gps_time &&
                       *decoded.points[0].gps_time == 12345.5,
                   "LAS format 3 roundtrip preserves GPS time");
    context.expect(decoded.points[1].rgb &&
                       (*decoded.points[1].rgb)[2] == 600,
                   "LAS format 3 roundtrip preserves RGB");
}

void test_format0_opx_las_roundtrip(TestContext& context) {
    const opx::LasFile input = make_format0_las();
    const opx::LasFile output =
        roundtrip_las_through_opx(input, "opx-rt-format0");
    context.expect(!output.points.empty() && output.points.front().x == 100,
                   "format 0 OPX roundtrip preserves X");
    context.expect(output.points.front().intensity == 42,
                   "format 0 OPX roundtrip preserves intensity");
    context.expect(output.points.front().classification == 5,
                   "format 0 OPX roundtrip preserves classification");
    context.expect(output.points.front().return_number == 1,
                   "format 0 OPX roundtrip preserves return number");
    context.expect(output.points.front().number_of_returns == 2,
                   "format 0 OPX roundtrip preserves number of returns");
    context.expect(output.points.front().point_source_id == 9,
                   "format 0 OPX roundtrip preserves source ID");
}

void test_format1_opx_las_roundtrip(TestContext& context) {
    const opx::LasFile input = make_format1_las();
    const opx::LasFile output =
        roundtrip_las_through_opx(input, "opx-rt-format1");
    context.expect(output.header.point_data_format ==
                       opx::LasPointFormat::Format3,
                   "format 1 OPX export uses format 3 for GPS time");
    context.expect(!output.points.empty() && output.points.front().gps_time &&
                       *output.points.front().gps_time == 501.25,
                   "format 1 OPX roundtrip preserves GPS time");
}

void test_format2_opx_las_roundtrip(TestContext& context) {
    const opx::LasFile input = make_format2_las();
    const opx::LasFile output =
        roundtrip_las_through_opx(input, "opx-rt-format2");
    context.expect(output.header.point_data_format ==
                       opx::LasPointFormat::Format3,
                   "format 2 OPX export uses format 3 for RGB");
    context.expect(!output.points.empty() && output.points.front().rgb &&
                       (*output.points.front().rgb)[2] == 33,
                   "format 2 OPX roundtrip preserves RGB");
}

void test_format3_opx_las_strict_roundtrip(TestContext& context) {
    const opx::LasFile input = make_format3_las();
    const opx::LasFile output =
        roundtrip_las_through_opx(input, "opx-rt-format3");
    context.expect(output.header.point_data_format ==
                       opx::LasPointFormat::Format3,
                   "format 3 OPX roundtrip keeps format 3");
    context.expect(output.points.size() == input.points.size(),
                   "format 3 OPX roundtrip preserves point count");
    context.expect(output.points[1].gps_time &&
                       *output.points[1].gps_time == 12346.5,
                   "format 3 OPX roundtrip preserves GPS time");
    context.expect(output.points[1].rgb &&
                       (*output.points[1].rgb)[0] == 400,
                   "format 3 OPX roundtrip preserves RGB");
}

void test_export_las14_header_requested(TestContext& context) {
    opx::LasExportOptions options;
    options.version_minor = opx::kSupportedLas14VersionMinor;
    const opx::LasFile output =
        roundtrip_las_through_opx(make_format3_las(),
                                  "opx-rt-las14",
                                  options);
    context.expect(output.header.version_minor ==
                       opx::kSupportedLas14VersionMinor,
                   "LAS export writes 1.4 header when requested");
    context.expect(output.header.header_size == opx::kLas14HeaderSize,
                   "LAS export writes LAS 1.4 header size when requested");
    context.expect(output.header.extended_number_of_point_records ==
                       output.points.size(),
                   "LAS export writes LAS 1.4 extended point count");
}

void test_export_las14_wkt_evlr_requested(TestContext& context) {
    opx::LasExportOptions options;
    options.version_minor = opx::kSupportedLas14VersionMinor;
    const opx::LasFile output =
        roundtrip_las_through_opx(make_wkt_epsg_las(32633),
                                  "opx-rt-las14-wkt",
                                  options);
    const opx::LasWktMetadata metadata =
        opx::parse_las_wkt_metadata(output.vlrs, output.evlrs);
    context.expect(output.header.version_minor ==
                       opx::kSupportedLas14VersionMinor,
                   "LAS WKT export can target LAS 1.4");
    context.expect(output.evlrs.size() == 1,
                   "LAS 1.4 WKT export writes WKT as an EVLR");
    context.expect(metadata.valid,
                   "LAS 1.4 WKT EVLR export preserves valid WKT metadata");
}

void test_unknown_vlr_roundtrip(TestContext& context) {
    opx::LasFile las = make_format0_las();
    las.vlrs.push_back(make_unknown_vlr());

    const opx::LasFile decoded = deserialize_las(serialize_las(las));
    context.expect(decoded.vlrs.size() == 1,
                   "LAS unknown VLR roundtrip preserves VLR count");
    context.expect(decoded.vlrs.front().user_id == "OPX_TEST",
                   "LAS unknown VLR roundtrip preserves user ID");
    context.expect(decoded.vlrs.front().record_id == 42,
                   "LAS unknown VLR roundtrip preserves record ID");
    context.expect(decoded.vlrs.front().payload == las.vlrs.front().payload,
                   "LAS unknown VLR roundtrip preserves payload bytes");
}

void test_las14_header_read(TestContext& context) {
    const opx::LasFile decoded =
        deserialize_las(serialize_las_read_fixture(make_las14_format3_las()));
    context.expect(decoded.header.version_minor ==
                       opx::kSupportedLas14VersionMinor,
                   "LAS 1.4 header read preserves minor version");
    context.expect(decoded.header.header_size == opx::kLas14HeaderSize,
                   "LAS 1.4 header read preserves fixed header size");
    context.expect(decoded.header.extended_number_of_point_records == 2,
                   "LAS 1.4 header read parses extended point count");
}

void test_las14_unknown_evlr_read(TestContext& context) {
    opx::LasFile las = make_las14_format3_las();
    las.evlrs.push_back(make_unknown_evlr());

    const opx::LasFile decoded =
        deserialize_las(serialize_las(las));
    context.expect(decoded.evlrs.size() == 1,
                   "LAS 1.4 unknown EVLR read preserves count");
    context.expect(decoded.evlrs.front().user_id == "OPX_EVLR",
                   "LAS 1.4 unknown EVLR read preserves user ID");
    context.expect(decoded.evlrs.front().payload == las.evlrs.front().payload,
                   "LAS 1.4 unknown EVLR read preserves payload");
}

void test_truncated_evlr_failure(TestContext& context) {
    opx::LasFile las = make_las14_format3_las();
    las.evlrs.push_back(make_unknown_evlr());
    std::string bytes = serialize_las_read_fixture(las);
    bytes.pop_back();

    bool threw = false;
    try {
        (void)deserialize_las(bytes);
    } catch (const std::exception&) {
        threw = true;
    }
    context.expect(threw, "truncated LAS EVLR payload fails to read");
}

void test_las14_point_format6_unsupported(TestContext& context) {
    std::string bytes = serialize_las_read_fixture(make_las14_format3_las());
    bytes[104] = static_cast<char>(6);

    bool threw = false;
    try {
        (void)deserialize_las(bytes);
    } catch (const std::exception& error) {
        threw = std::string(error.what()).find("6-10") != std::string::npos;
    }
    context.expect(threw,
                   "LAS 1.4 point format 6 fails with a clear unsupported "
                   "message");
}

void test_las14_legacy_format3_import(TestContext& context) {
    const std::filesystem::path las_path =
        test_path("opx-las14-legacy.las");
    const std::filesystem::path opx_path =
        test_path("opx-las14-legacy.opx");
    std::filesystem::remove(las_path);
    std::filesystem::remove(opx_path);
    write_bytes_file(las_path, serialize_las_read_fixture(make_las14_format3_las()));

    (void)opx::import_las_file_to_opx(las_path, opx_path);
    const opx::Dataset dataset = opx::open_dataset(opx_path);
    context.expect(dataset.metadata() &&
                       dataset.metadata()->get_string("las.version") == "1.4",
                   "LAS 1.4 legacy format import stores version metadata");
    context.expect(dataset.metadata() &&
                       dataset.metadata()->get_uint64(
                           "las.extended_point_count") == 2,
                   "LAS 1.4 legacy format import stores extended count");

    std::filesystem::remove(las_path);
    std::filesystem::remove(opx_path);
}

void test_projected_geotiff_key_parse(TestContext& context) {
    const opx::LasFile las = make_projected_epsg_las(32633);
    const opx::LasCrsMetadata metadata = opx::extract_las_crs_metadata(las);
    context.expect(metadata.has_geotiff,
                   "GeoTIFF parser detects GeoTIFF VLRs");
    context.expect(metadata.projected_epsg_code &&
                       *metadata.projected_epsg_code == 32633,
                   "GeoTIFF parser extracts ProjectedCSTypeGeoKey");
    context.expect(metadata.epsg_code && *metadata.epsg_code == 32633,
                   "GeoTIFF parser maps projected CRS to primary EPSG");
    context.expect(metadata.citation == "EPSG test",
                   "GeoTIFF parser extracts projected citation");
}

void test_geographic_geotiff_key_parse(TestContext& context) {
    opx::LasFile las = make_format0_las();
    las.vlrs.push_back(make_geokey_directory_vlr({
        opx::LasGeoTiffKeyEntry{1024, 0, 1, 2},
        opx::LasGeoTiffKeyEntry{2048, 0, 1, 4326},
    }));

    const opx::LasCrsMetadata metadata = opx::extract_las_crs_metadata(las);
    context.expect(metadata.geographic_epsg_code &&
                       *metadata.geographic_epsg_code == 4326,
                   "GeoTIFF parser extracts GeographicTypeGeoKey");
    context.expect(metadata.epsg_code && *metadata.epsg_code == 4326,
                   "GeoTIFF parser maps geographic CRS to primary EPSG");
}

void test_vertical_geotiff_key_parse(TestContext& context) {
    opx::LasFile las = make_format0_las();
    las.vlrs.push_back(make_geokey_directory_vlr({
        opx::LasGeoTiffKeyEntry{4096, 0, 1, 5703},
    }));

    const opx::LasCrsMetadata metadata = opx::extract_las_crs_metadata(las);
    context.expect(metadata.vertical_epsg_code &&
                       *metadata.vertical_epsg_code == 5703,
                   "GeoTIFF parser extracts VerticalCSTypeGeoKey");
}

void test_wkt_vlr_read(TestContext& context) {
    const opx::LasFile las = make_wkt_epsg_las(32633);
    const opx::LasFile decoded = deserialize_las(serialize_las(las));
    const opx::LasWktMetadata metadata =
        opx::parse_las_wkt_metadata(decoded.vlrs);
    context.expect(metadata.present, "WKT parser detects WKT VLR");
    context.expect(metadata.valid, "WKT parser accepts UTF-8 WKT payload");
    context.expect(metadata.wkt.find("PROJCRS") != std::string::npos,
                   "WKT parser stores raw WKT text");
}

void test_wkt_epsg_detection(TestContext& context) {
    const opx::LasCrsMetadata metadata =
        opx::extract_las_crs_metadata(make_wkt_epsg_las(32633));
    context.expect(metadata.has_wkt, "CRS metadata detects WKT presence");
    context.expect(metadata.wkt_metadata.epsg_code &&
                       *metadata.wkt_metadata.epsg_code == 32633,
                   "WKT parser detects EPSG authority code");
    context.expect(metadata.epsg_code && *metadata.epsg_code == 32633,
                   "WKT EPSG becomes primary CRS EPSG");
}

void test_wkt_evlr_import_to_opx_crs(TestContext& context) {
    const std::filesystem::path las_path = test_path("opx-las-wkt-evlr.las");
    const std::filesystem::path opx_path = test_path("opx-las-wkt-evlr.opx");
    std::filesystem::remove(las_path);
    std::filesystem::remove(opx_path);
    opx::LasFile las = make_las14_format3_las();
    las.evlrs.push_back(make_wkt_evlr(sample_wkt_epsg(32633)));
    write_bytes_file(las_path, serialize_las_read_fixture(las));

    (void)opx::import_las_file_to_opx(las_path, opx_path);
    const opx::Dataset dataset = opx::open_dataset(opx_path);
    context.expect(dataset.crs() &&
                       dataset.crs()->wkt2.find("PROJCRS") !=
                           std::string::npos,
                   "LAS WKT EVLR import maps text to OPX CRS WKT2");
    context.expect(dataset.crs() && dataset.crs()->epsg_code == 32633,
                   "LAS WKT EVLR import detects EPSG authority");
    context.expect(dataset.metadata() &&
                       dataset.metadata()->get_uint64("las.evlr_count") == 1,
                   "LAS WKT EVLR import stores EVLR summary metadata");

    std::filesystem::remove(las_path);
    std::filesystem::remove(opx_path);
}

void test_extra_bytes_uint8_parse(TestContext& context) {
    opx::LasFile las = make_format0_las();
    las.vlrs.push_back(make_extra_bytes_vlr({{1, "quality"}}));
    const opx::LasExtraBytesMetadata metadata =
        opx::parse_las_extra_bytes_metadata(las.vlrs);
    context.expect(metadata.present, "Extra Bytes parser detects VLR");
    context.expect(metadata.valid, "Extra Bytes parser accepts descriptor");
    context.expect(metadata.descriptors.size() == 1,
                   "Extra Bytes parser reports descriptor count");
    context.expect(metadata.descriptors.front().type ==
                       opx::LasExtraBytesType::UInt8,
                   "Extra Bytes parser maps uint8 type");
    context.expect(metadata.descriptors.front().byte_size == 1,
                   "Extra Bytes parser computes uint8 byte size");
}

void test_extra_bytes_float32_parse(TestContext& context) {
    opx::LasFile las = make_format0_las();
    las.vlrs.push_back(make_extra_bytes_vlr({{9, "temperature"}}));
    const opx::LasExtraBytesMetadata metadata =
        opx::parse_las_extra_bytes_metadata(las.vlrs);
    context.expect(metadata.descriptors.front().type ==
                       opx::LasExtraBytesType::Float32,
                   "Extra Bytes parser maps float32 type");
    context.expect(metadata.descriptors.front().byte_size == 4,
                   "Extra Bytes parser computes float32 byte size");
}

void test_extra_bytes_three_component_parse(TestContext& context) {
    opx::LasFile las = make_format0_las();
    las.vlrs.push_back(make_extra_bytes_vlr({{23, "normal"}}));
    const opx::LasExtraBytesMetadata metadata =
        opx::parse_las_extra_bytes_metadata(las.vlrs);
    context.expect(metadata.descriptors.front().type ==
                       opx::LasExtraBytesType::UInt16,
                   "Extra Bytes parser maps 3-component uint16 type");
    context.expect(metadata.descriptors.front().component_count == 3,
                   "Extra Bytes parser reports component count");
    context.expect(metadata.descriptors.front().byte_size == 6,
                   "Extra Bytes parser computes array byte size");
}

void test_extra_bytes_duplicate_names_sanitized(TestContext& context) {
    opx::LasFile las = make_format0_las();
    las.vlrs.push_back(make_extra_bytes_vlr({{1, ""}, {1, "quality"},
                                             {1, "quality"}}));
    const opx::LasExtraBytesMetadata metadata =
        opx::parse_las_extra_bytes_metadata(las.vlrs);
    context.expect(metadata.descriptors[0].name == "extra_0",
                   "Extra Bytes parser sanitizes empty names");
    context.expect(metadata.descriptors[1].name == "quality",
                   "Extra Bytes parser keeps first unique name");
    context.expect(metadata.descriptors[2].name == "quality_1",
                   "Extra Bytes parser sanitizes duplicate names");
}

void test_import_las_to_opx_validates(TestContext& context) {
    const std::filesystem::path las_path = test_path("opx-las-import.las");
    const std::filesystem::path opx_path = test_path("opx-las-import.opx");
    std::filesystem::remove(las_path);
    std::filesystem::remove(opx_path);
    opx::write_las_file(las_path, make_format3_las());

    const opx::DatasetBuildResult result =
        opx::import_las_file_to_opx(las_path, opx_path);
    const opx::Dataset dataset = opx::open_dataset(opx_path);
    const opx::Box3i bounds{{0, 0, 0}, {1000, 1000, 1000}};
    context.expect(result.point_count == 2,
                   "LAS import reports imported point count");
    context.expect(dataset.count_points(bounds) == 2,
                   "LAS import writes valid queryable OPX dataset");
    context.expect(dataset.metadata() &&
                       dataset.metadata()->get_string("generator.name") ==
                           "opx-import-las",
                   "LAS import stores generator metadata");
    context.expect(dataset.metadata() &&
                       dataset.metadata()->get_string(
                           "las.system_identifier") == "OPX test",
                   "LAS import stores header system identifier metadata");
    context.expect(dataset.metadata() &&
                       dataset.metadata()->get_uint64(
                           "las.point_data_record_length") == 34,
                   "LAS import stores point record length metadata");
    context.expect(dataset.metadata() &&
                       dataset.metadata()->get_float64("las.bounds.max_x") >
                           dataset.metadata()->get_float64(
                               "las.bounds.min_x"),
                   "LAS import stores header bounds metadata");

    std::filesystem::remove(las_path);
    std::filesystem::remove(opx_path);
}

void test_import_las_epsg_to_opx_crs(TestContext& context) {
    const std::filesystem::path las_path = test_path("opx-las-epsg.las");
    const std::filesystem::path opx_path = test_path("opx-las-epsg.opx");
    std::filesystem::remove(las_path);
    std::filesystem::remove(opx_path);
    opx::write_las_file(las_path, make_projected_epsg_las(32633));

    (void)opx::import_las_file_to_opx(las_path, opx_path);
    const opx::Dataset dataset = opx::open_dataset(opx_path);
    context.expect(dataset.crs() && dataset.crs()->epsg_code == 32633,
                   "LAS import maps ProjectedCSTypeGeoKey to OPX CRS EPSG");
    context.expect(dataset.metadata() &&
                       dataset.metadata()->get_uint64(
                           "las.geotiff.projected_epsg") == 32633,
                   "LAS import stores GeoTIFF EPSG metadata");

    std::filesystem::remove(las_path);
    std::filesystem::remove(opx_path);
}

void test_import_extra_bytes_to_opx(TestContext& context) {
    const std::filesystem::path las_path = test_path("opx-las-extra.las");
    const std::filesystem::path opx_path = test_path("opx-las-extra.opx");
    std::filesystem::remove(las_path);
    std::filesystem::remove(opx_path);
    opx::LasFile las = make_format0_las();
    las.vlrs.push_back(make_extra_bytes_vlr({{1, "quality"}}));
    las.points.front().extra_bytes = {7};
    opx::write_las_file(las_path, las);

    (void)opx::import_las_file_to_opx(las_path, opx_path);
    const opx::Dataset dataset = opx::open_dataset(opx_path);
    const std::vector<opx::BlockDescriptor> blocks =
        dataset.point_tile_blocks();
    std::array<std::uint8_t, 16> uuid{};
    std::copy(blocks.front().uuid, blocks.front().uuid + uuid.size(),
              uuid.begin());
    const opx::PointTile tile =
        dataset.read_point_tile_by_uuid(uuid);
    const opx::AttributeDescriptor* descriptor = tile.schema.find("quality");
    context.expect(descriptor != nullptr,
                   "LAS import maps Extra Bytes descriptor to OPX attribute");
    const auto stream = std::find_if(
        tile.attribute_streams.begin(),
        tile.attribute_streams.end(),
        [](const opx::AttributeValueStream& candidate) {
            return candidate.attribute_name == "quality" &&
                   candidate.component_index == 0;
        });
    context.expect(stream != tile.attribute_streams.end() &&
                       !stream->unsigned_values.empty() &&
                       stream->unsigned_values.front() == 7,
                   "LAS import maps Extra Bytes values to OPX stream");
    context.expect(dataset.metadata() &&
                       dataset.metadata()->get_uint64(
                           "las.extra_bytes.imported_count") == 1,
                   "LAS import records imported Extra Bytes count");

    std::filesystem::remove(las_path);
    std::filesystem::remove(opx_path);
}

void test_import_extra_bytes_without_descriptor_skips(TestContext& context) {
    const std::filesystem::path las_path =
        test_path("opx-las-extra-no-vlr.las");
    const std::filesystem::path opx_path =
        test_path("opx-las-extra-no-vlr.opx");
    std::filesystem::remove(las_path);
    std::filesystem::remove(opx_path);
    opx::LasFile las = make_format0_las();
    las.points.front().extra_bytes = {1, 2};
    opx::write_las_file(las_path, las);

    (void)opx::import_las_file_to_opx(las_path, opx_path);
    const opx::Dataset dataset = opx::open_dataset(opx_path);
    context.expect(dataset.metadata() &&
                       dataset.metadata()->has("las.extra_bytes.warning"),
                   "LAS import records warning for undescribed extra bytes");

    std::filesystem::remove(las_path);
    std::filesystem::remove(opx_path);
}

void test_truncated_extra_bytes_failure(TestContext& context) {
    std::string bytes;
    {
        opx::LasFile las = make_format0_las();
        las.vlrs.push_back(make_extra_bytes_vlr({{1, "quality"}}));
        las.points.front().extra_bytes = {7};
        bytes = serialize_las(las);
    }
    bytes.pop_back();

    bool threw = false;
    try {
        (void)deserialize_las(bytes);
    } catch (const std::exception&) {
        threw = true;
    }
    context.expect(threw, "truncated LAS Extra Bytes point data fails");
}

void test_extra_bytes_opx_las_roundtrip(TestContext& context) {
    opx::LasFile input = make_format0_las();
    input.vlrs.push_back(make_extra_bytes_vlr({{1, "quality"}}));
    input.points.front().extra_bytes = {7};
    opx::LasExportOptions options;
    options.write_extra_bytes = true;
    const opx::LasFile output =
        roundtrip_las_through_opx(input, "opx-rt-extra", options);
    const opx::LasExtraBytesMetadata metadata =
        opx::parse_las_extra_bytes_metadata(output.vlrs);
    context.expect(metadata.present,
                   "Extra Bytes OPX roundtrip writes descriptor VLR");
    context.expect(!output.points.empty() &&
                       output.points.front().extra_bytes ==
                           std::vector<std::uint8_t>{7},
                   "Extra Bytes OPX roundtrip preserves supported payload");
}

void test_import_wkt_to_opx_crs(TestContext& context) {
    const std::filesystem::path las_path = test_path("opx-las-wkt.las");
    const std::filesystem::path opx_path = test_path("opx-las-wkt.opx");
    std::filesystem::remove(las_path);
    std::filesystem::remove(opx_path);
    opx::write_las_file(las_path, make_wkt_epsg_las(32633));

    (void)opx::import_las_file_to_opx(las_path, opx_path);
    const opx::Dataset dataset = opx::open_dataset(opx_path);
    context.expect(dataset.crs() && !dataset.crs()->wkt2.empty(),
                   "LAS import maps WKT VLR text to OPX CRS WKT2");
    context.expect(dataset.crs() && dataset.crs()->epsg_code == 32633,
                   "LAS import maps WKT EPSG authority to OPX CRS EPSG");
    context.expect(dataset.metadata() &&
                       dataset.metadata()->get_uint64("las.wkt.epsg") ==
                           32633,
                   "LAS import stores WKT EPSG metadata");

    std::filesystem::remove(las_path);
    std::filesystem::remove(opx_path);
}

void test_wkt_vlr_opx_las_roundtrip(TestContext& context) {
    const opx::LasFile output =
        roundtrip_las_through_opx(make_wkt_epsg_las(32633),
                                  "opx-rt-wkt");
    const opx::LasWktMetadata metadata =
        opx::parse_las_wkt_metadata(output.vlrs);
    context.expect(metadata.valid,
                   "WKT OPX roundtrip preserves WKT VLR");
    context.expect(metadata.wkt.find("PROJCRS") != std::string::npos,
                   "WKT OPX roundtrip preserves WKT text");
}

void test_wkt_preferred_over_geotiff(TestContext& context) {
    const std::filesystem::path las_path = test_path("opx-las-wkt-geo.las");
    const std::filesystem::path opx_path = test_path("opx-las-wkt-geo.opx");
    std::filesystem::remove(las_path);
    std::filesystem::remove(opx_path);
    opx::LasFile las = make_projected_epsg_las(32632);
    las.vlrs.push_back(make_wkt_vlr(sample_wkt_epsg(32633)));
    opx::write_las_file(las_path, las);

    (void)opx::import_las_file_to_opx(las_path, opx_path);
    const opx::Dataset dataset = opx::open_dataset(opx_path);
    context.expect(dataset.crs() && dataset.crs()->epsg_code == 32633,
                   "LAS import prefers WKT EPSG when WKT and GeoTIFF differ");
    context.expect(dataset.crs() &&
                       dataset.crs()->wkt2.find("PROJCRS") !=
                           std::string::npos,
                   "LAS import preserves WKT CRS definition");
    context.expect(dataset.metadata() &&
                       dataset.metadata()->get_uint64(
                           "las.geotiff.projected_epsg") == 32632,
                   "LAS import keeps GeoTIFF summary metadata");

    std::filesystem::remove(las_path);
    std::filesystem::remove(opx_path);
}

void test_geotiff_epsg_opx_las_roundtrip(TestContext& context) {
    const opx::LasFile output =
        roundtrip_las_through_opx(make_projected_epsg_las(32633),
                                  "opx-rt-geotiff");
    const opx::LasCrsMetadata metadata = opx::extract_las_crs_metadata(output);
    context.expect(metadata.projected_epsg_code &&
                       *metadata.projected_epsg_code == 32633,
                   "GeoTIFF OPX roundtrip writes EPSG CRS VLR");
}

void test_export_opx_epsg_to_las_geotiff_vlr(TestContext& context) {
    const std::filesystem::path opx_path = test_path("opx-epsg-export.opx");
    const std::filesystem::path las_path = test_path("opx-epsg-export.las");
    std::filesystem::remove(opx_path);
    std::filesystem::remove(las_path);

    opx::DatasetBuilderOptions options;
    options.output_path = opx_path;
    options.tiles_per_axis = 1;
    options.crs.epsg_code = 32633;
    options.crs.coordinate_model.scale_x = opx::RationalScale{1, 1};
    options.crs.coordinate_model.scale_y = opx::RationalScale{1, 1};
    options.crs.coordinate_model.scale_z = opx::RationalScale{1, 1};
    options.crs.coordinate_model.unit_name = "metre";
    options.metadata.set_string("format.name", "OPX");
    options.metadata.set_string("generator.name", "test_las");

    opx::DatasetBuilder builder(options);
    opx::BuildPoint point;
    point.x = 10;
    point.y = 20;
    point.z = 30;
    point.classification = 2;
    builder.add_point(point);
    (void)builder.write();

    opx::export_opx_file_to_las(opx_path, las_path);
    const opx::LasFile las = opx::read_las_file(las_path);
    const opx::LasCrsMetadata metadata = opx::extract_las_crs_metadata(las);
    context.expect(!las.vlrs.empty(),
                   "LAS export writes GeoTIFF VLRs for OPX EPSG CRS");
    context.expect(metadata.projected_epsg_code &&
                       *metadata.projected_epsg_code == 32633,
                   "LAS export writes ProjectedCSTypeGeoKey");

    std::filesystem::remove(opx_path);
    std::filesystem::remove(las_path);
}

void test_export_opx_wkt_to_las_wkt_vlr(TestContext& context) {
    const std::filesystem::path opx_path = test_path("opx-wkt-export.opx");
    const std::filesystem::path las_path = test_path("opx-wkt-export.las");
    std::filesystem::remove(opx_path);
    std::filesystem::remove(las_path);

    opx::DatasetBuilderOptions options;
    options.output_path = opx_path;
    options.tiles_per_axis = 1;
    options.crs.epsg_code = 32633;
    options.crs.wkt2 = sample_wkt_epsg(32633);
    options.crs.coordinate_model.scale_x = opx::RationalScale{1, 1};
    options.crs.coordinate_model.scale_y = opx::RationalScale{1, 1};
    options.crs.coordinate_model.scale_z = opx::RationalScale{1, 1};
    options.crs.coordinate_model.unit_name = "metre";
    options.metadata.set_string("format.name", "OPX");
    options.metadata.set_string("generator.name", "test_las");

    opx::DatasetBuilder builder(options);
    opx::BuildPoint point;
    point.x = 10;
    point.y = 20;
    point.z = 30;
    builder.add_point(point);
    (void)builder.write();

    opx::export_opx_file_to_las(opx_path, las_path);
    const opx::LasFile las = opx::read_las_file(las_path);
    const opx::LasWktMetadata metadata = opx::parse_las_wkt_metadata(las.vlrs);
    context.expect(metadata.valid, "LAS export writes valid WKT VLR");
    context.expect(metadata.wkt.find("PROJCRS") != std::string::npos,
                   "LAS export preserves OPX CRS WKT text");

    std::filesystem::remove(opx_path);
    std::filesystem::remove(las_path);
}

void test_export_opx_custom_attribute_to_extra_bytes(TestContext& context) {
    const std::filesystem::path opx_path = test_path("opx-extra-export.opx");
    const std::filesystem::path las_path = test_path("opx-extra-export.las");
    std::filesystem::remove(opx_path);
    std::filesystem::remove(las_path);

    opx::DatasetBuilderOptions options;
    options.output_path = opx_path;
    options.tiles_per_axis = 1;
    options.crs.coordinate_model.scale_x = opx::RationalScale{1, 1};
    options.crs.coordinate_model.scale_y = opx::RationalScale{1, 1};
    options.crs.coordinate_model.scale_z = opx::RationalScale{1, 1};
    options.crs.coordinate_model.unit_name = "metre";
    options.metadata.set_string("format.name", "OPX");
    options.metadata.set_string("generator.name", "test_las");

    opx::AttributeSchema schema;
    schema.add_uint8("quality");
    opx::DatasetBuilder builder(options);
    builder.set_attribute_schema(schema);
    opx::BuildPoint point;
    point.x = 10;
    point.y = 20;
    point.z = 30;
    opx::AttributeValueStream quality;
    quality.attribute_name = "quality";
    quality.type = opx::AttributeType::UInt8;
    quality.unsigned_values.push_back(9);
    point.custom_attributes.push_back(quality);
    builder.add_point(point);
    (void)builder.write();

    opx::LasExportOptions export_options;
    export_options.write_extra_bytes = true;
    opx::export_opx_file_to_las(opx_path, las_path, export_options);
    const opx::LasFile las = opx::read_las_file(las_path);
    const opx::LasExtraBytesMetadata metadata =
        opx::parse_las_extra_bytes_metadata(las.vlrs);
    context.expect(metadata.present,
                   "LAS export writes Extra Bytes VLR for custom attribute");
    context.expect(metadata.descriptors.size() == 1 &&
                       metadata.descriptors.front().name == "quality",
                   "LAS export writes custom attribute descriptor");
    context.expect(!las.points.empty() && las.points.front().extra_bytes ==
                                             std::vector<std::uint8_t>{9},
                   "LAS export writes custom attribute point payload");

    const opx::LasFile reread = opx::read_las_file(las_path);
    context.expect(!reread.points.empty() &&
                       reread.points.front().extra_bytes ==
                           std::vector<std::uint8_t>{9},
                   "exported LAS with Extra Bytes reads back");

    std::filesystem::remove(opx_path);
    std::filesystem::remove(las_path);
}

void test_las_import_export_reports(TestContext& context) {
    const std::filesystem::path las_path = test_path("opx-report-input.las");
    const std::filesystem::path opx_path = test_path("opx-report.opx");
    const std::filesystem::path las_output = test_path("opx-report-output.las");
    const std::filesystem::path import_report_path =
        test_path("opx-import-report.json");
    const std::filesystem::path export_report_path =
        test_path("opx-export-report.json");
    std::filesystem::remove(las_path);
    std::filesystem::remove(opx_path);
    std::filesystem::remove(las_output);
    std::filesystem::remove(import_report_path);
    std::filesystem::remove(export_report_path);

    opx::write_las_file(las_path, make_projected_epsg_las(32633));
    opx::LasImportReport import_report;
    (void)opx::import_las_file_to_opx(
        las_path, opx_path, opx::LasImportOptions{}, &import_report);
    context.expect(import_report.input_point_count == 2,
                   "LAS import report records input point count");
    context.expect(import_report.output_point_count == 2,
                   "LAS import report records output point count");
    context.expect(import_report.estimated_import_memory_bytes != 0,
                   "LAS import report records import memory estimate");
    context.expect(import_report.crs_source == "geotiff",
                   "LAS import report records CRS source");
    const std::string import_json =
        opx::las_import_report_to_json(import_report);
    context.expect(import_json.find("\"input_point_count\":2") !=
                       std::string::npos,
                   "LAS import report JSON contains point count");
    context.expect(import_json.find("\"estimated_import_memory_bytes\":") !=
                       std::string::npos,
                   "LAS import report JSON contains memory estimate");
    opx::write_las_import_report_file(import_report_path, import_report);
    context.expect(std::filesystem::exists(import_report_path),
                   "LAS import report file is written");

    opx::LasExportReport export_report;
    opx::export_opx_file_to_las(opx_path,
                                las_output,
                                opx::LasExportOptions{},
                                &export_report);
    context.expect(export_report.input_point_count == 2,
                   "LAS export report records input point count");
    context.expect(export_report.output_point_count == 2,
                   "LAS export report records output point count");
    context.expect(export_report.point_format == opx::LasPointFormat::Format3,
                   "LAS export report records selected point format");
    opx::write_las_export_report_file(export_report_path, export_report);
    context.expect(std::filesystem::exists(export_report_path),
                   "LAS export report file is written");

    std::filesystem::remove(las_path);
    std::filesystem::remove(opx_path);
    std::filesystem::remove(las_output);
    std::filesystem::remove(import_report_path);
    std::filesystem::remove(export_report_path);
}

void test_las_chunked_staged_import(TestContext& context) {
    const std::filesystem::path las_path =
        test_path("opx-las-chunked-input.las");
    const std::filesystem::path opx_path =
        test_path("opx-las-chunked-output.opx");
    const std::filesystem::path temp_path =
        test_path("opx-las-chunked-temp");
    std::filesystem::remove(las_path);
    std::filesystem::remove(opx_path);
    std::filesystem::remove_all(temp_path);
    std::filesystem::create_directories(temp_path);

    opx::write_las_file(las_path, make_format3_las());
    opx::LasImportOptions options;
    options.chunk_size = 1;
    options.max_points_per_tile = 100;
    options.with_lod = true;
    options.temp_dir = temp_path;
    std::uint64_t progress_calls = 0;
    std::uint64_t progress_current = 0;
    std::uint64_t progress_total = 0;
    options.progress_callback = [&](std::uint64_t current,
                                    std::uint64_t total) {
        ++progress_calls;
        progress_current = current;
        progress_total = total;
    };
    opx::LasImportReport report;
    const opx::DatasetBuildResult result =
        opx::import_las_file_to_opx(las_path,
                                    opx_path,
                                    options,
                                    &report);

    context.expect(result.point_count == 2,
                   "chunked LAS import preserves point count");
    context.expect(result.point_tile_descriptors.size() == 2,
                   "chunked LAS import bounds each staged tile batch");
    context.expect(report.streaming_status ==
                       "LAS chunked staged PointTiles",
                   "chunked LAS report records streaming path");
    context.expect(report.tile_strategy == "sequential_chunks",
                   "chunked LAS report records tile strategy");
    context.expect(report.chunk_size == 1,
                   "chunked LAS report records chunk size");
    context.expect(report.point_tile_chunk_count == 2,
                   "chunked LAS report records tile count");
    context.expect(progress_calls == 2 && progress_current == 2 &&
                       progress_total == 2,
                   "chunked LAS import reports bounded point progress");
    context.expect(report.estimated_temp_storage_bytes != 0,
                   "chunked LAS report estimates staging storage");
    context.expect(opx::open_dataset(opx_path).count_points(
                       opx::Box3i{opx::IntVector3{-1000000, -1000000, -1000000},
                                  opx::IntVector3{1000000, 1000000, 1000000}}) ==
                       2,
                   "chunked LAS OPX remains queryable");
    context.expect(std::filesystem::is_empty(temp_path),
                   "chunked LAS import cleans temporary payloads");
    const std::string json = opx::las_import_report_to_json(report);
    context.expect(json.find("\"streaming_status\":\"LAS chunked staged "
                             "PointTiles\"") != std::string::npos,
                   "chunked LAS JSON records streaming path");
    context.expect(json.find("\"point_tile_chunk_count\":2") !=
                       std::string::npos,
                   "chunked LAS JSON records staged tile count");

    std::filesystem::remove(las_path);
    std::filesystem::remove(opx_path);
    std::filesystem::remove_all(temp_path);
}

void test_las_spatial_staged_import(TestContext& context) {
    const std::filesystem::path las_path =
        test_path("opx-las-spatial-input.las");
    const std::filesystem::path opx_path =
        test_path("opx-las-spatial-output.opx");
    const std::filesystem::path temp_path =
        test_path("opx-las-spatial-temp");
    std::filesystem::remove(las_path);
    std::filesystem::remove(opx_path);
    std::filesystem::remove_all(temp_path);

    opx::LasFile las = make_format3_las();
    las.vlrs.push_back(make_extra_bytes_vlr({{1, "quality"}}));
    const opx::LasPoint left = las.points.front();
    opx::LasPoint right = left;
    right.classification = 6;
    las.points.clear();
    for (std::int32_t offset = 0; offset < 4; ++offset) {
        opx::LasPoint left_point = left;
        left_point.x = offset;
        left_point.extra_bytes = {
            static_cast<std::uint8_t>(10 + offset)};
        las.points.push_back(left_point);
        opx::LasPoint right_point = right;
        right_point.x = 1'000 + offset;
        right_point.extra_bytes = {
            static_cast<std::uint8_t>(20 + offset)};
        las.points.push_back(right_point);
    }
    opx::write_las_file(las_path, las);

    opx::LasImportOptions options;
    options.chunk_size = 2;
    options.max_points_per_tile = 2;
    options.tiles_per_axis = 2;
    options.temp_dir = temp_path;
    opx::LasImportReport report;
    const opx::DatasetBuildResult result = opx::import_las_file_to_opx(
        las_path, opx_path, options, &report);
    const opx::Dataset dataset = opx::open_dataset(opx_path);

    context.expect(result.point_count == 8,
                   "spatial LAS staging preserves point count");
    context.expect(result.point_tile_descriptors.size() == 4,
                   "spatial LAS staging enforces per-cell tile limits");
    context.expect(report.tile_strategy == "external_spatial_grid",
                   "spatial LAS report records tile strategy");
    context.expect(report.spatial_grid_cells_per_axis == 2,
                   "spatial LAS report records grid axis");
    context.expect(report.spatial_grid_nominal_cell_count == 8,
                   "spatial LAS report records nominal grid cells");
    context.expect(report.spatial_grid_non_empty_cells == 2,
                   "spatial LAS staging isolates distant clusters");
    context.expect(dataset.query_tiles(opx::Box3i{
                       opx::IntVector3{-1, -1'000'000, -1'000'000},
                       opx::IntVector3{4, 1'000'000, 1'000'000}}).size() == 2,
                   "spatial LAS left query isolates left tiles");
    context.expect(dataset.query_tiles(opx::Box3i{
                       opx::IntVector3{999, -1'000'000, -1'000'000},
                       opx::IntVector3{1'004, 1'000'000, 1'000'000}}).size() == 2,
                   "spatial LAS right query isolates right tiles");
    const opx::SpatialNodeDescriptor left_node =
        dataset.query_tiles(opx::Box3i{
            opx::IntVector3{-1, -1'000'000, -1'000'000},
            opx::IntVector3{4, 1'000'000, 1'000'000}}).front();
    const opx::PointTile left_tile = dataset.read_point_tile(left_node);
    const auto quality = std::find_if(
        left_tile.attribute_streams.begin(),
        left_tile.attribute_streams.end(),
        [](const opx::AttributeValueStream& stream) {
            return stream.attribute_name == "quality";
        });
    context.expect(quality != left_tile.attribute_streams.end() &&
                       !quality->unsigned_values.empty() &&
                       quality->unsigned_values.front() >= 10 &&
                       quality->unsigned_values.front() <= 13,
                   "spatial LAS staging preserves Extra Bytes values");
    context.expect(std::filesystem::is_empty(temp_path),
                   "spatial LAS import creates and cleans temporary storage");
    const std::string json = opx::las_import_report_to_json(report);
    context.expect(json.find("\"spatial_grid_non_empty_cells\":2") !=
                       std::string::npos,
                   "spatial LAS JSON records non-empty grid cells");

    std::filesystem::remove(las_path);
    std::filesystem::remove(opx_path);
    std::filesystem::remove_all(temp_path);
}

void test_export_opx_to_las_roundtrip(TestContext& context) {
    const std::filesystem::path las_input = test_path("opx-las-source.las");
    const std::filesystem::path opx_path = test_path("opx-las-export.opx");
    const std::filesystem::path las_output = test_path("opx-las-output.las");
    std::filesystem::remove(las_input);
    std::filesystem::remove(opx_path);
    std::filesystem::remove(las_output);

    opx::write_las_file(las_input, make_format3_las());
    (void)opx::import_las_file_to_opx(las_input, opx_path);
    opx::export_opx_file_to_las(opx_path, las_output);

    const opx::LasFile decoded = opx::read_las_file(las_output);
    context.expect(decoded.header.point_data_format ==
                       opx::LasPointFormat::Format3,
                   "OPX export chooses LAS format 3 for RGB/GPS data");
    context.expect(decoded.points.size() == 2,
                   "OPX export preserves point count");
    context.expect(decoded.points[0].rgb &&
                       (*decoded.points[0].rgb)[0] == 100,
                   "OPX export preserves RGB values");
    context.expect(decoded.points[1].gps_time &&
                       *decoded.points[1].gps_time == 12346.5,
                   "OPX export preserves GPS time values");
    context.expect(decoded.header.system_identifier == "OPX test",
                   "OPX export preserves imported LAS system identifier");
    context.expect(decoded.header.generating_software == "test_las",
                   "OPX export preserves imported LAS generating software");

    std::filesystem::remove(las_input);
    std::filesystem::remove(opx_path);
    std::filesystem::remove(las_output);
}

void test_unsupported_version_failure(TestContext& context) {
    std::string bytes = serialize_las(make_format0_las());
    bytes[25] = 5;

    bool threw = false;
    try {
        (void)deserialize_las(bytes);
    } catch (const std::exception&) {
        threw = true;
    }
    context.expect(threw, "unsupported LAS version fails to read");
}

void test_unsupported_compressed_failure(TestContext& context) {
    std::string bytes = serialize_las(make_format0_las());
    bytes[104] = static_cast<char>(0x80);

    bool threw = false;
    try {
        (void)deserialize_las(bytes);
    } catch (const std::exception&) {
        threw = true;
    }
    context.expect(threw, "LAZ/compressed point format fails cleanly");
}

void test_malformed_point_data_offset_failure(TestContext& context) {
    std::string bytes = serialize_las(make_format0_las());
    patch_u32(bytes, 96, 100);

    bool threw = false;
    try {
        (void)deserialize_las(bytes);
    } catch (const std::exception&) {
        threw = true;
    }
    context.expect(threw, "malformed point data offset fails cleanly");
}

void test_point_count_exceeds_available_bytes_failure(TestContext& context) {
    std::string bytes = serialize_las(make_format0_las());
    patch_u32(bytes, 107, 2);

    bool threw = false;
    try {
        (void)deserialize_las(bytes);
    } catch (const std::exception&) {
        threw = true;
    }
    context.expect(threw, "point count exceeding available bytes fails");
}

void test_unsupported_point_format_failure(TestContext& context) {
    std::string bytes = serialize_las(make_format0_las());
    bytes[104] = static_cast<char>(9);

    bool threw = false;
    try {
        (void)deserialize_las(bytes);
    } catch (const std::exception&) {
        threw = true;
    }
    context.expect(threw, "unsupported point format reports clean error");
}

void test_truncated_las_failure(TestContext& context) {
    std::string bytes = serialize_las(make_format3_las());
    bytes.pop_back();

    bool threw = false;
    try {
        (void)deserialize_las(bytes);
    } catch (const std::exception&) {
        threw = true;
    }
    context.expect(threw, "truncated LAS point data fails to read");
}

void test_corrupted_vlr_length_failure(TestContext& context) {
    std::string bytes = serialize_las(make_projected_epsg_las(32633));
    const std::size_t vlr_length_offset =
        opx::kLas12HeaderSize + 2U + 16U + 2U;
    bytes[vlr_length_offset] = static_cast<char>(0xff);
    bytes[vlr_length_offset + 1U] = static_cast<char>(0xff);

    bool threw = false;
    try {
        (void)deserialize_las(bytes);
    } catch (const std::exception&) {
        threw = true;
    }
    context.expect(threw, "corrupted VLR length reports clean error");
}

void test_truncated_vlr_failure(TestContext& context) {
    std::string bytes = serialize_las(make_projected_epsg_las(32633));
    const std::size_t point_data_offset =
        static_cast<unsigned char>(bytes[96]) |
        (static_cast<unsigned char>(bytes[97]) << 8U) |
        (static_cast<unsigned char>(bytes[98]) << 16U) |
        (static_cast<unsigned char>(bytes[99]) << 24U);
    bytes.erase(bytes.begin() + static_cast<std::ptrdiff_t>(point_data_offset) -
                    1);

    bool threw = false;
    try {
        (void)deserialize_las(bytes);
    } catch (const std::exception&) {
        threw = true;
    }
    context.expect(threw, "truncated LAS VLR payload fails to read");
}

void test_invalid_geokey_payload_warning(TestContext& context) {
    opx::LasFile las = make_format0_las();
    opx::LasVlr invalid;
    invalid.user_id = "LASF_Projection";
    invalid.record_id = 34735;
    invalid.description = "invalid GeoKeyDirectory";
    invalid.payload = {1, 0, 1};
    las.vlrs.push_back(invalid);

    const opx::LasCrsMetadata metadata = opx::extract_las_crs_metadata(las);
    context.expect(metadata.has_geotiff,
                   "invalid GeoKey payload still reports GeoTIFF presence");
    context.expect(!metadata.geotiff_keys.valid,
                   "invalid GeoKey payload is not marked valid");
    context.expect(!metadata.warning.empty(),
                   "invalid GeoKey payload records warning");
}

void test_invalid_wkt_payload_warning(TestContext& context) {
    opx::LasFile las = make_format0_las();
    opx::LasVlr invalid;
    invalid.user_id = "LASF_Projection";
    invalid.record_id = 2112;
    invalid.description = "invalid WKT";
    invalid.payload = {0xff, 0xfe, 0xfd};
    las.vlrs.push_back(invalid);

    const opx::LasWktMetadata metadata =
        opx::parse_las_wkt_metadata(las.vlrs);
    context.expect(metadata.present,
                   "invalid WKT payload still reports WKT presence");
    context.expect(!metadata.valid,
                   "invalid WKT payload is not marked valid");
    context.expect(!metadata.warning.empty(),
                   "invalid WKT payload records warning");
}

void test_copc_vlr_detection(TestContext& context) {
    opx::LasVlr copc;
    copc.user_id = " COPC ";
    copc.record_id = 1;
    context.expect(opx::las_vlrs_contain_copc({copc}),
                   "COPC VLR detection accepts padded case variants");

    copc.record_id = 2;
    context.expect(!opx::las_vlrs_contain_copc({copc}),
                   "COPC VLR detection requires record ID 1");

    const opx::LasVlr unrelated = make_unknown_vlr();
    context.expect(!opx::las_vlrs_contain_copc({unrelated}),
                   "unrelated VLR is not detected as COPC");
}

} // namespace

int main() {
    TestContext context;
    test_las_header_roundtrip(context);
    test_las_metadata_read_does_not_load_points(context);
    test_import_las_memory_guard_fails_before_point_loading(context);
    test_import_las_temp_storage_guard_fails_before_staging(context);
    test_las_metadata_read_preserves_crs_vlrs(context);
    test_las_metadata_read_preserves_wkt_evlr(context);
    test_format0_read(context);
    test_format3_read_write(context);
    test_format0_opx_las_roundtrip(context);
    test_format1_opx_las_roundtrip(context);
    test_format2_opx_las_roundtrip(context);
    test_format3_opx_las_strict_roundtrip(context);
    test_export_las14_header_requested(context);
    test_export_las14_wkt_evlr_requested(context);
    test_unknown_vlr_roundtrip(context);
    test_las14_header_read(context);
    test_las14_unknown_evlr_read(context);
    test_truncated_evlr_failure(context);
    test_las14_point_format6_unsupported(context);
    test_las14_legacy_format3_import(context);
    test_projected_geotiff_key_parse(context);
    test_geographic_geotiff_key_parse(context);
    test_vertical_geotiff_key_parse(context);
    test_wkt_vlr_read(context);
    test_wkt_epsg_detection(context);
    test_wkt_evlr_import_to_opx_crs(context);
    test_extra_bytes_uint8_parse(context);
    test_extra_bytes_float32_parse(context);
    test_extra_bytes_three_component_parse(context);
    test_extra_bytes_duplicate_names_sanitized(context);
    test_import_las_to_opx_validates(context);
    test_import_las_epsg_to_opx_crs(context);
    test_import_extra_bytes_to_opx(context);
    test_import_extra_bytes_without_descriptor_skips(context);
    test_truncated_extra_bytes_failure(context);
    test_extra_bytes_opx_las_roundtrip(context);
    test_import_wkt_to_opx_crs(context);
    test_wkt_vlr_opx_las_roundtrip(context);
    test_wkt_preferred_over_geotiff(context);
    test_geotiff_epsg_opx_las_roundtrip(context);
    test_export_opx_to_las_roundtrip(context);
    test_export_opx_epsg_to_las_geotiff_vlr(context);
    test_export_opx_wkt_to_las_wkt_vlr(context);
    test_export_opx_custom_attribute_to_extra_bytes(context);
    test_las_import_export_reports(context);
    test_las_chunked_staged_import(context);
    test_las_spatial_staged_import(context);
    test_unsupported_version_failure(context);
    test_unsupported_compressed_failure(context);
    test_malformed_point_data_offset_failure(context);
    test_point_count_exceeds_available_bytes_failure(context);
    test_unsupported_point_format_failure(context);
    test_truncated_las_failure(context);
    test_corrupted_vlr_length_failure(context);
    test_truncated_vlr_failure(context);
    test_invalid_geokey_payload_warning(context);
    test_invalid_wkt_payload_warning(context);
    test_copc_vlr_detection(context);

    if (context.failures != 0) {
        std::cerr << context.failures << " LAS test(s) failed.\n";
        return 1;
    }
    return 0;
}
