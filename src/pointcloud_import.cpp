#include <opx/pointcloud_import.hpp>

#include <opx/binary_io.hpp>
#include <opx/e57.hpp>
#include <opx/las.hpp>
#include <opx/laz.hpp>
#include <opx/point_tile.hpp>
#include <opx/validation.hpp>

#include "import_storage_internal.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cerrno>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <ios>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace opx {

namespace {

struct ParsedPointSet {
    std::vector<BuildWorldPoint> points;
    std::set<std::string> imported_attributes;
    std::set<std::string> skipped_attributes;
    std::vector<std::string> warnings;
    MetadataBlock metadata;
    bool has_color = false;
    bool has_intensity = false;
    bool has_scanner_setup = false;
    std::uint64_t malformed_row_count = 0;
};

using WorldPointSink = std::function<void(BuildWorldPoint&&)>;

void emit_world_point(ParsedPointSet& parsed,
                      BuildWorldPoint point,
                      const WorldPointSink* sink) {
    if (sink != nullptr) {
        (*sink)(std::move(point));
    } else {
        parsed.points.push_back(std::move(point));
    }
}

constexpr std::uint64_t kApproxPointBatchWorkingBytesPerPoint =
    sizeof(BuildWorldPoint) + sizeof(BuildPoint) + 384U;
constexpr std::uint64_t kLargeInMemoryImportWarningPointCount = 5'000'000;
constexpr std::size_t kMaxRetainedMalformedRowWarnings = 100;
constexpr std::uint64_t kAutoMemoryGuardNumerator = 3;
constexpr std::uint64_t kAutoMemoryGuardDenominator = 4;
constexpr std::uint64_t kCancellationPollMask = 4'096U - 1U;

std::uint64_t estimate_point_batch_working_memory(
    std::uint64_t point_count) noexcept;

void poll_import_cancellation(const PointCloudImportOptions& options,
                              std::uint64_t current = 0,
                              bool force = false) {
    if (force || (current & kCancellationPollMask) == 0U) {
        throw_if_import_cancelled(options.cancellation_requested);
    }
}

std::string lower_copy(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char ch) {
                       return static_cast<char>(std::tolower(ch));
                   });
    return value;
}

void append_unique_report_warning(PointCloudImportReport& report,
                                  std::string warning) {
    if (std::find(report.warnings.begin(), report.warnings.end(), warning) ==
        report.warnings.end()) {
        report.warnings.push_back(std::move(warning));
    }
}

void update_point_count_status(PointCloudImportReport& report) {
    if (report.declared_point_count == 0) {
        report.point_count_status = "unknown";
    } else if (report.point_count == 0 &&
               report.point_count < report.declared_point_count) {
        report.point_count_status = "declared_only";
    } else if (report.point_count == report.declared_point_count) {
        report.point_count_status = "matched";
    } else if (report.point_count < report.declared_point_count) {
        report.point_count_status = "partial";
    } else {
        report.point_count_status = "exceeds_declared";
    }
}

void append_partial_import_warning(PointCloudImportReport& report) {
    update_point_count_status(report);
    if (report.point_count_status != "partial") {
        return;
    }
    std::ostringstream warning;
    warning << "Imported " << report.point_count << " of "
            << report.declared_point_count << " declared "
            << pointcloud_format_name(report.detected_format)
            << " points; unsupported, malformed, filtered, or non-Cartesian "
               "records may have been skipped.";
    append_unique_report_warning(report, warning.str());
}

void notify_progress(const PointCloudImportOptions& options,
                     PointCloudImportProgressPhase phase,
                     std::string message,
                     std::uint64_t current = 0,
                     std::uint64_t total = 0,
                     std::uint64_t scan_index = 0,
                     std::uint64_t chunk_index = 0,
                     std::uint64_t imported_points = 0) {
    poll_import_cancellation(options, current, true);
    if (!options.progress_callback) {
        return;
    }
    PointCloudImportProgress progress;
    progress.phase = phase;
    progress.message = std::move(message);
    progress.current = current;
    progress.total = total;
    progress.scan_index = scan_index;
    progress.chunk_index = chunk_index;
    progress.imported_points = imported_points;
    if (total != 0) {
        progress.percent =
            std::min(100.0,
                     (static_cast<double>(current) /
                      static_cast<double>(total)) *
                         100.0);
    }
    options.progress_callback(progress);
}

std::string trim_copy(const std::string& value) {
    const auto begin = std::find_if_not(
        value.begin(), value.end(),
        [](unsigned char ch) { return std::isspace(ch) != 0; });
    const auto end = std::find_if_not(
        value.rbegin(), value.rend(),
        [](unsigned char ch) { return std::isspace(ch) != 0; }).base();
    if (begin >= end) {
        return {};
    }
    return std::string(begin, end);
}

std::string_view trim_view(std::string_view value) noexcept {
    while (!value.empty() &&
           std::isspace(static_cast<unsigned char>(value.front())) != 0) {
        value.remove_prefix(1);
    }
    while (!value.empty() &&
           std::isspace(static_cast<unsigned char>(value.back())) != 0) {
        value.remove_suffix(1);
    }
    return value;
}

std::string normalize_column(std::string value) {
    value = lower_copy(trim_copy(value));
    for (char& ch : value) {
        if (ch == '-' || ch == '.' || ch == ' ') {
            ch = '_';
        }
    }
    if (value == "r") {
        return "red";
    }
    if (value == "g") {
        return "green";
    }
    if (value == "b") {
        return "blue";
    }
    if (value == "class") {
        return "classification";
    }
    if (value == "time") {
        return "gps_time";
    }
    if (value == "i") {
        return "intensity";
    }
    if (value == "nx") {
        return "normal_x";
    }
    if (value == "ny") {
        return "normal_y";
    }
    if (value == "nz") {
        return "normal_z";
    }
    return value;
}

std::string extension_lower(const std::filesystem::path& path) {
    return lower_copy(path.extension().string());
}

bool starts_with(const std::vector<char>& bytes, const char* text) {
    for (std::size_t i = 0; text[i] != '\0'; ++i) {
        if (i >= bytes.size() || bytes[i] != text[i]) {
            return false;
        }
    }
    return true;
}

std::vector<char> read_prefix(const std::filesystem::path& path,
                              std::size_t size) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        return {};
    }
    std::vector<char> bytes(size);
    input.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    bytes.resize(static_cast<std::size_t>(input.gcount()));
    return bytes;
}

double parse_double_token(std::string_view token,
                          std::string_view context) {
    const char* begin = token.data();
    const char* end = begin + token.size();
    while (begin != end &&
           std::isspace(static_cast<unsigned char>(*begin)) != 0) {
        ++begin;
    }
    while (begin != end &&
           std::isspace(static_cast<unsigned char>(end[-1])) != 0) {
        --end;
    }
    if (begin == end) {
        throw PointCloudImportError(
            "Missing numeric value for " + std::string(context) + ".");
    }
    if (*begin == '+') {
        ++begin;
    }
    double value = 0.0;
    const auto parsed =
        std::from_chars(begin, end, value, std::chars_format::general);
    if (begin == end || parsed.ec != std::errc{} || parsed.ptr != end ||
        !std::isfinite(value)) {
        throw PointCloudImportError("Invalid numeric value '" +
                                    std::string(begin, end) +
                                    "' for " + std::string(context) + ".");
    }
    return value;
}

std::uint64_t parse_u64_token(std::string_view token,
                              std::string_view context) {
    const double value = parse_double_token(token, context);
    if (value < 0.0 ||
        value > static_cast<double>(std::numeric_limits<std::uint64_t>::max())) {
        throw PointCloudImportError(
            "Unsigned value out of range for " + std::string(context) +
            ".");
    }
    return static_cast<std::uint64_t>(std::llround(value));
}

std::uint16_t clamp_u16(double value) {
    if (!std::isfinite(value)) {
        return 0;
    }
    value = std::clamp(value, 0.0, 65535.0);
    return static_cast<std::uint16_t>(std::llround(value));
}

std::uint8_t clamp_u8(double value) {
    if (!std::isfinite(value)) {
        return 0;
    }
    value = std::clamp(value, 0.0, 255.0);
    return static_cast<std::uint8_t>(std::llround(value));
}

std::vector<std::string> split_by_char(const std::string& line,
                                       char delimiter) {
    std::vector<std::string> tokens;
    tokens.reserve(static_cast<std::size_t>(
                       std::count(line.begin(), line.end(), delimiter)) +
                   1U);
    std::size_t offset = 0;
    while (offset <= line.size()) {
        const std::size_t delimiter_position = line.find(delimiter, offset);
        std::size_t token_end = delimiter_position;
        if (delimiter_position == std::string::npos) {
            token_end = line.size();
        }
        std::size_t token_begin = offset;
        while (token_begin != token_end &&
               std::isspace(static_cast<unsigned char>(
                   line[token_begin])) != 0) {
            ++token_begin;
        }
        while (token_end != token_begin &&
               std::isspace(static_cast<unsigned char>(
                   line[token_end - 1U])) != 0) {
            --token_end;
        }
        tokens.emplace_back(line.data() + token_begin,
                            token_end - token_begin);
        if (delimiter_position == std::string::npos) {
            break;
        }
        offset = delimiter_position + 1U;
    }
    return tokens;
}

std::vector<std::string> split_whitespace(const std::string& line) {
    std::vector<std::string> tokens;
    tokens.reserve(8);
    std::size_t offset = 0;
    while (offset < line.size()) {
        while (offset < line.size() &&
               std::isspace(static_cast<unsigned char>(line[offset])) != 0) {
            ++offset;
        }
        const std::size_t token_begin = offset;
        while (offset < line.size() &&
               std::isspace(static_cast<unsigned char>(line[offset])) == 0) {
            ++offset;
        }
        if (token_begin != offset) {
            tokens.emplace_back(line.data() + token_begin,
                                offset - token_begin);
        }
    }
    return tokens;
}

std::vector<std::string> split_line(const std::string& line,
                                    PointCloudTextDelimiter delimiter) {
    switch (delimiter) {
    case PointCloudTextDelimiter::Comma:
        return split_by_char(line, ',');
    case PointCloudTextDelimiter::Semicolon:
        return split_by_char(line, ';');
    case PointCloudTextDelimiter::Tab:
        return split_by_char(line, '\t');
    case PointCloudTextDelimiter::Space:
        return split_whitespace(line);
    case PointCloudTextDelimiter::Auto:
        if (line.find(',') != std::string::npos) {
            return split_by_char(line, ',');
        }
        if (line.find(';') != std::string::npos) {
            return split_by_char(line, ';');
        }
        if (line.find('\t') != std::string::npos) {
            return split_by_char(line, '\t');
        }
        return split_whitespace(line);
    }
    return split_whitespace(line);
}

void split_by_char_views(std::string_view line,
                         char delimiter,
                         std::vector<std::string_view>& tokens) {
    tokens.clear();
    std::size_t offset = 0;
    while (offset <= line.size()) {
        const std::size_t delimiter_position = line.find(delimiter, offset);
        const std::size_t token_end = delimiter_position == std::string_view::npos
            ? line.size()
            : delimiter_position;
        tokens.push_back(trim_view(line.substr(offset, token_end - offset)));
        if (delimiter_position == std::string_view::npos) {
            break;
        }
        offset = delimiter_position + 1U;
    }
}

void split_whitespace_views(std::string_view line,
                            std::vector<std::string_view>& tokens) {
    tokens.clear();
    std::size_t offset = 0;
    while (offset < line.size()) {
        while (offset < line.size() &&
               std::isspace(static_cast<unsigned char>(line[offset])) != 0) {
            ++offset;
        }
        const std::size_t token_begin = offset;
        while (offset < line.size() &&
               std::isspace(static_cast<unsigned char>(line[offset])) == 0) {
            ++offset;
        }
        if (token_begin != offset) {
            tokens.push_back(line.substr(token_begin, offset - token_begin));
        }
    }
}

void split_line_views(std::string_view line,
                      PointCloudTextDelimiter delimiter,
                      std::vector<std::string_view>& tokens) {
    switch (delimiter) {
    case PointCloudTextDelimiter::Comma:
        split_by_char_views(line, ',', tokens);
        return;
    case PointCloudTextDelimiter::Semicolon:
        split_by_char_views(line, ';', tokens);
        return;
    case PointCloudTextDelimiter::Tab:
        split_by_char_views(line, '\t', tokens);
        return;
    case PointCloudTextDelimiter::Space:
        split_whitespace_views(line, tokens);
        return;
    case PointCloudTextDelimiter::Auto:
        if (line.find(',') != std::string_view::npos) {
            split_by_char_views(line, ',', tokens);
        } else if (line.find(';') != std::string_view::npos) {
            split_by_char_views(line, ';', tokens);
        } else if (line.find('\t') != std::string_view::npos) {
            split_by_char_views(line, '\t', tokens);
        } else {
            split_whitespace_views(line, tokens);
        }
        return;
    }
    split_whitespace_views(line, tokens);
}

bool has_alpha_token(const std::vector<std::string_view>& tokens) {
    for (const std::string_view token : tokens) {
        if (std::any_of(token.begin(), token.end(), [](unsigned char ch) {
                return std::isalpha(ch) != 0;
            })) {
            return true;
        }
    }
    return false;
}

std::vector<std::string> normalize_columns(
    const std::vector<std::string>& columns) {
    std::vector<std::string> normalized;
    normalized.reserve(columns.size());
    for (const std::string& column : columns) {
        normalized.push_back(normalize_column(column));
    }
    return normalized;
}

std::vector<std::string> normalize_columns(
    const std::vector<std::string_view>& columns) {
    std::vector<std::string> normalized;
    normalized.reserve(columns.size());
    for (const std::string_view column : columns) {
        normalized.push_back(normalize_column(std::string(column)));
    }
    return normalized;
}

std::vector<std::string> default_columns_for_token_count(
    std::size_t token_count) {
    if (token_count >= 7) {
        return {"x", "y", "z", "intensity", "red", "green", "blue"};
    }
    if (token_count >= 4) {
        return {"x", "y", "z", "intensity"};
    }
    return {"x", "y", "z"};
}

AttributeValueStream make_float_custom_attribute(const std::string& name,
                                                 double value) {
    AttributeValueStream stream;
    stream.attribute_name = name;
    stream.component_index = 0;
    stream.type = AttributeType::Float64;
    stream.float_values.push_back(value);
    return stream;
}

void add_attribute_report(std::set<std::string>& attributes,
                          const std::string& name) {
    if (!name.empty() && name != "x" && name != "y" && name != "z") {
        attributes.insert(name);
    }
}

enum class TabularColumnKind {
    X,
    Y,
    Z,
    Intensity,
    Red,
    Green,
    Blue,
    Classification,
    GpsTime,
    ReturnNumber,
    NumberOfReturns,
    ScanAngleRank,
    UserData,
    PointSourceId,
    NormalX,
    NormalY,
    NormalZ,
    Empty,
    Unsupported
};

TabularColumnKind tabular_column_kind(const std::string& column) noexcept {
    if (column == "x") {
        return TabularColumnKind::X;
    }
    if (column == "y") {
        return TabularColumnKind::Y;
    }
    if (column == "z") {
        return TabularColumnKind::Z;
    }
    if (column == "intensity") {
        return TabularColumnKind::Intensity;
    }
    if (column == "red") {
        return TabularColumnKind::Red;
    }
    if (column == "green") {
        return TabularColumnKind::Green;
    }
    if (column == "blue") {
        return TabularColumnKind::Blue;
    }
    if (column == "classification") {
        return TabularColumnKind::Classification;
    }
    if (column == "gps_time") {
        return TabularColumnKind::GpsTime;
    }
    if (column == "return_number") {
        return TabularColumnKind::ReturnNumber;
    }
    if (column == "number_of_returns") {
        return TabularColumnKind::NumberOfReturns;
    }
    if (column == "scan_angle_rank") {
        return TabularColumnKind::ScanAngleRank;
    }
    if (column == "user_data") {
        return TabularColumnKind::UserData;
    }
    if (column == "point_source_id" || column == "source_id") {
        return TabularColumnKind::PointSourceId;
    }
    if (column == "normal_x") {
        return TabularColumnKind::NormalX;
    }
    if (column == "normal_y") {
        return TabularColumnKind::NormalY;
    }
    if (column == "normal_z") {
        return TabularColumnKind::NormalZ;
    }
    return column.empty() ? TabularColumnKind::Empty
                          : TabularColumnKind::Unsupported;
}

struct TabularParsePlan {
    std::vector<TabularColumnKind> kinds;
    std::size_t x_index = 0;
    std::size_t y_index = 0;
    std::size_t z_index = 0;
    bool report_initialized = false;
};

TabularParsePlan make_tabular_parse_plan(
    const std::vector<std::string>& columns) {
    TabularParsePlan plan;
    plan.kinds.reserve(columns.size());
    const std::size_t missing = std::numeric_limits<std::size_t>::max();
    plan.x_index = missing;
    plan.y_index = missing;
    plan.z_index = missing;
    for (std::size_t i = 0; i < columns.size(); ++i) {
        const TabularColumnKind kind = tabular_column_kind(columns[i]);
        plan.kinds.push_back(kind);
        if (kind == TabularColumnKind::X && plan.x_index == missing) {
            plan.x_index = i;
        }
        if (kind == TabularColumnKind::Y && plan.y_index == missing) {
            plan.y_index = i;
        }
        if (kind == TabularColumnKind::Z && plan.z_index == missing) {
            plan.z_index = i;
        }
    }
    if (plan.x_index == missing || plan.y_index == missing ||
        plan.z_index == missing) {
        throw PointCloudImportError(
            "Point cloud import requires x, y, and z columns.");
    }
    return plan;
}

void initialize_tabular_report(TabularParsePlan& plan,
                               const std::vector<std::string>& columns,
                               ParsedPointSet& parsed) {
    if (plan.report_initialized) {
        return;
    }
    plan.report_initialized = true;
    for (std::size_t i = 0; i < plan.kinds.size(); ++i) {
        switch (plan.kinds[i]) {
        case TabularColumnKind::Intensity:
            parsed.has_intensity = true;
            add_attribute_report(parsed.imported_attributes, "intensity");
            break;
        case TabularColumnKind::Red:
        case TabularColumnKind::Green:
        case TabularColumnKind::Blue:
            parsed.has_color = true;
            add_attribute_report(parsed.imported_attributes, columns[i]);
            break;
        case TabularColumnKind::PointSourceId:
            add_attribute_report(parsed.imported_attributes,
                                 "point_source_id");
            break;
        case TabularColumnKind::Classification:
        case TabularColumnKind::GpsTime:
        case TabularColumnKind::ReturnNumber:
        case TabularColumnKind::NumberOfReturns:
        case TabularColumnKind::ScanAngleRank:
        case TabularColumnKind::UserData:
        case TabularColumnKind::NormalX:
        case TabularColumnKind::NormalY:
        case TabularColumnKind::NormalZ:
            add_attribute_report(parsed.imported_attributes, columns[i]);
            break;
        case TabularColumnKind::Unsupported:
            parsed.skipped_attributes.insert(columns[i]);
            break;
        case TabularColumnKind::X:
        case TabularColumnKind::Y:
        case TabularColumnKind::Z:
        case TabularColumnKind::Empty:
            break;
        }
    }
}

void apply_tabular_value(BuildWorldPoint& point,
                         TabularColumnKind kind,
                         const std::string& column,
                         double value) {
    switch (kind) {
    case TabularColumnKind::Intensity:
        point.intensity = clamp_u16(value);
        break;
    case TabularColumnKind::Red:
        point.red = clamp_u16(value);
        break;
    case TabularColumnKind::Green:
        point.green = clamp_u16(value);
        break;
    case TabularColumnKind::Blue:
        point.blue = clamp_u16(value);
        break;
    case TabularColumnKind::Classification:
        point.classification = clamp_u8(value);
        break;
    case TabularColumnKind::GpsTime:
        point.gps_time = value;
        break;
    case TabularColumnKind::ReturnNumber:
        point.return_number = clamp_u8(value);
        break;
    case TabularColumnKind::NumberOfReturns:
        point.number_of_returns = clamp_u8(value);
        break;
    case TabularColumnKind::ScanAngleRank:
        point.scan_angle_rank = static_cast<std::int8_t>(
            std::clamp(std::llround(value), -128LL, 127LL));
        break;
    case TabularColumnKind::UserData:
        point.user_data = clamp_u8(value);
        break;
    case TabularColumnKind::PointSourceId:
        point.point_source_id = clamp_u16(value);
        break;
    case TabularColumnKind::NormalX:
    case TabularColumnKind::NormalY:
    case TabularColumnKind::NormalZ:
        point.custom_attributes.push_back(
            make_float_custom_attribute(column, value));
        break;
    case TabularColumnKind::X:
    case TabularColumnKind::Y:
    case TabularColumnKind::Z:
    case TabularColumnKind::Empty:
    case TabularColumnKind::Unsupported:
        break;
    }
}

void handle_malformed_row(const PointCloudImportOptions& options,
                          ParsedPointSet& parsed,
                          std::uint64_t line_number,
                          const std::string& message) {
    std::ostringstream out;
    out << "line " << line_number << ": " << message;
    if (options.fail_on_malformed_rows) {
        throw PointCloudImportError(out.str());
    }
    ++parsed.malformed_row_count;
    if (parsed.malformed_row_count <= kMaxRetainedMalformedRowWarnings) {
        parsed.warnings.push_back(out.str());
    } else if (parsed.malformed_row_count ==
               kMaxRetainedMalformedRowWarnings + 1U) {
        parsed.warnings.push_back(
            "Additional malformed-row warnings suppressed; see "
            "import.malformed_row_warnings for the total count.");
    }
}

std::optional<BuildWorldPoint> parse_tabular_point(
    const std::vector<std::string>& columns,
    TabularParsePlan& plan,
    const std::vector<std::string_view>& tokens,
    const PointCloudImportOptions& options,
    ParsedPointSet& parsed,
    std::uint64_t line_number,
    bool positions_only = false) {
    if (plan.x_index >= tokens.size() || plan.y_index >= tokens.size() ||
        plan.z_index >= tokens.size()) {
        handle_malformed_row(options, parsed, line_number,
                             "missing x, y, or z token");
        return std::nullopt;
    }

    BuildWorldPoint point;
    try {
        point.x = parse_double_token(tokens[plan.x_index], "x");
        point.y = parse_double_token(tokens[plan.y_index], "y");
        point.z = parse_double_token(tokens[plan.z_index], "z");
        if (!positions_only) {
            const std::size_t count = std::min(plan.kinds.size(),
                                               tokens.size());
            for (std::size_t i = 0; i < count; ++i) {
                const TabularColumnKind kind = plan.kinds[i];
                if (kind == TabularColumnKind::X ||
                    kind == TabularColumnKind::Y ||
                    kind == TabularColumnKind::Z ||
                    kind == TabularColumnKind::Empty) {
                    continue;
                }
                apply_tabular_value(point,
                                    kind,
                                    columns[i],
                                    parse_double_token(tokens[i], columns[i]));
            }
        }
    } catch (const PointCloudImportError& error) {
        handle_malformed_row(options, parsed, line_number, error.what());
        return std::nullopt;
    }

    if (!positions_only) {
        initialize_tabular_report(plan, columns, parsed);
    }
    return point;
}

BuildPoint convert_world_point(BuildWorldPoint world,
                               const CoordinateModel& model) {
    BuildPoint point;
    point.x = model.from_world_x(0.0, world.x);
    point.y = model.from_world_y(0.0, world.y);
    point.z = model.from_world_z(0.0, world.z);
    point.classification = world.classification;
    point.intensity = world.intensity;
    point.return_number = world.return_number;
    point.number_of_returns = world.number_of_returns;
    point.scan_angle_rank = world.scan_angle_rank;
    point.user_data = world.user_data;
    point.point_source_id = world.point_source_id;
    point.gps_time = world.gps_time;
    point.red = world.red;
    point.green = world.green;
    point.blue = world.blue;
    point.custom_attributes = std::move(world.custom_attributes);
    return point;
}

std::vector<BuildPoint> convert_world_points(
    std::vector<BuildWorldPoint>&& world_points,
    const CoordinateModel& model) {
    std::vector<BuildPoint> points;
    points.reserve(world_points.size());
    for (BuildWorldPoint& world : world_points) {
        points.push_back(convert_world_point(std::move(world), model));
    }
    return points;
}

RationalScale rational_from_scale(double scale) {
    if (!std::isfinite(scale) || scale <= 0.0) {
        throw PointCloudImportError("Point cloud import scale must be positive.");
    }
    std::int64_t denominator = 1;
    for (int i = 0; i < 9; ++i) {
        const double numerator = scale * static_cast<double>(denominator);
        const double rounded = std::round(numerator);
        if (std::abs(numerator - rounded) < 1e-12 &&
            rounded >=
                static_cast<double>(std::numeric_limits<std::int64_t>::min()) &&
            rounded <=
                static_cast<double>(std::numeric_limits<std::int64_t>::max())) {
            return RationalScale{static_cast<std::int64_t>(rounded),
                                 denominator};
        }
        denominator *= 10;
    }
    return RationalScale{static_cast<std::int64_t>(std::llround(scale * 1e9)),
                         1'000'000'000};
}

CrsBlock make_import_crs(const PointCloudImportOptions& options) {
    CrsBlock crs;
    if (options.epsg_code) {
        crs.epsg_code = *options.epsg_code;
    } else {
        crs.local_engineering_crs_name = "Imported point cloud coordinates";
    }
    crs.coordinate_model.unit_name = "metre";
    const RationalScale scale = rational_from_scale(options.coordinate_scale);
    crs.coordinate_model.scale_x = scale;
    crs.coordinate_model.scale_y = scale;
    crs.coordinate_model.scale_z = scale;
    return crs;
}

void add_custom_attribute_descriptors(AttributeSchema& schema,
                                       const std::set<std::string>& names) {
    for (const std::string& name : names) {
        if ((name == "normal_x" || name == "normal_y" ||
             name == "normal_z") &&
            schema.find(name) == nullptr) {
            schema.add_float64(name);
        }
    }
}

DatasetBuilderOptions make_pointcloud_builder_options(
    const ParsedPointSet& parsed,
    const std::filesystem::path& input_path,
    const std::filesystem::path& output_path,
    const PointCloudImportOptions& options,
    DetectedPointCloudFormat format) {
    DatasetBuilderOptions builder_options;
    builder_options.output_path = output_path;
    builder_options.tiles_per_axis = options.tiles_per_axis;
    builder_options.tiling_mode = options.tiling_mode;
    builder_options.max_points_per_tile = options.max_points_per_tile;
    builder_options.max_octree_depth = options.max_octree_depth;
    builder_options.layout_profile = options.layout_profile;
    builder_options.with_lod = options.with_lod;
    builder_options.with_integrity = options.with_integrity;
    builder_options.point_tile_attribute_compression =
        options.point_tile_attribute_compression;
    builder_options.stage_point_tile_payloads = true;
    builder_options.temp_dir = options.temp_dir;
    builder_options.cancellation_requested = options.cancellation_requested;
    builder_options.crs = make_import_crs(options);
    builder_options.metadata = parsed.metadata;
    builder_options.metadata.set_string("format.name", "OPX");
    builder_options.metadata.set_string("generator.name",
                                        "opx-import-pointcloud");
    builder_options.metadata.set_string("import.source_path",
                                        input_path.string());
    builder_options.metadata.set_string("import.source_format",
                                        pointcloud_format_name(format));
    if (!builder_options.metadata.has("project.name")) {
        const std::string project_name = input_path.stem().string();
        if (!project_name.empty()) {
            builder_options.metadata.set_string("project.name", project_name);
        }
    }
    builder_options.metadata.set_float64("import.coordinate_scale",
                                         options.coordinate_scale);
    if (options.epsg_code) {
        builder_options.metadata.set_uint64("import.crs.epsg",
                                            *options.epsg_code);
    }
    return builder_options;
}

void finalize_parsed_point_report(
    const ParsedPointSet& parsed,
    const std::filesystem::path& input_path,
    const PointCloudImportOptions& options,
    DetectedPointCloudFormat format,
    const DatasetBuildResult& result,
    std::vector<std::string> preflight_warnings,
    std::string streaming_status,
    std::string tile_strategy,
    PointCloudImportReport& report) {
    report.source_path = input_path;
    report.detected_format = format;
    report.point_count = result.point_count;
    if (report.declared_point_count == 0) {
        report.declared_point_count = result.point_count;
    }
    if (report.estimated_import_memory_bytes == 0) {
        report.estimated_import_memory_bytes =
            estimate_point_batch_working_memory(result.point_count);
    }
    report.imported_attributes.assign(parsed.imported_attributes.begin(),
                                      parsed.imported_attributes.end());
    report.skipped_attributes.assign(parsed.skipped_attributes.begin(),
                                     parsed.skipped_attributes.end());
    report.warnings = std::move(preflight_warnings);
    report.warnings.insert(report.warnings.end(),
                           parsed.warnings.begin(),
                           parsed.warnings.end());
    report.crs_status = options.epsg_code
        ? "EPSG:" + std::to_string(*options.epsg_code)
        : "not present; local engineering CRS used";
    report.color_status = parsed.has_color ? "imported" : "not present";
    report.intensity_status =
        parsed.has_intensity ? "imported" : "not present";
    report.scanner_setup_status =
        parsed.has_scanner_setup ? "metadata preserved" : "not present";
    report.external_dependency_status = "none";
    report.streaming_status = std::move(streaming_status);
    report.tile_strategy = std::move(tile_strategy);
    update_point_count_status(report);
    append_partial_import_warning(report);
}

DatasetBuildResult build_opx_from_parsed_points(
    ParsedPointSet parsed,
    const std::filesystem::path& input_path,
    const std::filesystem::path& output_path,
    const PointCloudImportOptions& options,
    DetectedPointCloudFormat format,
    PointCloudImportReport& report) {
    if (parsed.points.empty()) {
        throw PointCloudImportError("Point cloud import produced no points.");
    }
    std::vector<std::string> preflight_warnings = report.warnings;

    DatasetBuilderOptions builder_options = make_pointcloud_builder_options(
        parsed, input_path, output_path, options, format);

    std::vector<BuildPoint> build_points =
        convert_world_points(std::move(parsed.points),
                             builder_options.crs.coordinate_model);
    std::vector<BuildWorldPoint>().swap(parsed.points);
    DatasetBuilder builder(builder_options);
    std::set<std::string> custom_attributes;
    for (const BuildPoint& point : build_points) {
        for (const AttributeValueStream& stream : point.custom_attributes) {
            custom_attributes.insert(stream.attribute_name);
        }
    }
    if (!custom_attributes.empty()) {
        AttributeSchema schema = make_attribute_schema_for_points(build_points);
        add_custom_attribute_descriptors(schema, custom_attributes);
        builder.set_attribute_schema(std::move(schema));
    }
    builder.add_points(std::move(build_points));
    DatasetBuildResult result = builder.write();

    finalize_parsed_point_report(
        parsed,
        input_path,
        options,
        format,
        result,
        std::move(preflight_warnings),
        "line-by-line parse with in-memory tile build",
        "dataset_builder_staged_point_tile_payloads",
        report);
    return result;
}

class ScopedPointcloudTileDirectory {
public:
    ScopedPointcloudTileDirectory(
        const std::filesystem::path& output_path,
        const std::filesystem::path& requested_temp_dir) {
        std::filesystem::path base = requested_temp_dir;
        if (base.empty()) {
            base = output_path.parent_path();
        }
        if (base.empty()) {
            base = std::filesystem::temp_directory_path();
        }
        std::filesystem::create_directories(base);
        const auto stamp =
            std::chrono::steady_clock::now().time_since_epoch().count();
        for (std::uint32_t attempt = 0; attempt < 1'000U; ++attempt) {
            const std::filesystem::path candidate =
                base / ("opx-pointcloud-tiles-" + std::to_string(stamp) +
                        "-" + std::to_string(attempt));
            if (std::filesystem::create_directory(candidate)) {
                path_ = candidate;
                break;
            }
        }
        if (path_.empty()) {
            throw PointCloudImportError(
                "Failed to create a unique point cloud staging directory.");
        }
    }

    ~ScopedPointcloudTileDirectory() {
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }

    ScopedPointcloudTileDirectory(const ScopedPointcloudTileDirectory&) = delete;
    ScopedPointcloudTileDirectory& operator=(
        const ScopedPointcloudTileDirectory&) = delete;

    [[nodiscard]] const std::filesystem::path& path() const noexcept {
        return path_;
    }

private:
    std::filesystem::path path_;
};

StagedPointTilePayload write_staged_generic_point_tile(
    const std::filesystem::path& path,
    const std::vector<BuildPoint>& points,
    CompressionCodec compression) {
    AttributeSchema schema = make_attribute_schema_for_points(points);
    std::set<std::string> custom_attributes;
    for (const BuildPoint& point : points) {
        for (const AttributeValueStream& stream : point.custom_attributes) {
            custom_attributes.insert(stream.attribute_name);
        }
    }
    add_custom_attribute_descriptors(schema, custom_attributes);
    const PointTile tile = make_point_tile_for_points(points,
                                                       schema,
                                                       compression);
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        throw PointCloudImportError(
            "Failed to create staged point cloud PointTile.");
    }
    write_point_tile(output, tile);
    output.close();
    if (!output) {
        throw PointCloudImportError(
            "Failed while writing staged point cloud PointTile.");
    }
    return StagedPointTilePayload{
        path,
        tile.point_count,
        IntVector3{tile.tile_origin.x + tile.tile_bbox_min_delta.x,
                   tile.tile_origin.y + tile.tile_bbox_min_delta.y,
                   tile.tile_origin.z + tile.tile_bbox_min_delta.z},
        IntVector3{tile.tile_origin.x + tile.tile_bbox_max_delta.x,
                   tile.tile_origin.y + tile.tile_bbox_max_delta.y,
                   tile.tile_origin.z + tile.tile_bbox_max_delta.z},
        0};
}

class ChunkedPointTileStager {
public:
    ChunkedPointTileStager(const CoordinateModel& coordinate_model,
                           const PointCloudImportOptions& options,
                           const std::filesystem::path& staging_directory,
                           std::uint64_t declared_point_count)
        : coordinate_model_(coordinate_model),
          options_(options),
          staging_directory_(staging_directory),
          declared_point_count_(declared_point_count) {
        if (options.e57_chunk_size == 0) {
            throw PointCloudImportError(
                "Point cloud import chunk size must be greater than zero.");
        }
        if (options.max_points_per_tile == 0) {
            throw PointCloudImportError(
                "Point cloud max_points_per_tile must be greater than zero.");
        }
        const std::uint64_t limit =
            std::min(options.e57_chunk_size, options.max_points_per_tile);
        if (limit > static_cast<std::uint64_t>(
                        std::numeric_limits<std::size_t>::max())) {
            throw PointCloudImportError(
                "Point cloud chunk size is too large on this platform.");
        }
        batch_limit_ = static_cast<std::size_t>(limit);
        batch_.reserve(batch_limit_);
        const std::uint64_t expected_tiles =
            declared_point_count / limit +
            (declared_point_count % limit == 0 ? 0U : 1U);
        if (expected_tiles <= static_cast<std::uint64_t>(
                                  std::numeric_limits<std::size_t>::max())) {
            staged_tiles_.reserve(static_cast<std::size_t>(expected_tiles));
        }
    }

    void push(BuildWorldPoint point) {
        poll_import_cancellation(options_, point_count_);
        batch_.push_back(
            convert_world_point(std::move(point), coordinate_model_));
        ++point_count_;
        if (batch_.size() == batch_limit_) {
            flush();
        }
    }

    void finish() {
        if (!batch_.empty()) {
            flush();
        }
    }

    [[nodiscard]] std::uint64_t point_count() const noexcept {
        return point_count_;
    }

    [[nodiscard]] std::size_t tile_count() const noexcept {
        return staged_tiles_.size();
    }

    std::vector<StagedPointTilePayload> release_tiles() {
        return std::move(staged_tiles_);
    }

private:
    void flush() {
        const std::uint64_t tile_index = staged_tiles_.size() + 1U;
        staged_tiles_.push_back(write_staged_generic_point_tile(
            staging_directory_ /
                ("pointcloud-tile-" + std::to_string(tile_index) +
                 ".opxtile"),
            batch_,
            options_.point_tile_attribute_compression));
        batch_.clear();
        notify_progress(options_,
                        PointCloudImportProgressPhase::ChunkImport,
                        "Staged point cloud chunk " +
                            std::to_string(tile_index) + ".",
                        point_count_,
                        declared_point_count_,
                        0,
                        tile_index,
                        point_count_);
    }

    CoordinateModel coordinate_model_;
    const PointCloudImportOptions& options_;
    std::filesystem::path staging_directory_;
    std::uint64_t declared_point_count_ = 0;
    std::size_t batch_limit_ = 0;
    std::uint64_t point_count_ = 0;
    std::vector<BuildPoint> batch_;
    std::vector<StagedPointTilePayload> staged_tiles_;
};

struct ImportPointBounds {
    IntVector3 min;
    IntVector3 max;
    bool initialized = false;

    void add(const BuildPoint& point) noexcept {
        if (!initialized) {
            min = IntVector3{point.x, point.y, point.z};
            max = min;
            initialized = true;
            return;
        }
        min.x = std::min(min.x, point.x);
        min.y = std::min(min.y, point.y);
        min.z = std::min(min.z, point.z);
        max.x = std::max(max.x, point.x);
        max.y = std::max(max.y, point.y);
        max.z = std::max(max.z, point.z);
    }
};

std::uint64_t import_coordinate_delta(std::int64_t value,
                                      std::int64_t minimum) {
    if (value < minimum) {
        throw PointCloudImportError(
            "Point coordinate is outside spatial staging bounds.");
    }
    if (minimum < 0) {
        return static_cast<std::uint64_t>(value) +
               static_cast<std::uint64_t>(-(minimum + 1)) + 1U;
    }
    return static_cast<std::uint64_t>(value - minimum);
}

std::uint64_t import_inclusive_axis_width(std::int64_t minimum,
                                          std::int64_t maximum) {
    const std::uint64_t delta = import_coordinate_delta(maximum, minimum);
    return delta == std::numeric_limits<std::uint64_t>::max()
        ? delta
        : delta + 1U;
}

std::uint32_t import_cell_coordinate(std::int64_t value,
                                     std::int64_t minimum,
                                     std::int64_t maximum,
                                     std::uint32_t cells_per_axis) {
    if (cells_per_axis <= 1U || minimum == maximum) {
        return 0;
    }
    const std::uint64_t width = import_inclusive_axis_width(minimum, maximum);
    const std::uint64_t divisor = cells_per_axis;
    std::uint64_t cell_size = width / divisor;
    if (width % divisor != 0) {
        ++cell_size;
    }
    cell_size = std::max<std::uint64_t>(cell_size, 1U);
    const std::uint64_t delta = import_coordinate_delta(value, minimum);
    return static_cast<std::uint32_t>(std::min<std::uint64_t>(
        delta / cell_size,
        static_cast<std::uint64_t>(cells_per_axis - 1U)));
}

std::uint64_t import_cell_index(const BuildPoint& point,
                                const ImportPointBounds& bounds,
                                std::uint32_t cells_per_axis) {
    const std::uint64_t x = import_cell_coordinate(point.x,
                                                   bounds.min.x,
                                                   bounds.max.x,
                                                   cells_per_axis);
    const std::uint64_t y = import_cell_coordinate(point.y,
                                                   bounds.min.y,
                                                   bounds.max.y,
                                                   cells_per_axis);
    const std::uint64_t z = import_cell_coordinate(point.z,
                                                   bounds.min.z,
                                                   bounds.max.z,
                                                   cells_per_axis);
    const std::uint64_t axis = cells_per_axis;
    if (axis != 0 && axis >
            std::numeric_limits<std::uint64_t>::max() / axis) {
        throw PointCloudImportError(
            "Spatial staging grid dimensions overflow uint64.");
    }
    const std::uint64_t plane = axis * axis;
    if (axis != 0 && plane >
            std::numeric_limits<std::uint64_t>::max() / axis) {
        throw PointCloudImportError(
            "Spatial staging grid dimensions overflow uint64.");
    }
    return z * plane + y * axis + x;
}

std::uint32_t choose_import_spatial_grid_axis(
    const PointCloudImportOptions& options,
    std::uint64_t point_count) {
    if (options.tiling_mode == TilingMode::FixedGrid) {
        return std::max<std::uint32_t>(options.tiles_per_axis, 1U);
    }
    const std::uint64_t tile_capacity =
        std::max<std::uint64_t>(options.max_points_per_tile, 1U);
    const std::uint64_t desired_tiles =
        point_count / tile_capacity +
        (point_count % tile_capacity == 0 ? 0U : 1U);
    std::uint32_t depth_axis = 1U;
    const std::uint32_t capped_depth =
        std::min<std::uint32_t>(options.max_octree_depth, 10U);
    for (std::uint32_t depth = 0; depth < capped_depth; ++depth) {
        depth_axis *= 2U;
    }
    std::uint32_t axis = 1U;
    while (axis < depth_axis) {
        const std::uint64_t cube = static_cast<std::uint64_t>(axis) * axis *
                                   axis;
        if (cube >= std::max<std::uint64_t>(desired_tiles, 1U)) {
            break;
        }
        ++axis;
    }
    return std::max<std::uint32_t>(axis, 1U);
}

std::uint64_t import_grid_cell_count(std::uint32_t cells_per_axis) {
    const std::uint64_t axis = cells_per_axis;
    if (axis != 0 && axis >
            std::numeric_limits<std::uint64_t>::max() / axis) {
        throw PointCloudImportError(
            "Spatial staging grid dimensions overflow uint64.");
    }
    const std::uint64_t plane = axis * axis;
    if (axis != 0 && plane >
            std::numeric_limits<std::uint64_t>::max() / axis) {
        throw PointCloudImportError(
            "Spatial staging grid dimensions overflow uint64.");
    }
    return plane * axis;
}

constexpr std::uint16_t kGenericClassificationPresent = 1U << 0U;
constexpr std::uint16_t kGenericIntensityPresent = 1U << 1U;
constexpr std::uint16_t kGenericReturnNumberPresent = 1U << 2U;
constexpr std::uint16_t kGenericNumberOfReturnsPresent = 1U << 3U;
constexpr std::uint16_t kGenericScanAnglePresent = 1U << 4U;
constexpr std::uint16_t kGenericUserDataPresent = 1U << 5U;
constexpr std::uint16_t kGenericPointSourcePresent = 1U << 6U;
constexpr std::uint16_t kGenericGpsTimePresent = 1U << 7U;
constexpr std::uint16_t kGenericRedPresent = 1U << 8U;
constexpr std::uint16_t kGenericGreenPresent = 1U << 9U;
constexpr std::uint16_t kGenericBluePresent = 1U << 10U;
constexpr std::uint16_t kGenericNormalXPresent = 1U << 11U;
constexpr std::uint16_t kGenericNormalYPresent = 1U << 12U;
constexpr std::uint16_t kGenericNormalZPresent = 1U << 13U;

constexpr std::uint16_t kAllGenericStagedFlags =
    kGenericClassificationPresent | kGenericIntensityPresent |
    kGenericReturnNumberPresent | kGenericNumberOfReturnsPresent |
    kGenericScanAnglePresent | kGenericUserDataPresent |
    kGenericPointSourcePresent | kGenericGpsTimePresent |
    kGenericRedPresent | kGenericGreenPresent | kGenericBluePresent |
    kGenericNormalXPresent | kGenericNormalYPresent | kGenericNormalZPresent;
constexpr std::size_t kGenericStagedHeaderBytes =
    3U * sizeof(std::int64_t) + sizeof(std::uint16_t);
constexpr std::size_t kMaxGenericStagedPointBytes = 80U;

class GenericStagedRecordWriter {
public:
    void append_u8(std::uint8_t value) {
        bytes_[size_++] = value;
    }

    void append_u16(std::uint16_t value) {
        bytes_[size_++] = static_cast<std::uint8_t>(value & 0xffU);
        bytes_[size_++] =
            static_cast<std::uint8_t>((value >> 8U) & 0xffU);
    }

    void append_u64(std::uint64_t value) {
        for (std::size_t i = 0; i < sizeof(value); ++i) {
            bytes_[size_++] =
                static_cast<std::uint8_t>((value >> (i * 8U)) & 0xffU);
        }
    }

    void append_i64(std::int64_t value) {
        append_u64(std::bit_cast<std::uint64_t>(value));
    }

    void append_f64(double value) {
        append_u64(std::bit_cast<std::uint64_t>(value));
    }

    void write(std::ostream& output) const {
        io::write_bytes(output, bytes_.data(), size_);
    }

    [[nodiscard]] std::size_t size() const noexcept {
        return size_;
    }

private:
    std::array<std::uint8_t, kMaxGenericStagedPointBytes> bytes_{};
    std::size_t size_ = 0;
};

std::uint8_t consume_generic_u8(
    const std::array<std::uint8_t, kMaxGenericStagedPointBytes>& bytes,
    std::size_t& offset) {
    return bytes[offset++];
}

std::uint16_t consume_generic_u16(
    const std::array<std::uint8_t, kMaxGenericStagedPointBytes>& bytes,
    std::size_t& offset) {
    const std::uint16_t value =
        static_cast<std::uint16_t>(bytes[offset]) |
        (static_cast<std::uint16_t>(bytes[offset + 1U]) << 8U);
    offset += sizeof(value);
    return value;
}

std::uint64_t consume_generic_u64(
    const std::array<std::uint8_t, kMaxGenericStagedPointBytes>& bytes,
    std::size_t& offset) {
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < sizeof(value); ++i) {
        value |= static_cast<std::uint64_t>(bytes[offset++]) << (i * 8U);
    }
    return value;
}

std::size_t generic_staged_tail_size(std::uint16_t flags) {
    if ((flags & ~kAllGenericStagedFlags) != 0U) {
        throw PointCloudImportError(
            "Staged point cloud record contains unsupported flags.");
    }
    std::size_t size = 0;
    size += (flags & kGenericClassificationPresent) != 0U ? 1U : 0U;
    size += (flags & kGenericIntensityPresent) != 0U ? 2U : 0U;
    size += (flags & kGenericReturnNumberPresent) != 0U ? 1U : 0U;
    size += (flags & kGenericNumberOfReturnsPresent) != 0U ? 1U : 0U;
    size += (flags & kGenericScanAnglePresent) != 0U ? 1U : 0U;
    size += (flags & kGenericUserDataPresent) != 0U ? 1U : 0U;
    size += (flags & kGenericPointSourcePresent) != 0U ? 2U : 0U;
    size += (flags & kGenericGpsTimePresent) != 0U ? 8U : 0U;
    size += (flags & kGenericRedPresent) != 0U ? 2U : 0U;
    size += (flags & kGenericGreenPresent) != 0U ? 2U : 0U;
    size += (flags & kGenericBluePresent) != 0U ? 2U : 0U;
    size += (flags & kGenericNormalXPresent) != 0U ? 8U : 0U;
    size += (flags & kGenericNormalYPresent) != 0U ? 8U : 0U;
    size += (flags & kGenericNormalZPresent) != 0U ? 8U : 0U;
    return size;
}

void write_staged_generic_point(std::ostream& output,
                                const BuildPoint& point) {
    const AttributeValueStream* normal_x = nullptr;
    const AttributeValueStream* normal_y = nullptr;
    const AttributeValueStream* normal_z = nullptr;
    for (const AttributeValueStream& stream : point.custom_attributes) {
        if (stream.component_index != 0 || stream.float_values.empty()) {
            continue;
        }
        if (stream.attribute_name == "normal_x") {
            normal_x = &stream;
        } else if (stream.attribute_name == "normal_y") {
            normal_y = &stream;
        } else if (stream.attribute_name == "normal_z") {
            normal_z = &stream;
        }
    }
    std::uint16_t flags = 0;
    flags |= point.classification ? kGenericClassificationPresent : 0U;
    flags |= point.intensity ? kGenericIntensityPresent : 0U;
    flags |= point.return_number ? kGenericReturnNumberPresent : 0U;
    flags |= point.number_of_returns ? kGenericNumberOfReturnsPresent : 0U;
    flags |= point.scan_angle_rank ? kGenericScanAnglePresent : 0U;
    flags |= point.user_data ? kGenericUserDataPresent : 0U;
    flags |= point.point_source_id ? kGenericPointSourcePresent : 0U;
    flags |= point.gps_time ? kGenericGpsTimePresent : 0U;
    flags |= point.red ? kGenericRedPresent : 0U;
    flags |= point.green ? kGenericGreenPresent : 0U;
    flags |= point.blue ? kGenericBluePresent : 0U;
    flags |= normal_x ? kGenericNormalXPresent : 0U;
    flags |= normal_y ? kGenericNormalYPresent : 0U;
    flags |= normal_z ? kGenericNormalZPresent : 0U;

    GenericStagedRecordWriter record;
    record.append_i64(point.x);
    record.append_i64(point.y);
    record.append_i64(point.z);
    record.append_u16(flags);
    if (point.classification) {
        record.append_u8(*point.classification);
    }
    if (point.intensity) {
        record.append_u16(*point.intensity);
    }
    if (point.return_number) {
        record.append_u8(*point.return_number);
    }
    if (point.number_of_returns) {
        record.append_u8(*point.number_of_returns);
    }
    if (point.scan_angle_rank) {
        record.append_u8(static_cast<std::uint8_t>(
            static_cast<std::int16_t>(*point.scan_angle_rank) + 128));
    }
    if (point.user_data) {
        record.append_u8(*point.user_data);
    }
    if (point.point_source_id) {
        record.append_u16(*point.point_source_id);
    }
    if (point.gps_time) {
        record.append_f64(*point.gps_time);
    }
    if (point.red) {
        record.append_u16(*point.red);
    }
    if (point.green) {
        record.append_u16(*point.green);
    }
    if (point.blue) {
        record.append_u16(*point.blue);
    }
    if (normal_x) {
        record.append_f64(normal_x->float_values.front());
    }
    if (normal_y) {
        record.append_f64(normal_y->float_values.front());
    }
    if (normal_z) {
        record.append_f64(normal_z->float_values.front());
    }
    if (record.size() !=
        kGenericStagedHeaderBytes + generic_staged_tail_size(flags)) {
        throw PointCloudImportError(
            "Staged point cloud record size did not match its flags.");
    }
    // This temporary variable-length record is explicitly little-endian and
    // remains byte-compatible with the previous field-by-field writer.
    record.write(output);
}

AttributeValueStream make_staged_normal(const char* name, double value) {
    AttributeValueStream stream;
    stream.attribute_name = name;
    stream.type = AttributeType::Float64;
    stream.float_values.push_back(value);
    return stream;
}

BuildPoint read_staged_generic_point(std::istream& input) {
    std::array<std::uint8_t, kMaxGenericStagedPointBytes> bytes{};
    io::read_bytes(input, bytes.data(), kGenericStagedHeaderBytes);
    std::size_t offset = 0;
    BuildPoint point;
    point.x = std::bit_cast<std::int64_t>(consume_generic_u64(bytes, offset));
    point.y = std::bit_cast<std::int64_t>(consume_generic_u64(bytes, offset));
    point.z = std::bit_cast<std::int64_t>(consume_generic_u64(bytes, offset));
    const std::uint16_t flags = consume_generic_u16(bytes, offset);
    const std::size_t tail_size = generic_staged_tail_size(flags);
    if (tail_size > bytes.size() - kGenericStagedHeaderBytes) {
        throw PointCloudImportError(
            "Staged point cloud record is too large.");
    }
    io::read_bytes(input,
                   bytes.data() + kGenericStagedHeaderBytes,
                   tail_size);
    if ((flags & kGenericClassificationPresent) != 0) {
        point.classification = consume_generic_u8(bytes, offset);
    }
    if ((flags & kGenericIntensityPresent) != 0) {
        point.intensity = consume_generic_u16(bytes, offset);
    }
    if ((flags & kGenericReturnNumberPresent) != 0) {
        point.return_number = consume_generic_u8(bytes, offset);
    }
    if ((flags & kGenericNumberOfReturnsPresent) != 0) {
        point.number_of_returns = consume_generic_u8(bytes, offset);
    }
    if ((flags & kGenericScanAnglePresent) != 0) {
        point.scan_angle_rank = static_cast<std::int8_t>(
            static_cast<std::int16_t>(consume_generic_u8(bytes, offset)) - 128);
    }
    if ((flags & kGenericUserDataPresent) != 0) {
        point.user_data = consume_generic_u8(bytes, offset);
    }
    if ((flags & kGenericPointSourcePresent) != 0) {
        point.point_source_id = consume_generic_u16(bytes, offset);
    }
    if ((flags & kGenericGpsTimePresent) != 0) {
        point.gps_time =
            std::bit_cast<double>(consume_generic_u64(bytes, offset));
    }
    if ((flags & kGenericRedPresent) != 0) {
        point.red = consume_generic_u16(bytes, offset);
    }
    if ((flags & kGenericGreenPresent) != 0) {
        point.green = consume_generic_u16(bytes, offset);
    }
    if ((flags & kGenericBluePresent) != 0) {
        point.blue = consume_generic_u16(bytes, offset);
    }
    if ((flags & kGenericNormalXPresent) != 0) {
        point.custom_attributes.push_back(
            make_staged_normal(
                "normal_x",
                std::bit_cast<double>(consume_generic_u64(bytes, offset))));
    }
    if ((flags & kGenericNormalYPresent) != 0) {
        point.custom_attributes.push_back(
            make_staged_normal(
                "normal_y",
                std::bit_cast<double>(consume_generic_u64(bytes, offset))));
    }
    if ((flags & kGenericNormalZPresent) != 0) {
        point.custom_attributes.push_back(
            make_staged_normal(
                "normal_z",
                std::bit_cast<double>(consume_generic_u64(bytes, offset))));
    }
    if (offset != kGenericStagedHeaderBytes + tail_size) {
        throw PointCloudImportError(
            "Staged point cloud record size did not match its flags.");
    }
    return point;
}

struct GenericSpatialCell {
    std::filesystem::path path;
    std::uint64_t point_count = 0;
};

class SpatialPointTileStager {
public:
    SpatialPointTileStager(const CoordinateModel& coordinate_model,
                           const PointCloudImportOptions& options,
                           std::filesystem::path staging_directory,
                           std::uint64_t declared_point_count,
                           ImportPointBounds bounds,
                           std::uint32_t cells_per_axis)
        : coordinate_model_(coordinate_model),
          options_(options),
          staging_directory_(std::move(staging_directory)),
          declared_point_count_(declared_point_count),
          bounds_(bounds),
          cells_per_axis_(cells_per_axis) {
        if (!bounds_.initialized) {
            throw PointCloudImportError(
                "Cannot spatially stage a point cloud without bounds.");
        }
        const std::uint64_t limit =
            std::min(options_.e57_chunk_size,
                     options_.max_points_per_tile);
        if (limit == 0 ||
            limit > static_cast<std::uint64_t>(
                        std::numeric_limits<std::size_t>::max())) {
            throw PointCloudImportError(
                "Point cloud spatial staging chunk size is invalid.");
        }
        batch_limit_ = static_cast<std::size_t>(limit);
    }

    void push(BuildWorldPoint point) {
        poll_import_cancellation(options_, point_count_);
        BuildPoint converted =
            convert_world_point(std::move(point), coordinate_model_);
        const std::uint64_t cell =
            import_cell_index(converted, bounds_, cells_per_axis_);
        buckets_[cell].push_back(std::move(converted));
        ++buffered_points_;
        ++point_count_;
        if (buffered_points_ >= batch_limit_) {
            flush_buckets();
        }
    }

    void finish() {
        flush_buckets();
        materialize_tiles();
    }

    [[nodiscard]] std::uint64_t point_count() const noexcept {
        return point_count_;
    }

    [[nodiscard]] std::uint64_t non_empty_cell_count() const noexcept {
        return non_empty_cell_count_;
    }

    [[nodiscard]] std::size_t tile_count() const noexcept {
        return staged_tiles_.size();
    }

    std::vector<StagedPointTilePayload> release_tiles() {
        return std::move(staged_tiles_);
    }

private:
    struct OpenCellOutput {
        // The buffer must outlive the stream; members are destroyed in reverse
        // declaration order after the stream has flushed.
        std::vector<char> buffer;
        std::ofstream stream;
        std::uint64_t last_used = 0;
    };

    static void close_cell_output(std::ofstream& stream) {
        stream.flush();
        if (!stream) {
            throw PointCloudImportError(
                "Failed to flush staged point cloud spatial cell.");
        }
        stream.close();
    }

    std::ofstream& cell_output(std::uint64_t cell_index,
                               GenericSpatialCell& cell) {
        auto found = open_outputs_.find(cell_index);
        if (found != open_outputs_.end()) {
            found->second.last_used = ++output_access_counter_;
            return found->second.stream;
        }
        if (open_outputs_.size() >= kMaxOpenCellOutputs) {
            const auto oldest = std::min_element(
                open_outputs_.begin(),
                open_outputs_.end(),
                [](const auto& left, const auto& right) {
                    return left.second.last_used < right.second.last_used;
                });
            close_cell_output(oldest->second.stream);
            open_outputs_.erase(oldest);
        }
        OpenCellOutput output;
        output.buffer.resize(kCellStreamBufferBytes);
        output.stream.rdbuf()->pubsetbuf(
            output.buffer.data(),
            static_cast<std::streamsize>(output.buffer.size()));
        output.stream.open(cell.path, std::ios::binary | std::ios::app);
        if (!output.stream) {
            throw PointCloudImportError(
                "Failed to open staged point cloud spatial cell.");
        }
        output.last_used = ++output_access_counter_;
        const auto inserted = open_outputs_.emplace(
            cell_index, std::move(output));
        return inserted.first->second.stream;
    }

    void close_cell_outputs() {
        for (auto& [cell_index, output] : open_outputs_) {
            (void)cell_index;
            close_cell_output(output.stream);
        }
        open_outputs_.clear();
    }

    void flush_buckets() {
        if (buffered_points_ == 0) {
            return;
        }
        for (auto& [cell_index, points] : buckets_) {
            GenericSpatialCell& cell = cells_[cell_index];
            if (cell.path.empty()) {
                cell.path = staging_directory_ /
                    ("pointcloud-cell-" + std::to_string(cell_index) +
                     ".opxpoints");
            }
            std::ofstream& output = cell_output(cell_index, cell);
            for (const BuildPoint& point : points) {
                write_staged_generic_point(output, point);
            }
            if (!output) {
                throw PointCloudImportError(
                    "Failed to write staged point cloud spatial cell.");
            }
            cell.point_count += static_cast<std::uint64_t>(points.size());
        }
        buckets_.clear();
        buffered_points_ = 0;
        notify_progress(options_,
                        PointCloudImportProgressPhase::ChunkImport,
                        "Spatially staged point cloud batch.",
                        point_count_,
                        declared_point_count_,
                        0,
                        0,
                        point_count_);
    }

    void materialize_tiles() {
        close_cell_outputs();
        non_empty_cell_count_ = static_cast<std::uint64_t>(cells_.size());
        const std::uint64_t tile_limit =
            std::max<std::uint64_t>(options_.max_points_per_tile, 1U);
        if (tile_limit > static_cast<std::uint64_t>(
                             std::numeric_limits<std::size_t>::max())) {
            throw PointCloudImportError(
                "Point cloud tile size is too large on this platform.");
        }
        for (const auto& [cell_index, cell] : cells_) {
            (void)cell_index;
            poll_import_cancellation(options_, staged_tiles_.size(), true);
            std::vector<char> input_buffer(kCellStreamBufferBytes);
            std::ifstream input;
            input.rdbuf()->pubsetbuf(
                input_buffer.data(),
                static_cast<std::streamsize>(input_buffer.size()));
            input.open(cell.path, std::ios::binary);
            if (!input) {
                throw PointCloudImportError(
                    "Failed to read staged point cloud spatial cell.");
            }
            std::uint64_t remaining = cell.point_count;
            while (remaining != 0) {
                const std::uint64_t take = std::min(remaining, tile_limit);
                std::vector<BuildPoint> points;
                points.reserve(static_cast<std::size_t>(take));
                for (std::uint64_t i = 0; i < take; ++i) {
                    points.push_back(read_staged_generic_point(input));
                }
                const std::uint64_t tile_index = staged_tiles_.size() + 1U;
                staged_tiles_.push_back(write_staged_generic_point_tile(
                    staging_directory_ /
                        ("pointcloud-tile-" + std::to_string(tile_index) +
                         ".opxtile"),
                    points,
                    options_.point_tile_attribute_compression));
                remaining -= take;
            }
            input.close();
            std::error_code ignored;
            std::filesystem::remove(cell.path, ignored);
        }
        notify_progress(options_,
                        PointCloudImportProgressPhase::TileWrite,
                        "Materialized spatial point cloud PointTiles.",
                        point_count_,
                        declared_point_count_,
                        0,
                        staged_tiles_.size(),
                        point_count_);
    }

    CoordinateModel coordinate_model_;
    const PointCloudImportOptions& options_;
    std::filesystem::path staging_directory_;
    std::uint64_t declared_point_count_ = 0;
    ImportPointBounds bounds_;
    std::uint32_t cells_per_axis_ = 1;
    std::size_t batch_limit_ = 0;
    std::size_t buffered_points_ = 0;
    std::uint64_t point_count_ = 0;
    std::uint64_t non_empty_cell_count_ = 0;
    std::map<std::uint64_t, std::vector<BuildPoint>> buckets_;
    std::map<std::uint64_t, GenericSpatialCell> cells_;
    static constexpr std::size_t kMaxOpenCellOutputs = 64U;
    static constexpr std::size_t kCellStreamBufferBytes = 64U * 1024U;
    std::uint64_t output_access_counter_ = 0;
    std::map<std::uint64_t, OpenCellOutput> open_outputs_;
    std::vector<StagedPointTilePayload> staged_tiles_;
};

std::uint64_t estimate_generic_staging_storage_bytes(
    std::uint64_t point_count,
    bool spatial_partitioning = false) noexcept {
    const std::uint64_t approximate_bytes_per_point =
        spatial_partitioning ? 144U : 64U;
    if (point_count > std::numeric_limits<std::uint64_t>::max() /
                          approximate_bytes_per_point) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return point_count * approximate_bytes_per_point;
}

DatasetBuildResult build_opx_from_staged_generic_points(
    ParsedPointSet parsed,
    std::vector<StagedPointTilePayload>&& staged_tiles,
    const std::filesystem::path& input_path,
    const std::filesystem::path& output_path,
    const PointCloudImportOptions& options,
    DetectedPointCloudFormat format,
    PointCloudImportReport& report) {
    if (staged_tiles.empty()) {
        throw PointCloudImportError("Point cloud import produced no points.");
    }
    std::vector<std::string> preflight_warnings = report.warnings;
    DatasetBuilder builder(make_pointcloud_builder_options(
        parsed, input_path, output_path, options, format));
    for (StagedPointTilePayload& tile : staged_tiles) {
        builder.add_staged_point_tile(std::move(tile));
    }
    const DatasetBuildResult result = builder.write();
    report.chunk_size = options.e57_chunk_size;
    report.estimated_chunk_memory_bytes =
        estimate_point_batch_working_memory(
            std::min<std::uint64_t>(options.e57_chunk_size,
                                    options.max_points_per_tile));
    report.estimated_import_memory_bytes =
        report.estimated_chunk_memory_bytes;
    const bool spatial_partitioning =
        report.tile_strategy == "external_spatial_grid";
    report.estimated_temp_storage_bytes =
        estimate_generic_staging_storage_bytes(result.point_count,
                                                spatial_partitioning);
    report.point_tile_chunk_count = result.point_tile_descriptors.size();
    finalize_parsed_point_report(
        parsed,
        input_path,
        options,
        format,
        result,
        std::move(preflight_warnings),
        pointcloud_format_name(format) + " chunked staged PointTiles",
        spatial_partitioning ? "external_spatial_grid"
                             : "sequential_chunks",
        report);
    if (!spatial_partitioning) {
        report.warnings.push_back(
            pointcloud_format_name(format) +
            " bounded-memory import created source-order PointTile chunks "
            "because the requested fixed grid has one cell per axis.");
    }
    return result;
}

ParsedPointSet read_tabular_points(const std::filesystem::path& path,
                                   const PointCloudImportOptions& options,
                                   DetectedPointCloudFormat format,
                                   const WorldPointSink* sink = nullptr,
                                   bool positions_only = false) {
    std::ifstream input(path);
    if (!input) {
        throw PointCloudImportError("Failed to open point cloud file: " +
                                    path.string());
    }

    ParsedPointSet parsed;
    parsed.metadata.set_string("import.reader", "tabular-text");
    std::vector<std::string> columns =
        normalize_columns(options.columns);
    std::string line;
    std::vector<std::string_view> tokens;
    tokens.reserve(16);
    std::uint64_t line_number = 0;
    bool columns_initialized = !columns.empty();
    std::optional<TabularParsePlan> parse_plan;
    if (columns_initialized) {
        parse_plan = make_tabular_parse_plan(columns);
    }
    while (std::getline(input, line)) {
        ++line_number;
        poll_import_cancellation(options, line_number);
        const std::string_view trimmed = trim_view(line);
        if (trimmed.empty()) {
            continue;
        }
        split_line_views(trimmed, options.delimiter, tokens);
        if (tokens.empty()) {
            continue;
        }
        if (!columns_initialized) {
            if (options.has_header || has_alpha_token(tokens)) {
                columns = normalize_columns(tokens);
                columns_initialized = true;
                parse_plan = make_tabular_parse_plan(columns);
                continue;
            }
            columns = default_columns_for_token_count(tokens.size());
            columns_initialized = true;
            parse_plan = make_tabular_parse_plan(columns);
        } else if (options.has_header && parsed.points.empty() &&
                   line_number == 1) {
            continue;
        }

        if (auto point = parse_tabular_point(columns,
                                             *parse_plan,
                                             tokens,
                                             options,
                                             parsed,
                                             line_number,
                                             positions_only)) {
            emit_world_point(parsed, std::move(*point), sink);
        }
    }

    parsed.metadata.set_string("import.text_format",
                               pointcloud_format_name(format));
    parsed.metadata.set_uint64("import.malformed_row_warnings",
                               parsed.malformed_row_count);
    return parsed;
}

ParsedPointSet read_pts_points(const std::filesystem::path& path,
                               const PointCloudImportOptions& options,
                               const WorldPointSink* sink = nullptr,
                               bool positions_only = false) {
    std::ifstream input(path);
    if (!input) {
        throw PointCloudImportError("Failed to open PTS file: " +
                                    path.string());
    }

    ParsedPointSet parsed;
    parsed.metadata.set_string("import.reader", "pts");
    std::string line;
    std::vector<std::string_view> tokens;
    tokens.reserve(16);
    std::vector<std::string> columns;
    std::optional<TabularParsePlan> parse_plan;
    std::size_t column_token_count = 0;
    std::uint64_t line_number = 0;
    std::uint64_t scan_count = 0;
    std::uint64_t expected_remaining = 0;
    while (std::getline(input, line)) {
        ++line_number;
        poll_import_cancellation(options, line_number);
        const std::string_view trimmed = trim_view(line);
        if (trimmed.empty()) {
            continue;
        }
        split_line_views(trimmed, PointCloudTextDelimiter::Space, tokens);
        if (tokens.empty()) {
            continue;
        }
        if (expected_remaining == 0 && tokens.size() == 1) {
            expected_remaining = parse_u64_token(tokens[0],
                                                 "PTS scan point count");
            ++scan_count;
            continue;
        }
        if (expected_remaining == 0) {
            handle_malformed_row(options, parsed, line_number,
                                 "point appears outside a PTS scan block");
            continue;
        }

        if (column_token_count != tokens.size()) {
            columns = default_columns_for_token_count(tokens.size());
            parse_plan = make_tabular_parse_plan(columns);
            column_token_count = tokens.size();
        }
        if (auto point = parse_tabular_point(columns,
                                             *parse_plan,
                                             tokens,
                                             options,
                                             parsed,
                                             line_number,
                                             positions_only)) {
            emit_world_point(parsed, std::move(*point), sink);
        }
        --expected_remaining;
    }
    if (expected_remaining != 0) {
        parsed.warnings.push_back(
            "PTS scan point count exceeded available point rows.");
    }
    parsed.has_scanner_setup = scan_count != 0;
    parsed.metadata.set_uint64("pts.scan_count", scan_count);
    return parsed;
}

ParsedPointSet read_ptx_points(const std::filesystem::path& path,
                               const PointCloudImportOptions& options,
                               const WorldPointSink* sink = nullptr,
                               bool positions_only = false) {
    std::ifstream input(path);
    if (!input) {
        throw PointCloudImportError("Failed to open PTX file: " +
                                    path.string());
    }

    ParsedPointSet parsed;
    parsed.metadata.set_string("import.reader", "ptx");
    std::string line;
    auto read_required_line = [&](const std::string& field) {
        if (!std::getline(input, line)) {
            throw PointCloudImportError("Truncated PTX header while reading " +
                                        field + ".");
        }
        return trim_copy(line);
    };

    const std::uint64_t columns =
        parse_u64_token(read_required_line("columns"), "PTX columns");
    const std::uint64_t rows =
        parse_u64_token(read_required_line("rows"), "PTX rows");
    parsed.metadata.set_uint64("ptx.columns", columns);
    parsed.metadata.set_uint64("ptx.rows", rows);
    for (int i = 0; i < 8; ++i) {
        const std::string header_line =
            read_required_line("scanner transform");
        parsed.metadata.set_string("ptx.header." + std::to_string(i),
                                   header_line);
    }

    const std::uint64_t expected = columns * rows;
    std::uint64_t skipped_invalid = 0;
    std::vector<std::string_view> tokens;
    tokens.reserve(16);
    std::vector<std::string> columns_for_row;
    std::optional<TabularParsePlan> parse_plan;
    std::size_t column_token_count = 0;
    for (std::uint64_t i = 0; i < expected && std::getline(input, line); ++i) {
        poll_import_cancellation(options, i);
        const std::uint64_t line_number = 13 + i;
        split_line_views(line, PointCloudTextDelimiter::Space, tokens);
        if (tokens.size() < 3) {
            handle_malformed_row(options, parsed, line_number,
                                 "PTX point row has fewer than 3 columns");
            continue;
        }
        if (column_token_count != tokens.size()) {
            columns_for_row = default_columns_for_token_count(tokens.size());
            parse_plan = make_tabular_parse_plan(columns_for_row);
            column_token_count = tokens.size();
        }
        try {
            const double x = parse_double_token(tokens[0], "x");
            const double y = parse_double_token(tokens[1], "y");
            const double z = parse_double_token(tokens[2], "z");
            const double intensity = tokens.size() >= 4
                ? parse_double_token(tokens[3], "intensity")
                : 1.0;
            if (x == 0.0 && y == 0.0 && z == 0.0 && intensity == 0.0) {
                ++skipped_invalid;
                continue;
            }
        } catch (const PointCloudImportError&) {
            // Let the normal parser turn this into a row warning.
        }
        if (auto point = parse_tabular_point(columns_for_row,
                                             *parse_plan,
                                             tokens,
                                             options,
                                             parsed,
                                             line_number,
                                             positions_only)) {
            emit_world_point(parsed, std::move(*point), sink);
        }
    }
    if (skipped_invalid != 0) {
        parsed.warnings.push_back("Skipped " + std::to_string(skipped_invalid) +
                                  " PTX invalid grid points.");
    }
    parsed.has_scanner_setup = true;
    parsed.metadata.set_uint64("ptx.skipped_invalid_points", skipped_invalid);
    return parsed;
}

enum class PlyStorageFormat {
    Ascii,
    BinaryLittleEndian,
    BinaryBigEndian
};

enum class PlyScalarType {
    Int8,
    UInt8,
    Int16,
    UInt16,
    Int32,
    UInt32,
    Float32,
    Float64
};

struct PlyProperty {
    std::string name;
    PlyScalarType type = PlyScalarType::Float32;
    bool is_list = false;
    PlyScalarType list_count_type = PlyScalarType::UInt8;
    PlyScalarType list_value_type = PlyScalarType::Float32;
};

struct PlyElement {
    std::string name;
    std::uint64_t count = 0;
    std::vector<PlyProperty> properties;
};

PlyScalarType parse_ply_scalar_type(const std::string& value) {
    const std::string type = lower_copy(value);
    if (type == "char" || type == "int8") {
        return PlyScalarType::Int8;
    }
    if (type == "uchar" || type == "uint8" || type == "uint8_t") {
        return PlyScalarType::UInt8;
    }
    if (type == "short" || type == "int16") {
        return PlyScalarType::Int16;
    }
    if (type == "ushort" || type == "uint16") {
        return PlyScalarType::UInt16;
    }
    if (type == "int" || type == "int32") {
        return PlyScalarType::Int32;
    }
    if (type == "uint" || type == "uint32") {
        return PlyScalarType::UInt32;
    }
    if (type == "float" || type == "float32") {
        return PlyScalarType::Float32;
    }
    if (type == "double" || type == "float64") {
        return PlyScalarType::Float64;
    }
    throw PointCloudImportError("Unsupported PLY property type: " + value +
                                ".");
}

std::uint64_t ply_scalar_size(PlyScalarType type) noexcept {
    switch (type) {
    case PlyScalarType::Int8:
    case PlyScalarType::UInt8:
        return 1;
    case PlyScalarType::Int16:
    case PlyScalarType::UInt16:
        return 2;
    case PlyScalarType::Int32:
    case PlyScalarType::UInt32:
    case PlyScalarType::Float32:
        return 4;
    case PlyScalarType::Float64:
        return 8;
    }
    return 0;
}

void read_exact(std::istream& input,
                char* output,
                std::size_t byte_count,
                const std::string& context) {
    input.read(output, static_cast<std::streamsize>(byte_count));
    if (input.gcount() != static_cast<std::streamsize>(byte_count)) {
        throw PointCloudImportError("Truncated PLY payload while reading " +
                                    context + ".");
    }
}

std::uint64_t read_unsigned_integer(const unsigned char* bytes,
                                    std::size_t byte_count,
                                    bool big_endian) noexcept {
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < byte_count; ++i) {
        const std::size_t index = big_endian ? i : byte_count - 1U - i;
        value = (value << 8U) | static_cast<std::uint64_t>(bytes[index]);
    }
    return value;
}

std::int64_t sign_extend(std::uint64_t value, std::size_t byte_count) noexcept {
    const std::uint64_t sign_bit =
        static_cast<std::uint64_t>(1) << (byte_count * 8U - 1U);
    if ((value & sign_bit) == 0U) {
        return static_cast<std::int64_t>(value);
    }
    const std::uint64_t mask =
        ~std::uint64_t{0} << (byte_count * 8U);
    return static_cast<std::int64_t>(value | mask);
}

double decode_binary_ply_scalar(const unsigned char* bytes,
                                PlyScalarType type,
                                bool big_endian) noexcept {
    const std::size_t byte_count =
        static_cast<std::size_t>(ply_scalar_size(type));
    const std::uint64_t raw =
        read_unsigned_integer(bytes, byte_count, big_endian);
    switch (type) {
    case PlyScalarType::Int8:
    case PlyScalarType::Int16:
    case PlyScalarType::Int32:
        return static_cast<double>(sign_extend(raw, byte_count));
    case PlyScalarType::UInt8:
    case PlyScalarType::UInt16:
    case PlyScalarType::UInt32:
        return static_cast<double>(raw);
    case PlyScalarType::Float32:
        return static_cast<double>(
            std::bit_cast<float>(static_cast<std::uint32_t>(raw)));
    case PlyScalarType::Float64:
        return std::bit_cast<double>(raw);
    }
    return 0.0;
}

double read_binary_ply_scalar(std::istream& input,
                              PlyScalarType type,
                              bool big_endian,
                              const std::string& context) {
    std::array<unsigned char, 8> bytes{};
    const std::size_t byte_count =
        static_cast<std::size_t>(ply_scalar_size(type));
    read_exact(input,
               reinterpret_cast<char*>(bytes.data()),
               byte_count,
               context);
    return decode_binary_ply_scalar(bytes.data(), type, big_endian);
}

std::uint64_t read_binary_ply_count(std::istream& input,
                                    PlyScalarType type,
                                    bool big_endian,
                                    const std::string& context) {
    const double value = read_binary_ply_scalar(input, type, big_endian,
                                                context);
    if (value < 0.0 ||
        value > static_cast<double>(std::numeric_limits<std::uint64_t>::max())) {
        throw PointCloudImportError("PLY list count is out of range.");
    }
    return static_cast<std::uint64_t>(value);
}

void skip_binary_ply_property(std::istream& input,
                              const PlyProperty& property,
                              bool big_endian,
                              const std::string& context) {
    if (!property.is_list) {
        std::array<char, 8> discard{};
        read_exact(input,
                   discard.data(),
                   static_cast<std::size_t>(ply_scalar_size(property.type)),
                   context);
        return;
    }
    const std::uint64_t count =
        read_binary_ply_count(input,
                              property.list_count_type,
                              big_endian,
                              context + " list count");
    std::array<char, 256> discard{};
    std::uint64_t bytes_remaining =
        count * ply_scalar_size(property.list_value_type);
    while (bytes_remaining != 0U) {
        const std::size_t chunk =
            static_cast<std::size_t>(std::min<std::uint64_t>(
                bytes_remaining, discard.size()));
        read_exact(input, discard.data(), chunk, context);
        bytes_remaining -= chunk;
    }
}

void skip_ascii_ply_element(std::istream& input, std::uint64_t count) {
    std::string line;
    for (std::uint64_t i = 0; i < count; ++i) {
        if (!std::getline(input, line)) {
            throw PointCloudImportError(
                "Truncated ASCII PLY payload while skipping an element.");
        }
    }
}

void validate_ply_vertex_properties(
    const std::vector<PlyProperty>& properties) {
    std::vector<std::string> names;
    names.reserve(properties.size());
    for (const PlyProperty& property : properties) {
        if (property.is_list) {
            throw PointCloudImportError(
                "PLY vertex list properties are not supported.");
        }
        names.push_back(property.name);
    }
    if (std::find(names.begin(), names.end(), "x") == names.end() ||
        std::find(names.begin(), names.end(), "y") == names.end() ||
        std::find(names.begin(), names.end(), "z") == names.end()) {
        throw PointCloudImportError(
            "PLY vertex element requires x, y, and z properties.");
    }
}

void read_ascii_ply_vertices(std::istream& input,
                             const std::vector<PlyProperty>& properties,
                             std::uint64_t vertex_count,
                             const PointCloudImportOptions& options,
                             ParsedPointSet& parsed,
                             const WorldPointSink* sink,
                             bool positions_only) {
    std::vector<std::string> property_names;
    property_names.reserve(properties.size());
    for (const PlyProperty& property : properties) {
        property_names.push_back(property.name);
    }
    TabularParsePlan parse_plan = make_tabular_parse_plan(property_names);
    std::string line;
    std::vector<std::string_view> tokens;
    tokens.reserve(properties.size());
    for (std::uint64_t i = 0; i < vertex_count; ++i) {
        poll_import_cancellation(options, i);
        if (!std::getline(input, line)) {
            throw PointCloudImportError(
                "Truncated ASCII PLY payload while reading vertices.");
        }
        split_line_views(line, PointCloudTextDelimiter::Space, tokens);
        if (auto point = parse_tabular_point(property_names,
                                             parse_plan,
                                             tokens,
                                             options,
                                             parsed,
                                             i + 1,
                                             positions_only)) {
            emit_world_point(parsed, std::move(*point), sink);
        }
    }
}

void read_binary_ply_vertices(std::istream& input,
                              const std::vector<PlyProperty>& properties,
                              std::uint64_t vertex_count,
                              bool big_endian,
                              const PointCloudImportOptions& options,
                              ParsedPointSet& parsed,
                              const WorldPointSink* sink,
                              bool positions_only) {
    std::vector<std::string> property_names;
    std::vector<std::size_t> property_offsets;
    property_names.reserve(properties.size());
    property_offsets.reserve(properties.size());
    std::size_t record_size = 0;
    for (const PlyProperty& property : properties) {
        property_names.push_back(property.name);
        property_offsets.push_back(record_size);
        const std::size_t property_size =
            static_cast<std::size_t>(ply_scalar_size(property.type));
        if (property_size >
            std::numeric_limits<std::size_t>::max() - record_size) {
            throw PointCloudImportError(
                "PLY binary vertex record size exceeds size_t.");
        }
        record_size += property_size;
    }
    if (record_size == 0) {
        throw PointCloudImportError("PLY binary vertex record is empty.");
    }
    TabularParsePlan parse_plan = make_tabular_parse_plan(property_names);
    constexpr std::size_t kReadChunkBytes = 1024U * 1024U;
    const std::size_t records_per_chunk =
        std::max<std::size_t>(1U, kReadChunkBytes / record_size);
    std::vector<unsigned char> bytes;
    std::uint64_t first_record = 0;
    while (first_record < vertex_count) {
        const std::size_t record_count = static_cast<std::size_t>(
            std::min<std::uint64_t>(vertex_count - first_record,
                                    records_per_chunk));
        bytes.resize(record_count * record_size);
        read_exact(input,
                   reinterpret_cast<char*>(bytes.data()),
                   bytes.size(),
                   "PLY binary vertex records");
        for (std::size_t local_index = 0;
             local_index < record_count;
             ++local_index) {
            const std::uint64_t point_index =
                first_record + static_cast<std::uint64_t>(local_index);
            poll_import_cancellation(options, point_index);
            const unsigned char* record =
                bytes.data() + local_index * record_size;
            BuildWorldPoint point;
            bool has_x = false;
            bool has_y = false;
            bool has_z = false;
            for (std::size_t property_index = 0;
                 property_index < properties.size();
                 ++property_index) {
                const PlyProperty& property = properties[property_index];
                const double value = decode_binary_ply_scalar(
                    record + property_offsets[property_index],
                    property.type,
                    big_endian);
                const TabularColumnKind kind =
                    parse_plan.kinds[property_index];
                if (kind == TabularColumnKind::X) {
                    point.x = value;
                    has_x = true;
                } else if (kind == TabularColumnKind::Y) {
                    point.y = value;
                    has_y = true;
                } else if (kind == TabularColumnKind::Z) {
                    point.z = value;
                    has_z = true;
                } else if (!positions_only) {
                    apply_tabular_value(point, kind, property.name, value);
                }
            }
            if (!has_x || !has_y || !has_z) {
                throw PointCloudImportError(
                    "PLY binary vertex record did not include x, y, and z.");
            }
            if (!positions_only) {
                initialize_tabular_report(parse_plan,
                                           property_names,
                                           parsed);
            }
            emit_world_point(parsed, std::move(point), sink);
        }
        first_record += record_count;
    }
}

void skip_binary_ply_element(std::istream& input,
                             const PlyElement& element,
                             bool big_endian) {
    for (std::uint64_t i = 0; i < element.count; ++i) {
        for (const PlyProperty& property : element.properties) {
            skip_binary_ply_property(input,
                                     property,
                                     big_endian,
                                     "PLY element " + element.name);
        }
    }
}

ParsedPointSet read_ply_points(const std::filesystem::path& path,
                               const PointCloudImportOptions& options,
                               const WorldPointSink* sink = nullptr,
                               bool positions_only = false) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw PointCloudImportError("Failed to open PLY file: " +
                                    path.string());
    }

    ParsedPointSet parsed;
    std::string line;
    if (!std::getline(input, line) || trim_copy(line) != "ply") {
        throw PointCloudImportError("PLY file must start with 'ply'.");
    }
    PlyStorageFormat storage_format = PlyStorageFormat::Ascii;
    bool saw_format = false;
    bool saw_vertex = false;
    PlyElement* current_element = nullptr;
    std::vector<PlyElement> elements;
    while (std::getline(input, line)) {
        line = trim_copy(line);
        if (line == "end_header") {
            break;
        }
        const std::vector<std::string> tokens =
            split_line(line, PointCloudTextDelimiter::Space);
        if (tokens.empty()) {
            continue;
        }
        if (tokens[0] == "format") {
            if (tokens.size() < 2) {
                throw PointCloudImportError("PLY format line is malformed.");
            }
            saw_format = true;
            if (tokens[1] == "ascii") {
                storage_format = PlyStorageFormat::Ascii;
            } else if (tokens[1] == "binary_little_endian") {
                storage_format = PlyStorageFormat::BinaryLittleEndian;
            } else if (tokens[1] == "binary_big_endian") {
                storage_format = PlyStorageFormat::BinaryBigEndian;
            } else {
                throw PointCloudImportError("Unsupported PLY format: " +
                                            tokens[1] + ".");
            }
        } else if (tokens[0] == "element") {
            if (tokens.size() < 3) {
                throw PointCloudImportError("PLY element line is malformed.");
            }
            PlyElement element;
            element.name = tokens[1];
            element.count = parse_u64_token(tokens[2], "PLY element count");
            elements.push_back(std::move(element));
            current_element = &elements.back();
            if (current_element->name == "vertex") {
                saw_vertex = true;
            }
        } else if (tokens[0] == "property") {
            if (current_element == nullptr) {
                throw PointCloudImportError(
                    "PLY property appeared before any element.");
            }
            if (tokens.size() >= 5 && tokens[1] == "list") {
                PlyProperty property;
                property.is_list = true;
                property.list_count_type = parse_ply_scalar_type(tokens[2]);
                property.list_value_type = parse_ply_scalar_type(tokens[3]);
                property.name = normalize_column(tokens[4]);
                current_element->properties.push_back(std::move(property));
            } else if (tokens.size() >= 3) {
                PlyProperty property;
                property.type = parse_ply_scalar_type(tokens[1]);
                property.name = normalize_column(tokens.back());
                current_element->properties.push_back(std::move(property));
            } else {
                throw PointCloudImportError("PLY property line is malformed.");
            }
        }
    }
    if (!saw_format) {
        throw PointCloudImportError("PLY header did not include a format line.");
    }
    if (!saw_vertex) {
        throw PointCloudImportError("PLY file does not contain vertices.");
    }

    for (const PlyElement& element : elements) {
        if (element.name == "vertex") {
            if (element.count == 0) {
                throw PointCloudImportError("PLY file does not contain "
                                            "vertices.");
            }
            validate_ply_vertex_properties(element.properties);
            parsed.metadata.set_uint64("ply.vertex_count", element.count);
            if (storage_format == PlyStorageFormat::Ascii) {
                parsed.metadata.set_string("import.reader", "ply-ascii");
                read_ascii_ply_vertices(input,
                                        element.properties,
                                        element.count,
                                        options,
                                        parsed,
                                        sink,
                                        positions_only);
            } else {
                const bool big_endian =
                    storage_format == PlyStorageFormat::BinaryBigEndian;
                parsed.metadata.set_string(
                    "import.reader",
                    big_endian ? "ply-binary-big-endian"
                               : "ply-binary-little-endian");
                read_binary_ply_vertices(input,
                                         element.properties,
                                         element.count,
                                         big_endian,
                                         options,
                                         parsed,
                                         sink,
                                         positions_only);
            }
        } else if (storage_format == PlyStorageFormat::Ascii) {
            skip_ascii_ply_element(input, element.count);
        } else {
            skip_binary_ply_element(
                input,
                element,
                storage_format == PlyStorageFormat::BinaryBigEndian);
        }
    }
    return parsed;
}

void checked_add_assign_u64(std::uint64_t& total,
                            std::uint64_t value,
                            const std::string& context) {
    if (value > std::numeric_limits<std::uint64_t>::max() - total) {
        throw PointCloudImportError(context);
    }
    total += value;
}

std::uint64_t checked_multiply_u64(std::uint64_t a,
                                   std::uint64_t b,
                                   const std::string& context) {
    if (a != 0 &&
        b > std::numeric_limits<std::uint64_t>::max() / a) {
        throw PointCloudImportError(context + " exceeds uint64.");
    }
    return a * b;
}

std::uint64_t estimate_point_batch_working_memory(
    std::uint64_t point_count) noexcept {
    if (point_count >
        std::numeric_limits<std::uint64_t>::max() /
            kApproxPointBatchWorkingBytesPerPoint) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return point_count * kApproxPointBatchWorkingBytesPerPoint;
}

std::uint64_t memory_limit_bytes(std::uint64_t max_memory_mb) noexcept {
    if (max_memory_mb >
        std::numeric_limits<std::uint64_t>::max() / (1024U * 1024U)) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return max_memory_mb * 1024U * 1024U;
}

std::optional<std::uint64_t> parse_memory_mb_env() noexcept {
    const char* value = std::getenv("OPX_IMPORT_AVAILABLE_MEMORY_MB");
    if (value == nullptr || *value == '\0') {
        return std::nullopt;
    }
    char* end = nullptr;
    errno = 0;
    const unsigned long long parsed = std::strtoull(value, &end, 10);
    if (errno != 0 || end == value || *end != '\0') {
        return std::nullopt;
    }
    if (parsed >
        std::numeric_limits<std::uint64_t>::max() / (1024ULL * 1024ULL)) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return static_cast<std::uint64_t>(parsed) * 1024ULL * 1024ULL;
}

std::optional<std::uint64_t> available_physical_memory_bytes() noexcept {
    if (const std::optional<std::uint64_t> override_bytes =
            parse_memory_mb_env()) {
        return override_bytes;
    }
#ifdef _WIN32
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    if (GlobalMemoryStatusEx(&status) != 0) {
        return static_cast<std::uint64_t>(status.ullAvailPhys);
    }
#else
#if defined(_SC_AVPHYS_PAGES) && defined(_SC_PAGESIZE)
    const long pages = sysconf(_SC_AVPHYS_PAGES);
    const long page_size = sysconf(_SC_PAGESIZE);
    if (pages > 0 && page_size > 0) {
        const std::uint64_t page_count = static_cast<std::uint64_t>(pages);
        const std::uint64_t bytes_per_page =
            static_cast<std::uint64_t>(page_size);
        if (page_count <= std::numeric_limits<std::uint64_t>::max() /
                              bytes_per_page) {
            return page_count * bytes_per_page;
        }
    }
#endif
#endif
    return std::nullopt;
}

std::optional<std::uint64_t> auto_memory_guard_bytes() noexcept {
    const std::optional<std::uint64_t> available =
        available_physical_memory_bytes();
    if (!available || *available == 0) {
        return std::nullopt;
    }
    return (*available / kAutoMemoryGuardDenominator) *
           kAutoMemoryGuardNumerator;
}

std::string memory_guard_message(DetectedPointCloudFormat format,
                                 std::uint64_t estimated_bytes,
                                 std::uint64_t limit_bytes,
                                 bool explicit_limit) {
    std::ostringstream out;
    out << pointcloud_format_name(format) << " import memory estimate "
        << estimated_bytes << " bytes exceeds ";
    if (explicit_limit) {
        out << "--max-memory-mb " << (limit_bytes / (1024ULL * 1024ULL));
    } else {
        out << "the automatic available-memory guard " << limit_bytes
            << " bytes";
    }
    out << ". This import path still builds tiles in memory; ";
    if (explicit_limit) {
        out << "use a larger limit, split the input, or use a "
               "streaming-capable import path.";
    } else {
        out << "set --max-memory-mb to an explicit higher limit only if this "
               "machine has enough headroom, split the input, or use a "
               "streaming-capable import path.";
    }
    return out.str();
}

void set_explicit_memory_guard_context(PointCloudImportReport& report,
                                       std::uint64_t max_memory_mb) {
    report.memory_guard_limit_bytes = memory_limit_bytes(max_memory_mb);
    report.memory_guard_source = "explicit";
}

void set_auto_memory_guard_context(PointCloudImportReport& report,
                                   std::uint64_t limit_bytes) {
    report.memory_guard_limit_bytes = limit_bytes;
    report.memory_guard_source = "automatic";
}

std::uint64_t count_tabular_candidate_rows(
    const std::filesystem::path& path,
    const PointCloudImportOptions& options) {
    std::ifstream input(path);
    if (!input) {
        throw PointCloudImportError("Failed to open point cloud file: " +
                                    path.string());
    }
    std::uint64_t count = 0;
    bool checked_header = false;
    std::string line;
    std::vector<std::string_view> tokens;
    tokens.reserve(16);
    while (std::getline(input, line)) {
        const std::string_view trimmed = trim_view(line);
        if (trimmed.empty()) {
            continue;
        }
        if (!checked_header) {
            checked_header = true;
            split_line_views(trimmed, options.delimiter, tokens);
            if (options.has_header || has_alpha_token(tokens)) {
                continue;
            }
        }
        ++count;
    }
    return count;
}

std::uint64_t count_pts_declared_points(
    const std::filesystem::path& path,
    const PointCloudImportOptions& options) {
    std::ifstream input(path);
    if (!input) {
        throw PointCloudImportError("Failed to open PTS file: " +
                                    path.string());
    }
    std::uint64_t declared = 0;
    std::uint64_t expected_remaining = 0;
    std::uint64_t line_number = 0;
    std::string line;
    std::vector<std::string_view> tokens;
    tokens.reserve(16);
    while (std::getline(input, line)) {
        ++line_number;
        const std::string_view trimmed = trim_view(line);
        if (trimmed.empty()) {
            continue;
        }
        split_line_views(trimmed, PointCloudTextDelimiter::Space, tokens);
        if (tokens.empty()) {
            continue;
        }
        if (expected_remaining == 0 && tokens.size() == 1) {
            const std::uint64_t scan_count =
                parse_u64_token(tokens[0], "PTS scan point count");
            checked_add_assign_u64(declared,
                                   scan_count,
                                   "PTS declared point count exceeds uint64.");
            expected_remaining = scan_count;
            continue;
        }
        if (expected_remaining == 0) {
            if (options.fail_on_malformed_rows) {
                throw PointCloudImportError(
                    "point appears outside a PTS scan block at line " +
                    std::to_string(line_number) + ".");
            }
            continue;
        }
        --expected_remaining;
    }
    return declared;
}

std::uint64_t count_ptx_declared_points(const std::filesystem::path& path) {
    std::ifstream input(path);
    if (!input) {
        throw PointCloudImportError("Failed to open PTX file: " +
                                    path.string());
    }
    std::string columns_line;
    std::string rows_line;
    if (!std::getline(input, columns_line) || !std::getline(input, rows_line)) {
        throw PointCloudImportError("Truncated PTX header while preflighting.");
    }
    const std::uint64_t columns =
        parse_u64_token(trim_copy(columns_line), "PTX columns");
    const std::uint64_t rows =
        parse_u64_token(trim_copy(rows_line), "PTX rows");
    return checked_multiply_u64(columns, rows, "PTX declared point count");
}

std::uint64_t count_ply_declared_vertices(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw PointCloudImportError("Failed to open PLY file: " +
                                    path.string());
    }
    std::string line;
    if (!std::getline(input, line) || trim_copy(line) != "ply") {
        throw PointCloudImportError("PLY file must start with 'ply'.");
    }
    std::uint64_t vertex_count = 0;
    bool saw_vertex = false;
    while (std::getline(input, line)) {
        line = trim_copy(line);
        if (line == "end_header") {
            break;
        }
        const std::vector<std::string> tokens =
            split_line(line, PointCloudTextDelimiter::Space);
        if (tokens.size() >= 3 && tokens[0] == "element" &&
            tokens[1] == "vertex") {
            vertex_count = parse_u64_token(tokens[2], "PLY vertex count");
            saw_vertex = true;
        }
    }
    if (!saw_vertex) {
        throw PointCloudImportError("PLY file does not contain vertices.");
    }
    return vertex_count;
}

std::uint64_t count_las_declared_points(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw PointCloudImportError("Failed to open LAS file: " +
                                    path.string());
    }
    input.seekg(0, std::ios::end);
    const std::streamoff size = input.tellg();
    if (size < 0) {
        throw PointCloudImportError("Failed to determine LAS file size.");
    }
    input.seekg(0, std::ios::beg);
    const LasPublicHeader header =
        read_las_header(input, static_cast<std::uint64_t>(size));
    return header.extended_number_of_point_records != 0
        ? header.extended_number_of_point_records
        : header.point_count;
}

std::uint16_t read_le_u16_at(const std::vector<char>& bytes,
                             std::size_t offset,
                             const char* field_name) {
    if (offset + 2U > bytes.size()) {
        throw PointCloudImportError(std::string("Truncated LAZ header while "
                                                "reading ") +
                                    field_name + ".");
    }
    return static_cast<std::uint16_t>(
        static_cast<std::uint8_t>(bytes[offset]) |
        (static_cast<std::uint16_t>(
             static_cast<std::uint8_t>(bytes[offset + 1U]))
         << 8U));
}

std::uint32_t read_le_u32_at(const std::vector<char>& bytes,
                             std::size_t offset,
                             const char* field_name) {
    if (offset + 4U > bytes.size()) {
        throw PointCloudImportError(std::string("Truncated LAZ header while "
                                                "reading ") +
                                    field_name + ".");
    }
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < 4U; ++i) {
        value |= static_cast<std::uint32_t>(
                     static_cast<std::uint8_t>(bytes[offset + i]))
                 << (i * 8U);
    }
    return value;
}

std::uint64_t read_le_u64_at(const std::vector<char>& bytes,
                             std::size_t offset,
                             const char* field_name) {
    if (offset + 8U > bytes.size()) {
        throw PointCloudImportError(std::string("Truncated LAZ header while "
                                                "reading ") +
                                    field_name + ".");
    }
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < 8U; ++i) {
        value |= static_cast<std::uint64_t>(
                     static_cast<std::uint8_t>(bytes[offset + i]))
                 << (i * 8U);
    }
    return value;
}

std::uint64_t count_laz_declared_points(const std::filesystem::path& path) {
    const std::vector<char> header = read_prefix(path, kLas14HeaderSize);
    if (header.size() < kLas12HeaderSize) {
        throw PointCloudImportError("LAZ file is too small to contain a LAS "
                                    "public header.");
    }
    if (!starts_with(header, "LASF")) {
        throw PointCloudImportError("LAZ public header must start with LASF.");
    }

    const std::uint8_t version_major =
        static_cast<std::uint8_t>(header[24]);
    const std::uint8_t version_minor =
        static_cast<std::uint8_t>(header[25]);
    const std::uint16_t header_size =
        read_le_u16_at(header, 94, "header_size");
    if (version_major != kSupportedLasVersionMajor ||
        (version_minor != kSupportedLasVersionMinor &&
         version_minor != kSupportedLas14VersionMinor)) {
        throw PointCloudImportError(
            "LAZ preflight supports LAS public header versions 1.2 and 1.4.");
    }
    if (header_size < kLas12HeaderSize) {
        throw PointCloudImportError("LAZ header_size is smaller than the LAS "
                                    "1.2 fixed public header.");
    }

    const std::uint64_t legacy_point_count =
        read_le_u32_at(header, 107, "legacy point_count");
    if (version_minor == kSupportedLas14VersionMinor) {
        if (header_size < kLas14HeaderSize || header.size() < kLas14HeaderSize) {
            throw PointCloudImportError(
                "LAZ 1.4 header is too small for extended point counts.");
        }
        const std::uint64_t extended_point_count =
            read_le_u64_at(header, 247, "extended point_count");
        if (extended_point_count != 0) {
            return extended_point_count;
        }
    }
    return legacy_point_count;
}

std::uint64_t preflight_declared_point_count(
    const std::filesystem::path& input_path,
    const PointCloudImportOptions& options,
    DetectedPointCloudFormat format) {
    switch (format) {
    case DetectedPointCloudFormat::LAS:
        return count_las_declared_points(input_path);
    case DetectedPointCloudFormat::XYZ:
        return count_tabular_candidate_rows(input_path, options);
    case DetectedPointCloudFormat::PTS:
        return count_pts_declared_points(input_path, options);
    case DetectedPointCloudFormat::PTX:
        return count_ptx_declared_points(input_path);
    case DetectedPointCloudFormat::PLY:
        return count_ply_declared_vertices(input_path);
    case DetectedPointCloudFormat::LAZ:
        return count_laz_declared_points(input_path);
    case DetectedPointCloudFormat::E57:
    case DetectedPointCloudFormat::Unknown:
        return 0;
    }
    return 0;
}

std::optional<std::string> apply_pointcloud_import_memory_guard(
    const std::filesystem::path& input_path,
    const PointCloudImportOptions& options,
    DetectedPointCloudFormat format,
    PointCloudImportReport& report) {
    if (format == DetectedPointCloudFormat::E57 ||
        format == DetectedPointCloudFormat::Unknown) {
        return std::nullopt;
    }
    std::uint64_t declared = 0;
    try {
        declared = preflight_declared_point_count(input_path, options, format);
    } catch (const PointCloudImportError& error) {
        if (format != DetectedPointCloudFormat::LAZ) {
            throw;
        }
        report.warnings.push_back(std::string("LAZ preflight skipped: ") +
                                  error.what());
        return std::nullopt;
    }
    report.declared_point_count = declared;
    update_point_count_status(report);
    if (options.e57_chunk_size == 0) {
        return "Point cloud import chunk size must be greater than zero.";
    }
    if (options.max_points_per_tile == 0) {
        return "Point cloud max_points_per_tile must be greater than zero.";
    }
    if (format == DetectedPointCloudFormat::LAS ||
        format == DetectedPointCloudFormat::LAZ) {
        const std::uint64_t working_points =
            std::min(declared,
                     std::min(options.e57_chunk_size,
                              std::max<std::uint64_t>(
                                  1U, options.max_points_per_tile)));
        report.estimated_import_memory_bytes =
            estimate_point_batch_working_memory(working_points);
        if (options.max_memory_mb != 0) {
            set_explicit_memory_guard_context(report, options.max_memory_mb);
            if (report.estimated_import_memory_bytes >
                memory_limit_bytes(options.max_memory_mb)) {
                return memory_guard_message(
                    format,
                    report.estimated_import_memory_bytes,
                    memory_limit_bytes(options.max_memory_mb),
                    true);
            }
        } else {
            const std::optional<std::uint64_t> auto_limit =
                auto_memory_guard_bytes();
            if (auto_limit) {
                set_auto_memory_guard_context(report, *auto_limit);
            }
            if (auto_limit &&
                report.estimated_import_memory_bytes > *auto_limit) {
                return memory_guard_message(format,
                                            report.estimated_import_memory_bytes,
                                            *auto_limit,
                                            false);
            }
        }
        return std::nullopt;
    }
    const std::uint64_t generic_batch_limit =
        std::min(options.e57_chunk_size, options.max_points_per_tile);
    if (declared > generic_batch_limit) {
        report.estimated_import_memory_bytes =
            estimate_point_batch_working_memory(generic_batch_limit);
        report.estimated_temp_storage_bytes =
            estimate_generic_staging_storage_bytes(
                declared,
                options.tiling_mode == TilingMode::AdaptiveOctree ||
                    options.tiles_per_axis > 1U);
        if (options.max_memory_mb != 0) {
            set_explicit_memory_guard_context(report, options.max_memory_mb);
            if (report.estimated_import_memory_bytes >
                memory_limit_bytes(options.max_memory_mb)) {
                return memory_guard_message(
                    format,
                    report.estimated_import_memory_bytes,
                    memory_limit_bytes(options.max_memory_mb),
                    true);
            }
        } else {
            const std::optional<std::uint64_t> auto_limit =
                auto_memory_guard_bytes();
            if (auto_limit) {
                set_auto_memory_guard_context(report, *auto_limit);
            }
            if (auto_limit &&
                report.estimated_import_memory_bytes > *auto_limit) {
                return memory_guard_message(format,
                                            report.estimated_import_memory_bytes,
                                            *auto_limit,
                                            false);
            }
        }
        return std::nullopt;
    }
    report.estimated_import_memory_bytes =
        estimate_point_batch_working_memory(declared);
    if (declared >= kLargeInMemoryImportWarningPointCount) {
        report.warnings.push_back(
            pointcloud_format_name(format) +
            " import is configured to use one large in-memory tile-build "
            "batch; reduce --chunk-size or --max-points-per-tile to enable "
            "bounded staged PointTiles.");
    }
    if (options.max_memory_mb != 0 &&
        report.estimated_import_memory_bytes >
            memory_limit_bytes(options.max_memory_mb)) {
        set_explicit_memory_guard_context(report, options.max_memory_mb);
        return memory_guard_message(
            format,
            report.estimated_import_memory_bytes,
            memory_limit_bytes(options.max_memory_mb),
            true);
    }
    if (options.max_memory_mb != 0) {
        set_explicit_memory_guard_context(report, options.max_memory_mb);
    }
    if (options.max_memory_mb == 0) {
        const std::optional<std::uint64_t> auto_limit =
            auto_memory_guard_bytes();
        if (auto_limit) {
            set_auto_memory_guard_context(report, *auto_limit);
        }
        if (auto_limit && report.estimated_import_memory_bytes > *auto_limit) {
            return memory_guard_message(format,
                                        report.estimated_import_memory_bytes,
                                        *auto_limit,
                                        false);
        }
    }
    return std::nullopt;
}

void merge_laz_import_diagnostics(PointCloudImportReport& target,
                                  const LazImportReport& source) {
    target.imported_attributes =
        source.las_report.imported_standard_attributes;
    target.imported_attributes.insert(
        target.imported_attributes.end(),
        source.las_report.imported_extra_attributes.begin(),
        source.las_report.imported_extra_attributes.end());
    target.skipped_attributes = source.las_report.skipped_attributes;
    target.warnings.insert(target.warnings.end(),
                           source.las_report.warnings.begin(),
                           source.las_report.warnings.end());
    target.warnings.insert(target.warnings.end(),
                           source.warnings.begin(),
                           source.warnings.end());
    target.crs_status = source.las_report.crs_source;
    target.color_status =
        std::find(target.imported_attributes.begin(),
                  target.imported_attributes.end(),
                  "red") != target.imported_attributes.end()
            ? "imported"
            : "not present";
    target.intensity_status =
        std::find(target.imported_attributes.begin(),
                  target.imported_attributes.end(),
                  "intensity") != target.imported_attributes.end()
            ? "imported"
            : "not present";
    target.scanner_setup_status = "not present";
    target.external_dependency_status = "LAZ backend: " + source.backend_name;
    if (!source.backend_version.empty()) {
        target.external_dependency_status += " " + source.backend_version;
    }
    if (source.las_report.input_point_count != 0 &&
        !source.las_report.streaming_status.empty()) {
        target.streaming_status = source.las_report.streaming_status;
    }
    if (source.las_report.input_point_count != 0 &&
        !source.las_report.tile_strategy.empty()) {
        target.tile_strategy = source.las_report.tile_strategy;
    }
    if (source.las_report.chunk_size != 0) {
        target.chunk_size = source.las_report.chunk_size;
    }
    if (source.las_report.estimated_import_memory_bytes != 0) {
        target.estimated_chunk_memory_bytes =
            source.las_report.estimated_import_memory_bytes;
        target.estimated_import_memory_bytes =
            source.las_report.estimated_import_memory_bytes;
    }
    if (source.las_report.estimated_temp_storage_bytes != 0) {
        target.estimated_temp_storage_bytes =
            source.las_report.estimated_temp_storage_bytes;
    }
    if (source.las_report.available_temp_storage_bytes != 0) {
        target.available_temp_storage_bytes =
            source.las_report.available_temp_storage_bytes;
    }
    if (source.las_report.memory_guard_limit_bytes != 0) {
        target.memory_guard_limit_bytes =
            source.las_report.memory_guard_limit_bytes;
        target.memory_guard_source = source.las_report.memory_guard_source;
    }
    target.point_tile_chunk_count =
        source.las_report.point_tile_chunk_count;
    target.spatial_grid_cells_per_axis =
        source.las_report.spatial_grid_cells_per_axis;
    target.spatial_grid_nominal_cell_count =
        source.las_report.spatial_grid_nominal_cell_count;
    target.spatial_grid_non_empty_cells =
        source.las_report.spatial_grid_non_empty_cells;
}

std::string json_escape(const std::string& value) {
    std::ostringstream out;
    for (const unsigned char ch : value) {
        switch (ch) {
        case '\\':
            out << "\\\\";
            break;
        case '"':
            out << "\\\"";
            break;
        case '\n':
            out << "\\n";
            break;
        case '\r':
            out << "\\r";
            break;
        case '\t':
            out << "\\t";
            break;
        default:
            if (ch < 0x20U) {
                out << "\\u" << std::hex << std::setw(4)
                    << std::setfill('0') << static_cast<unsigned int>(ch)
                    << std::dec;
            } else {
                out << static_cast<char>(ch);
            }
        }
    }
    return out.str();
}

void write_json_string_array(std::ostream& out,
                             const std::vector<std::string>& values,
                             bool pretty,
                             const std::string& indent) {
    const std::string nl = pretty ? "\n" : "";
    const std::string child = pretty ? indent + "  " : "";
    out << "[";
    for (std::size_t i = 0; i < values.size(); ++i) {
        out << (i == 0 ? nl : "," + nl) << child << "\""
            << json_escape(values[i]) << "\"";
    }
    if (!values.empty()) {
        out << nl << indent;
    }
    out << "]";
}

void write_json_uint64_array(std::ostream& out,
                             const std::vector<std::uint64_t>& values,
                             bool pretty,
                             const std::string& indent) {
    const std::string nl = pretty ? "\n" : "";
    const std::string child = pretty ? indent + "  " : "";
    out << "[";
    for (std::size_t i = 0; i < values.size(); ++i) {
        out << (i == 0 ? nl : "," + nl) << child << values[i];
    }
    if (!values.empty()) {
        out << nl << indent;
    }
    out << "]";
}

} // namespace

PointCloudImportError::PointCloudImportError(const std::string& message)
    : std::runtime_error(message) {}

std::string pointcloud_format_name(DetectedPointCloudFormat format) {
    switch (format) {
    case DetectedPointCloudFormat::LAS:
        return "LAS";
    case DetectedPointCloudFormat::LAZ:
        return "LAZ";
    case DetectedPointCloudFormat::E57:
        return "E57";
    case DetectedPointCloudFormat::XYZ:
        return "XYZ";
    case DetectedPointCloudFormat::PTS:
        return "PTS";
    case DetectedPointCloudFormat::PTX:
        return "PTX";
    case DetectedPointCloudFormat::PLY:
        return "PLY";
    case DetectedPointCloudFormat::Unknown:
        return "Unknown";
    }
    return "Unknown";
}

std::string pointcloud_import_progress_phase_name(
    PointCloudImportProgressPhase phase) {
    switch (phase) {
    case PointCloudImportProgressPhase::Preflight:
        return "preflight";
    case PointCloudImportProgressPhase::ScanDiscovery:
        return "scan_discovery";
    case PointCloudImportProgressPhase::ChunkImport:
        return "chunk_import";
    case PointCloudImportProgressPhase::TileWrite:
        return "tile_write";
    case PointCloudImportProgressPhase::SpatialIndexBuild:
        return "spatial_index_build";
    case PointCloudImportProgressPhase::IntegrityGeneration:
        return "integrity_generation";
    case PointCloudImportProgressPhase::Validation:
        return "validation";
    case PointCloudImportProgressPhase::Complete:
        return "complete";
    }
    return "unknown";
}

DetectedPointCloudFormat pointcloud_format_from_name(
    const std::string& name) {
    const std::string value = lower_copy(name);
    if (value == "auto" || value == "unknown") {
        return DetectedPointCloudFormat::Unknown;
    }
    if (value == "las") {
        return DetectedPointCloudFormat::LAS;
    }
    if (value == "laz") {
        return DetectedPointCloudFormat::LAZ;
    }
    if (value == "e57") {
        return DetectedPointCloudFormat::E57;
    }
    if (value == "xyz" || value == "txt" || value == "csv") {
        return DetectedPointCloudFormat::XYZ;
    }
    if (value == "pts") {
        return DetectedPointCloudFormat::PTS;
    }
    if (value == "ptx") {
        return DetectedPointCloudFormat::PTX;
    }
    if (value == "ply") {
        return DetectedPointCloudFormat::PLY;
    }
    throw PointCloudImportError("Unknown point cloud format: " + name + ".");
}

PointCloudTextDelimiter pointcloud_delimiter_from_name(
    const std::string& name) {
    const std::string value = lower_copy(name);
    if (value == "auto") {
        return PointCloudTextDelimiter::Auto;
    }
    if (value == "space" || value == "whitespace") {
        return PointCloudTextDelimiter::Space;
    }
    if (value == "comma" || value == ",") {
        return PointCloudTextDelimiter::Comma;
    }
    if (value == "semicolon" || value == ";") {
        return PointCloudTextDelimiter::Semicolon;
    }
    if (value == "tab" || value == "\\t") {
        return PointCloudTextDelimiter::Tab;
    }
    throw PointCloudImportError("Unknown delimiter: " + name + ".");
}

DetectedPointCloudFormat detect_pointcloud_format(
    const std::filesystem::path& path) {
    const std::string ext = extension_lower(path);
    if (ext == ".laz") {
        return DetectedPointCloudFormat::LAZ;
    }
    if (ext == ".las") {
        return DetectedPointCloudFormat::LAS;
    }
    if (ext == ".e57") {
        return DetectedPointCloudFormat::E57;
    }
    if (ext == ".pts") {
        return DetectedPointCloudFormat::PTS;
    }
    if (ext == ".ptx") {
        return DetectedPointCloudFormat::PTX;
    }
    if (ext == ".ply") {
        return DetectedPointCloudFormat::PLY;
    }
    if (ext == ".xyz" || ext == ".txt" || ext == ".csv") {
        return DetectedPointCloudFormat::XYZ;
    }

    const std::vector<char> prefix = read_prefix(path, 16);
    if (starts_with(prefix, "LASF")) {
        return DetectedPointCloudFormat::LAS;
    }
    if (starts_with(prefix, "ASTM-E57")) {
        return DetectedPointCloudFormat::E57;
    }
    if (starts_with(prefix, "ply")) {
        return DetectedPointCloudFormat::PLY;
    }
    return DetectedPointCloudFormat::Unknown;
}

std::uint64_t estimate_pointcloud_import_memory_bytes(
    std::uint64_t point_count) noexcept {
    return estimate_point_batch_working_memory(point_count);
}

std::uint64_t pointcloud_explicit_memory_guard_bytes(
    std::uint64_t max_memory_mb) noexcept {
    return memory_limit_bytes(max_memory_mb);
}

std::optional<std::uint64_t> pointcloud_auto_memory_guard_bytes() noexcept {
    return auto_memory_guard_bytes();
}

std::uint64_t preflight_pointcloud_declared_point_count(
    const std::filesystem::path& input_path,
    const PointCloudImportOptions& options,
    DetectedPointCloudFormat format) {
    if (format == DetectedPointCloudFormat::Unknown) {
        format = detect_pointcloud_format(input_path);
    }
    return preflight_declared_point_count(input_path, options, format);
}

DatasetBuildResult import_pointcloud_to_opx(
    const std::filesystem::path& input_path,
    const std::filesystem::path& output_path,
    const PointCloudImportOptions& options,
    PointCloudImportReport* report) {
    DetectedPointCloudFormat format = options.format;
    if (format == DetectedPointCloudFormat::Unknown) {
        format = detect_pointcloud_format(input_path);
    }

    PointCloudImportReport local_report;
    local_report.source_path = input_path;
    local_report.detected_format = format;
    local_report.max_memory_mb = options.max_memory_mb;
    local_report.temp_dir = options.temp_dir;
    local_report.chunk_size = options.e57_chunk_size;
    local_report.max_points_per_tile = options.max_points_per_tile;
    if (options.max_memory_mb != 0) {
        set_explicit_memory_guard_context(local_report, options.max_memory_mb);
    }
    notify_progress(options,
                    PointCloudImportProgressPhase::Preflight,
                    "Detected " + pointcloud_format_name(format) +
                        " input.",
                    0,
                    1);

    if (format == DetectedPointCloudFormat::Unknown) {
        throw PointCloudImportError(
            "Could not detect point cloud format for " + input_path.string() +
            ".");
    }
    if (const std::optional<std::string> memory_guard_error =
            apply_pointcloud_import_memory_guard(input_path,
                                                 options,
                                                 format,
                                                 local_report)) {
        if (report != nullptr) {
            *report = local_report;
        }
        throw PointCloudImportError(*memory_guard_error);
    }
    if (report != nullptr) {
        *report = local_report;
    }
    if (format == DetectedPointCloudFormat::LAZ) {
        LazImportOptions laz_options;
        laz_options.las_options.prefer_wkt_crs = true;
        laz_options.las_options.include_extra_bytes = true;
        laz_options.las_options.tiling_mode = options.tiling_mode;
        laz_options.las_options.layout_profile = options.layout_profile;
        laz_options.las_options.tiles_per_axis = options.tiles_per_axis;
        laz_options.las_options.max_points_per_tile =
            options.max_points_per_tile;
        laz_options.las_options.max_octree_depth = options.max_octree_depth;
        laz_options.las_options.with_lod = options.with_lod;
        laz_options.las_options.with_integrity = options.with_integrity;
        laz_options.las_options.point_tile_attribute_compression =
            options.point_tile_attribute_compression;
        laz_options.las_options.chunk_size = options.e57_chunk_size;
        laz_options.las_options.max_memory_mb = options.max_memory_mb;
        laz_options.las_options.temp_dir = options.temp_dir;
        laz_options.las_options.cancellation_requested =
            options.cancellation_requested;
        laz_options.las_options.progress_callback =
            [&](std::uint64_t current, std::uint64_t total) {
                const std::uint64_t chunk_size =
                    std::max<std::uint64_t>(options.e57_chunk_size, 1U);
                notify_progress(options,
                                PointCloudImportProgressPhase::ChunkImport,
                                "Decompressing and staging LAZ points.",
                                current,
                                total,
                                0,
                                current / chunk_size +
                                    (current % chunk_size == 0U ? 0U : 1U),
                                current);
            };
        notify_progress(options,
                        PointCloudImportProgressPhase::TileWrite,
                        "Importing LAZ through LAS pipeline.",
                        0,
                        1);
        LazImportReport laz_report;
        try {
            DatasetBuildResult result =
                import_laz_file_to_opx(input_path, output_path, laz_options,
                                       &laz_report);
            local_report.point_count = result.point_count;
            merge_laz_import_diagnostics(local_report, laz_report);
            append_partial_import_warning(local_report);
            notify_progress(options,
                            PointCloudImportProgressPhase::Complete,
                            "LAZ import complete.",
                            1,
                            1,
                            0,
                            0,
                            local_report.point_count);
            if (report != nullptr) {
                *report = std::move(local_report);
            }
            return result;
        } catch (const LasError& error) {
            merge_laz_import_diagnostics(local_report, laz_report);
            local_report.external_dependency_status =
                laz_support_built()
                    ? "LAZ backend: " + laz_backend_name()
                    : "LAZ support is not built";
            if (report != nullptr) {
                *report = local_report;
            }
            throw PointCloudImportError(error.what());
        }
    }
    if (format == DetectedPointCloudFormat::E57) {
        E57ImportOptions e57_options;
        e57_options.epsg_code = options.epsg_code;
        e57_options.coordinate_scale = options.coordinate_scale;
        e57_options.tiles_per_axis = options.tiles_per_axis;
        e57_options.tiling_mode = options.tiling_mode;
        e57_options.max_points_per_tile = options.max_points_per_tile;
        e57_options.max_octree_depth = options.max_octree_depth;
        e57_options.layout_profile = options.layout_profile;
        e57_options.with_lod = options.with_lod;
        e57_options.with_integrity = options.with_integrity;
        e57_options.point_tile_attribute_compression =
            options.point_tile_attribute_compression;
        e57_options.chunk_size = options.e57_chunk_size;
        e57_options.max_memory_mb = options.max_memory_mb;
        e57_options.temp_dir = options.temp_dir;
        e57_options.progress_callback = options.progress_callback;
        e57_options.cancellation_requested = options.cancellation_requested;
        E57ImportReport e57_report;
        auto fill_e57_report = [&] {
            local_report.scan_count = e57_report.scan_count;
            local_report.image_count = e57_report.image_count;
            local_report.imported_scan_count =
                e57_report.imported_scan_count;
            local_report.pose_count = e57_report.pose_count;
            local_report.scan_point_counts = e57_report.scan_point_counts;
            local_report.imported_attributes =
                e57_report.imported_attributes;
            local_report.skipped_attributes = e57_report.skipped_fields;
            local_report.warnings = e57_report.warnings;
            local_report.crs_status = e57_report.crs_status;
            local_report.coordinate_status = e57_report.coordinate_source;
            local_report.declared_point_count =
                e57_report.declared_point_count;
            if (e57_report.chunk_size != 0) {
                local_report.chunk_size = e57_report.chunk_size;
            }
            if (e57_report.estimated_chunk_memory_bytes != 0) {
                local_report.estimated_chunk_memory_bytes =
                    e57_report.estimated_chunk_memory_bytes;
            }
            if (e57_report.estimated_temp_storage_bytes != 0) {
                local_report.estimated_temp_storage_bytes =
                    e57_report.estimated_temp_storage_bytes;
            }
            if (e57_report.available_temp_storage_bytes != 0) {
                local_report.available_temp_storage_bytes =
                    e57_report.available_temp_storage_bytes;
            }
            local_report.tile_strategy = e57_report.tile_strategy;
            local_report.max_points_per_tile =
                e57_report.max_points_per_tile;
            local_report.spatial_grid_cells_per_axis =
                e57_report.spatial_grid_cells_per_axis;
            local_report.spatial_grid_nominal_cell_count =
                e57_report.spatial_grid_nominal_cell_count;
            local_report.spatial_grid_non_empty_cells =
                e57_report.spatial_grid_non_empty_cells;
            local_report.point_tile_chunk_count =
                e57_report.point_tile_chunk_count;
            local_report.color_status =
                std::find(local_report.imported_attributes.begin(),
                          local_report.imported_attributes.end(),
                          "red") != local_report.imported_attributes.end()
                    ? "imported"
                    : "not present";
            local_report.intensity_status =
                std::find(local_report.imported_attributes.begin(),
                          local_report.imported_attributes.end(),
                          "intensity") != local_report.imported_attributes.end()
                    ? "imported"
                    : "not present";
            local_report.scanner_setup_status = e57_report.pose_status;
            local_report.external_dependency_status =
                "E57 backend: " + e57_report.backend_name;
            if (!e57_report.backend_version.empty()) {
                local_report.external_dependency_status +=
                    " " + e57_report.backend_version;
            }
            local_report.streaming_status = "E57 chunked reader";
            update_point_count_status(local_report);
        };
        try {
            DatasetBuildResult result =
                import_e57_file_to_opx(input_path,
                                       output_path,
                                       e57_options,
                                       &e57_report);
            local_report.point_count = result.point_count;
            fill_e57_report();
            append_partial_import_warning(local_report);
            notify_progress(options,
                            PointCloudImportProgressPhase::Complete,
                            "E57 import complete.",
                            1,
                            1,
                            0,
                            0,
                            local_report.point_count);
            if (report != nullptr) {
                *report = std::move(local_report);
            }
            return result;
        } catch (const E57Error& error) {
            fill_e57_report();
            if (e57_report.backend_name == "none") {
                local_report.external_dependency_status =
                    e57_support_built()
                        ? "E57 backend: " + e57_backend_name()
                        : "E57 support is not built";
            }
            if (report != nullptr) {
                *report = local_report;
            }
            throw PointCloudImportError(error.what());
        } catch (const std::bad_alloc&) {
            fill_e57_report();
            if (report != nullptr) {
                *report = local_report;
            }
            throw;
        }
    }
    if (format == DetectedPointCloudFormat::LAS) {
        LasImportOptions las_options;
        las_options.prefer_wkt_crs = true;
        las_options.include_extra_bytes = true;
        las_options.tiling_mode = options.tiling_mode;
        las_options.layout_profile = options.layout_profile;
        las_options.tiles_per_axis = options.tiles_per_axis;
        las_options.max_points_per_tile = options.max_points_per_tile;
        las_options.max_octree_depth = options.max_octree_depth;
        las_options.with_lod = options.with_lod;
        las_options.with_integrity = options.with_integrity;
        las_options.point_tile_attribute_compression =
            options.point_tile_attribute_compression;
        las_options.chunk_size = options.e57_chunk_size;
        las_options.max_memory_mb = options.max_memory_mb;
        las_options.temp_dir = options.temp_dir;
        las_options.cancellation_requested = options.cancellation_requested;
        las_options.progress_callback =
            [&](std::uint64_t current, std::uint64_t total) {
                const std::uint64_t chunk_size =
                    std::max<std::uint64_t>(options.e57_chunk_size, 1U);
                notify_progress(options,
                                PointCloudImportProgressPhase::ChunkImport,
                                "Reading and staging LAS points.",
                                current,
                                total,
                                0,
                                current / chunk_size +
                                    (current % chunk_size == 0U ? 0U : 1U),
                                current);
            };
        notify_progress(options,
                        PointCloudImportProgressPhase::TileWrite,
                        "Importing LAS and writing OPX.",
                        0,
                        1);
        LasImportReport las_report;
        const std::vector<std::string> preflight_warnings =
            local_report.warnings;
        auto fill_las_report = [&] {
            local_report.imported_attributes =
                las_report.imported_standard_attributes;
            local_report.imported_attributes.insert(
                local_report.imported_attributes.end(),
                las_report.imported_extra_attributes.begin(),
                las_report.imported_extra_attributes.end());
            local_report.skipped_attributes = las_report.skipped_attributes;
            local_report.warnings = preflight_warnings;
            local_report.warnings.insert(local_report.warnings.end(),
                                         las_report.warnings.begin(),
                                         las_report.warnings.end());
            local_report.crs_status = las_report.crs_source;
            local_report.color_status =
                std::find(local_report.imported_attributes.begin(),
                          local_report.imported_attributes.end(),
                          "red") != local_report.imported_attributes.end()
                    ? "imported"
                    : "not present";
            local_report.intensity_status =
                std::find(local_report.imported_attributes.begin(),
                          local_report.imported_attributes.end(),
                          "intensity") != local_report.imported_attributes.end()
                    ? "imported"
                    : "not present";
            local_report.scanner_setup_status = "not present";
            local_report.external_dependency_status = "none";
            local_report.estimated_import_memory_bytes =
                las_report.estimated_import_memory_bytes;
            local_report.estimated_temp_storage_bytes =
                las_report.estimated_temp_storage_bytes;
            local_report.available_temp_storage_bytes =
                las_report.available_temp_storage_bytes;
            local_report.streaming_status = las_report.streaming_status;
            local_report.tile_strategy = las_report.tile_strategy;
            local_report.point_tile_chunk_count =
                las_report.point_tile_chunk_count;
            local_report.spatial_grid_cells_per_axis =
                las_report.spatial_grid_cells_per_axis;
            local_report.spatial_grid_nominal_cell_count =
                las_report.spatial_grid_nominal_cell_count;
            local_report.spatial_grid_non_empty_cells =
                las_report.spatial_grid_non_empty_cells;
        };
        try {
            DatasetBuildResult result =
                import_las_file_to_opx(input_path, output_path, las_options,
                                       &las_report);
            local_report.point_count = result.point_count;
            fill_las_report();
            append_partial_import_warning(local_report);
            notify_progress(options,
                            PointCloudImportProgressPhase::Complete,
                            "LAS import complete.",
                            1,
                            1,
                            0,
                            0,
                            local_report.point_count);
            if (report != nullptr) {
                *report = std::move(local_report);
            }
            return result;
        } catch (const LasError& error) {
            fill_las_report();
            if (report != nullptr) {
                *report = local_report;
            }
            throw PointCloudImportError(error.what());
        } catch (const std::bad_alloc&) {
            fill_las_report();
            if (report != nullptr) {
                *report = local_report;
            }
            throw;
        }
    }

    auto read_generic_points = [&](const WorldPointSink* sink,
                                   bool positions_only = false) {
        switch (format) {
        case DetectedPointCloudFormat::XYZ:
            return read_tabular_points(input_path,
                                       options,
                                       format,
                                       sink,
                                       positions_only);
        case DetectedPointCloudFormat::PTS:
            return read_pts_points(input_path, options, sink, positions_only);
        case DetectedPointCloudFormat::PTX:
            return read_ptx_points(input_path, options, sink, positions_only);
        case DetectedPointCloudFormat::PLY:
            return read_ply_points(input_path, options, sink, positions_only);
        default:
            throw PointCloudImportError("Unsupported point cloud format: " +
                                        pointcloud_format_name(format) + ".");
        }
    };

    const std::uint64_t generic_batch_limit =
        std::min(options.e57_chunk_size, options.max_points_per_tile);
    const bool use_chunked_staging =
        local_report.declared_point_count > generic_batch_limit;
    if (use_chunked_staging) {
        ScopedPointcloudTileDirectory staging_directory(output_path,
                                                        options.temp_dir);
        if (const std::optional<std::string> storage_error =
                detail::import_temp_storage_guard_error(
                    staging_directory.path(),
                    local_report.estimated_temp_storage_bytes,
                    local_report.available_temp_storage_bytes)) {
            if (report != nullptr) {
                *report = local_report;
            }
            throw PointCloudImportError(*storage_error);
        }
        const CrsBlock crs = make_import_crs(options);
        const bool use_spatial_partitioning =
            options.tiling_mode == TilingMode::AdaptiveOctree ||
            options.tiles_per_axis > 1U;
        ParsedPointSet parsed;
        std::vector<StagedPointTilePayload> staged_tiles;
        std::uint64_t staged_point_count = 0;
        if (use_spatial_partitioning) {
            ImportPointBounds bounds;
            std::uint64_t bounds_point_count = 0;
            WorldPointSink bounds_sink = [&](BuildWorldPoint&& point) {
                const BuildPoint converted = convert_world_point(
                    std::move(point), crs.coordinate_model);
                bounds.add(converted);
                ++bounds_point_count;
                if (bounds_point_count % generic_batch_limit == 0U) {
                    notify_progress(
                        options,
                        PointCloudImportProgressPhase::Preflight,
                        "Computing point cloud spatial bounds.",
                        bounds_point_count,
                        local_report.declared_point_count,
                        0,
                        0,
                        bounds_point_count);
                }
            };
            notify_progress(options,
                            PointCloudImportProgressPhase::Preflight,
                            "Computing point cloud spatial bounds.",
                            0,
                            local_report.declared_point_count);
            parsed = read_generic_points(&bounds_sink, true);
            if (!bounds.initialized || bounds_point_count == 0) {
                throw PointCloudImportError(
                    "Point cloud import produced no points.");
            }
            const std::uint32_t cells_per_axis =
                choose_import_spatial_grid_axis(options,
                                                bounds_point_count);
            local_report.tile_strategy = "external_spatial_grid";
            local_report.spatial_grid_cells_per_axis = cells_per_axis;
            local_report.spatial_grid_nominal_cell_count =
                import_grid_cell_count(cells_per_axis);
            SpatialPointTileStager stager(crs.coordinate_model,
                                          options,
                                          staging_directory.path(),
                                          bounds_point_count,
                                          bounds,
                                          cells_per_axis);
            WorldPointSink sink = [&](BuildWorldPoint&& point) {
                stager.push(std::move(point));
            };
            parsed = read_generic_points(&sink);
            stager.finish();
            staged_point_count = stager.point_count();
            if (staged_point_count != bounds_point_count) {
                throw PointCloudImportError(
                    "Point cloud changed between spatial staging passes: "
                    "point counts do not match.");
            }
            local_report.spatial_grid_non_empty_cells =
                stager.non_empty_cell_count();
            parsed.metadata.set_string("import.tile_strategy",
                                       local_report.tile_strategy);
            parsed.metadata.set_uint64("import.spatial_grid_cells_per_axis",
                                       cells_per_axis);
            parsed.metadata.set_uint64(
                "import.spatial_grid_nominal_cell_count",
                local_report.spatial_grid_nominal_cell_count);
            parsed.metadata.set_uint64(
                "import.spatial_grid_non_empty_cells",
                local_report.spatial_grid_non_empty_cells);
            staged_tiles = stager.release_tiles();
        } else {
            ChunkedPointTileStager stager(crs.coordinate_model,
                                          options,
                                          staging_directory.path(),
                                          local_report.declared_point_count);
            WorldPointSink sink = [&](BuildWorldPoint&& point) {
                stager.push(std::move(point));
            };
            parsed = read_generic_points(&sink);
            stager.finish();
            staged_point_count = stager.point_count();
            staged_tiles = stager.release_tiles();
        }
        notify_progress(options,
                        PointCloudImportProgressPhase::TileWrite,
                        "Assembling staged " + pointcloud_format_name(format) +
                            " PointTiles into OPX.",
                        staged_point_count,
                        local_report.declared_point_count,
                        0,
                        staged_tiles.size(),
                        staged_point_count);
        DatasetBuildResult result = build_opx_from_staged_generic_points(
            std::move(parsed),
            std::move(staged_tiles),
            input_path,
            output_path,
            options,
            format,
            local_report);
        notify_progress(options,
                        PointCloudImportProgressPhase::Complete,
                        pointcloud_format_name(format) + " import complete.",
                        1,
                        1,
                        0,
                        0,
                        local_report.point_count);
        if (report != nullptr) {
            *report = std::move(local_report);
        }
        return result;
    }

    ParsedPointSet parsed = read_generic_points(nullptr);

    notify_progress(options,
                    PointCloudImportProgressPhase::TileWrite,
                    "Writing " + pointcloud_format_name(format) +
                        " points to OPX.",
                    0,
                    1);
    DatasetBuildResult result = build_opx_from_parsed_points(
        std::move(parsed),
        input_path,
        output_path,
        options,
        format,
        local_report);
    if (local_report.tile_strategy == "unknown") {
        local_report.tile_strategy =
            "dataset_builder_staged_point_tile_payloads";
    }
    notify_progress(options,
                    PointCloudImportProgressPhase::Complete,
                    pointcloud_format_name(format) + " import complete.",
                    1,
                    1,
                    0,
                    0,
                    local_report.point_count);
    if (report != nullptr) {
        *report = std::move(local_report);
    }
    return result;
}

std::string pointcloud_import_report_to_json(
    const PointCloudImportReport& report,
    bool pretty) {
    const std::string nl = pretty ? "\n" : "";
    const std::string i1 = pretty ? "  " : "";
    std::ostringstream out;
    out << "{" << nl;
    out << i1 << "\"color_status\":\""
        << json_escape(report.color_status) << "\"," << nl;
    out << i1 << "\"crs_status\":\"" << json_escape(report.crs_status)
        << "\"," << nl;
    out << i1 << "\"detected_format\":\""
        << json_escape(pointcloud_format_name(report.detected_format))
        << "\"," << nl;
    out << i1 << "\"external_dependency_status\":\""
        << json_escape(report.external_dependency_status) << "\"," << nl;
    out << i1 << "\"point_count_status\":\""
        << json_escape(report.point_count_status) << "\"," << nl;
    out << i1 << "\"declared_point_count\":"
        << report.declared_point_count << "," << nl;
    out << i1 << "\"chunk_size\":" << report.chunk_size << "," << nl;
    out << i1 << "\"estimated_chunk_memory_bytes\":"
        << report.estimated_chunk_memory_bytes << "," << nl;
    out << i1 << "\"estimated_import_memory_bytes\":"
        << report.estimated_import_memory_bytes << "," << nl;
    out << i1 << "\"estimated_temp_storage_bytes\":"
        << report.estimated_temp_storage_bytes << "," << nl;
    out << i1 << "\"available_temp_storage_bytes\":"
        << report.available_temp_storage_bytes << "," << nl;
    out << i1 << "\"memory_guard_limit_bytes\":"
        << report.memory_guard_limit_bytes << "," << nl;
    out << i1 << "\"memory_guard_source\":\""
        << json_escape(report.memory_guard_source) << "\"," << nl;
    out << i1 << "\"max_memory_mb\":" << report.max_memory_mb << ","
        << nl;
    out << i1 << "\"temp_dir\":\""
        << json_escape(report.temp_dir.string()) << "\"," << nl;
    out << i1 << "\"tile_strategy\":\""
        << json_escape(report.tile_strategy) << "\"," << nl;
    out << i1 << "\"max_points_per_tile\":"
        << report.max_points_per_tile << "," << nl;
    out << i1 << "\"spatial_grid_cells_per_axis\":"
        << report.spatial_grid_cells_per_axis << "," << nl;
    out << i1 << "\"spatial_grid_nominal_cell_count\":"
        << report.spatial_grid_nominal_cell_count << "," << nl;
    out << i1 << "\"spatial_grid_non_empty_cells\":"
        << report.spatial_grid_non_empty_cells << "," << nl;
    out << i1 << "\"point_tile_chunk_count\":"
        << report.point_tile_chunk_count << "," << nl;
    out << i1 << "\"imported_attributes\":";
    write_json_string_array(out, report.imported_attributes, pretty, i1);
    out << "," << nl;
    out << i1 << "\"image_count\":" << report.image_count << "," << nl;
    out << i1 << "\"imported_scan_count\":"
        << report.imported_scan_count << "," << nl;
    out << i1 << "\"intensity_status\":\""
        << json_escape(report.intensity_status) << "\"," << nl;
    out << i1 << "\"point_count\":" << report.point_count << "," << nl;
    out << i1 << "\"pose_count\":" << report.pose_count << "," << nl;
    out << i1 << "\"coordinate_status\":\""
        << json_escape(report.coordinate_status) << "\"," << nl;
    out << i1 << "\"scanner_setup_status\":\""
        << json_escape(report.scanner_setup_status) << "\"," << nl;
    out << i1 << "\"scan_count\":" << report.scan_count << "," << nl;
    out << i1 << "\"scan_point_counts\":";
    write_json_uint64_array(out, report.scan_point_counts, pretty, i1);
    out << "," << nl;
    out << i1 << "\"skipped_attributes\":";
    write_json_string_array(out, report.skipped_attributes, pretty, i1);
    out << "," << nl;
    out << i1 << "\"source_path\":\""
        << json_escape(report.source_path.string()) << "\"," << nl;
    out << i1 << "\"streaming_status\":\""
        << json_escape(report.streaming_status) << "\"," << nl;
    out << i1 << "\"warnings\":";
    write_json_string_array(out, report.warnings, pretty, i1);
    out << nl << "}" << nl;
    return out.str();
}

void write_import_report_json(const PointCloudImportReport& report,
                              const std::filesystem::path& path) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        throw PointCloudImportError("Failed to write import report: " +
                                    path.string());
    }
    output << pointcloud_import_report_to_json(report, true);
}

} // namespace opx
