#include <opx/e57.hpp>

#include <opx/attribute_schema.hpp>
#include <opx/binary_io.hpp>
#include <opx/builder.hpp>
#include <opx/crs.hpp>
#include <opx/metadata.hpp>
#include <opx/point_tile.hpp>
#include <opx/spatial_index.hpp>
#include <opx/validation.hpp>

#include "import_storage_internal.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cctype>
#include <cstdint>
#include <fstream>
#include <ios>
#include <limits>
#include <map>
#include <memory>
#include <new>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <fcntl.h>
#endif

#if defined(OPX_HAS_E57FORMAT) && OPX_HAS_E57FORMAT
#include <E57Exception.h>
#include <E57SimpleReader.h>

#endif

namespace opx {

namespace {

#if defined(OPX_HAS_E57FORMAT) && OPX_HAS_E57FORMAT

void poll_e57_import_cancellation(const E57ImportOptions& options,
                                  std::uint64_t current = 0,
                                  bool force = false) {
    constexpr std::uint64_t poll_mask = 4'096U - 1U;
    if (force || (current & poll_mask) == 0U) {
        throw_if_import_cancelled(options.cancellation_requested);
    }
}

#ifdef _WIN32
class ScopedBinaryFileMode {
public:
    ScopedBinaryFileMode() {
        if (_get_fmode(&previous_mode_) == 0) {
            have_previous_mode_ = true;
            _set_fmode(_O_BINARY);
        }
    }

    ~ScopedBinaryFileMode() {
        if (have_previous_mode_) {
            _set_fmode(previous_mode_);
        }
    }

    ScopedBinaryFileMode(const ScopedBinaryFileMode&) = delete;
    ScopedBinaryFileMode& operator=(const ScopedBinaryFileMode&) = delete;

private:
    int previous_mode_ = _O_TEXT;
    bool have_previous_mode_ = false;
};
#endif

RationalScale e57_rational_from_scale(double scale) {
    if (!std::isfinite(scale) || scale <= 0.0) {
        throw E57Error("E57 import coordinate scale must be positive.");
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

CrsBlock make_e57_crs(const E57ImportOptions& options,
                      const std::string& coordinate_metadata) {
    CrsBlock crs;
    if (options.epsg_code) {
        crs.epsg_code = *options.epsg_code;
    } else {
        crs.local_engineering_crs_name = "Imported E57 coordinates";
    }
    crs.coordinate_model.unit_name = "metre";
    const RationalScale scale =
        e57_rational_from_scale(options.coordinate_scale);
    crs.coordinate_model.scale_x = scale;
    crs.coordinate_model.scale_y = scale;
    crs.coordinate_model.scale_z = scale;

    const std::string lower = [&] {
        std::string value = coordinate_metadata;
        std::transform(value.begin(), value.end(), value.begin(),
                       [](unsigned char ch) {
                           return static_cast<char>(std::tolower(ch));
                       });
        return value;
    }();
    if (lower.find("projcs[") != std::string::npos ||
        lower.find("geogcs[") != std::string::npos ||
        lower.find("projectedcrs[") != std::string::npos ||
        lower.find("geodcrs[") != std::string::npos ||
        lower.find("boundcrs[") != std::string::npos) {
        crs.wkt2 = coordinate_metadata;
        crs.local_engineering_crs_name.clear();
    }
    return crs;
}

void append_unique(std::vector<std::string>& values, const std::string& value) {
    if (std::find(values.begin(), values.end(), value) == values.end()) {
        values.push_back(value);
    }
}

AttributeValueStream make_uint32_attribute(std::string name,
                                           std::uint32_t value) {
    AttributeValueStream stream;
    stream.attribute_name = std::move(name);
    stream.type = AttributeType::UInt32;
    stream.unsigned_values.push_back(value);
    return stream;
}

bool finite3(double x, double y, double z) noexcept {
    return std::isfinite(x) && std::isfinite(y) && std::isfinite(z);
}

std::uint16_t clamp_to_u16(double value) noexcept {
    if (!std::isfinite(value)) {
        return 0;
    }
    value = std::clamp(value, 0.0, 65535.0);
    return static_cast<std::uint16_t>(std::llround(value));
}

std::string e57_exception_message(const e57::E57Exception& error) {
    std::ostringstream out;
    out << "E57 import failed: " << error.errorStr();
    if (!error.context().empty()) {
        out << " (" << error.context() << ")";
    }
    return out.str();
}

double normalized_intensity(double value,
                            const e57::IntensityLimits& limits) noexcept {
    if (!std::isfinite(value)) {
        return 0.0;
    }
    const bool has_reasonable_limits =
        std::isfinite(limits.intensityMinimum) &&
        std::isfinite(limits.intensityMaximum) &&
        limits.intensityMaximum > limits.intensityMinimum &&
        std::abs(limits.intensityMinimum) < 1.0e100 &&
        std::abs(limits.intensityMaximum) < 1.0e100;
    if (has_reasonable_limits) {
        return (value - limits.intensityMinimum) /
               (limits.intensityMaximum - limits.intensityMinimum) * 65535.0;
    }
    if (value >= 0.0 && value <= 1.0) {
        return value * 65535.0;
    }
    if (value >= 0.0 && value <= 255.0) {
        return value * 257.0;
    }
    return value;
}

struct Quaternion {
    double w = 1.0;
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

bool normalize(Quaternion& q) noexcept {
    const double n = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
    if (!std::isfinite(n) || n == 0.0) {
        return false;
    }
    q.w /= n;
    q.x /= n;
    q.y /= n;
    q.z /= n;
    return true;
}

std::array<double, 3> rotate_by_quaternion(const Quaternion& q,
                                           double x,
                                           double y,
                                           double z) noexcept {
    const double tx = 2.0 * (q.y * z - q.z * y);
    const double ty = 2.0 * (q.z * x - q.x * z);
    const double tz = 2.0 * (q.x * y - q.y * x);
    return {x + q.w * tx + (q.y * tz - q.z * ty),
            y + q.w * ty + (q.z * tx - q.x * tz),
            z + q.w * tz + (q.x * ty - q.y * tx)};
}

BuildWorldPoint make_world_point(double x,
                                 double y,
                                 double z,
                                 const e57::Data3D& scan,
                                 bool apply_pose,
                                 bool& pose_applied) {
    BuildWorldPoint point;
    if (apply_pose) {
        Quaternion q{scan.pose.rotation.w,
                     scan.pose.rotation.x,
                     scan.pose.rotation.y,
                     scan.pose.rotation.z};
        if (normalize(q) &&
            finite3(scan.pose.translation.x,
                    scan.pose.translation.y,
                    scan.pose.translation.z)) {
            const std::array<double, 3> rotated =
                rotate_by_quaternion(q, x, y, z);
            point.x = rotated[0] + scan.pose.translation.x;
            point.y = rotated[1] + scan.pose.translation.y;
            point.z = rotated[2] + scan.pose.translation.z;
            pose_applied = true;
            return point;
        }
    }
    point.x = x;
    point.y = y;
    point.z = z;
    return point;
}

void store_scan_metadata(MetadataBlock& metadata,
                         const e57::Data3D& scan,
                         std::uint64_t index,
                         std::uint64_t point_count) {
    const std::string prefix = "e57.scan." + std::to_string(index) + ".";
    metadata.set_uint64(prefix + "point_count", point_count);
    if (!scan.name.empty()) {
        metadata.set_string(prefix + "name", scan.name);
    }
    if (!scan.guid.empty()) {
        metadata.set_string(prefix + "guid", scan.guid);
    }
    if (!scan.description.empty()) {
        metadata.set_string(prefix + "description", scan.description);
    }
    if (!scan.sensorVendor.empty()) {
        metadata.set_string(prefix + "sensor_vendor", scan.sensorVendor);
    }
    if (!scan.sensorModel.empty()) {
        metadata.set_string(prefix + "sensor_model", scan.sensorModel);
    }
    if (!scan.sensorSerialNumber.empty()) {
        metadata.set_string(prefix + "sensor_serial_number",
                            scan.sensorSerialNumber);
    }
    metadata.set_float64(prefix + "pose.translation.x",
                         scan.pose.translation.x);
    metadata.set_float64(prefix + "pose.translation.y",
                         scan.pose.translation.y);
    metadata.set_float64(prefix + "pose.translation.z",
                         scan.pose.translation.z);
    metadata.set_float64(prefix + "pose.rotation.w", scan.pose.rotation.w);
    metadata.set_float64(prefix + "pose.rotation.x", scan.pose.rotation.x);
    metadata.set_float64(prefix + "pose.rotation.y", scan.pose.rotation.y);
    metadata.set_float64(prefix + "pose.rotation.z", scan.pose.rotation.z);
}

struct E57ScanPreflight {
    e57::Data3D scan;
    std::uint64_t point_count = 0;
    bool has_cartesian = false;
};

struct PointBounds {
    IntVector3 min;
    IntVector3 max;
};

struct CellKey {
    std::uint32_t x = 0;
    std::uint32_t y = 0;
    std::uint32_t z = 0;

    [[nodiscard]] bool operator<(const CellKey& other) const noexcept {
        if (x != other.x) {
            return x < other.x;
        }
        if (y != other.y) {
            return y < other.y;
        }
        return z < other.z;
    }
};

struct AxisTiling {
    std::int64_t min = 0;
    std::int64_t max = 0;
    std::uint64_t cell_size = 1;
};

struct SpatialGrid {
    PointBounds bounds{};
    AxisTiling x_axis{};
    AxisTiling y_axis{};
    AxisTiling z_axis{};
    std::uint32_t cells_per_axis = 1;
};

struct StreamedTilePayload {
    std::filesystem::path path;
    SpatialNodeDescriptor node{};
    std::uint64_t point_count = 0;
};

class TempTileDirectory {
public:
    explicit TempTileDirectory(std::filesystem::path path)
        : path_(std::move(path)) {
        std::filesystem::remove_all(path_);
        std::filesystem::create_directories(path_);
    }

    ~TempTileDirectory() {
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }

    TempTileDirectory(const TempTileDirectory&) = delete;
    TempTileDirectory& operator=(const TempTileDirectory&) = delete;

    [[nodiscard]] const std::filesystem::path& path() const noexcept {
        return path_;
    }

private:
    std::filesystem::path path_;
};

void checked_add_assign(std::uint64_t& total,
                        std::uint64_t value,
                        const char* message) {
    if (value > std::numeric_limits<std::uint64_t>::max() - total) {
        throw E57Error(message);
    }
    total += value;
}

std::uint64_t saturating_add_u64(std::uint64_t lhs,
                                 std::uint64_t rhs) noexcept {
    if (rhs > std::numeric_limits<std::uint64_t>::max() - lhs) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return lhs + rhs;
}

std::uint64_t saturating_multiply_u64(std::uint64_t lhs,
                                      std::uint64_t rhs) noexcept {
    if (lhs != 0 &&
        rhs > std::numeric_limits<std::uint64_t>::max() / lhs) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return lhs * rhs;
}

std::filesystem::path make_temp_tile_directory(
    const std::filesystem::path& output_path,
    const std::filesystem::path& requested_temp_dir) {
    std::filesystem::path parent = requested_temp_dir;
    if (parent.empty()) {
        parent = output_path.parent_path();
    }
    if (parent.empty()) {
        parent = std::filesystem::current_path();
    }
    return parent / (output_path.filename().string() + ".e57-chunks.tmp");
}

void remove_temp_file_ignoring_errors(const std::filesystem::path& path) {
    std::error_code ignored;
    std::filesystem::remove(path, ignored);
}

void throw_if_invalid(ValidationResult result) {
    if (!result.ok()) {
        throw OpxFormatError(std::move(result));
    }
}

std::int64_t checked_delta(std::int64_t value, std::int64_t origin) {
    if (value < origin) {
        throw E57Error("E57 chunk coordinate is outside its tile origin.");
    }
    const std::uint64_t delta = static_cast<std::uint64_t>(value - origin);
    if (delta >
        static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
        throw E57Error("E57 chunk coordinate delta exceeds int64.");
    }
    return static_cast<std::int64_t>(delta);
}

std::uint64_t coordinate_delta(std::int64_t value, std::int64_t minimum) {
    if (value < minimum) {
        throw E57Error("E57 coordinate is outside the expected grid range.");
    }
    if (minimum < 0) {
        return static_cast<std::uint64_t>(value) +
               static_cast<std::uint64_t>(-(minimum + 1)) + 1U;
    }
    return static_cast<std::uint64_t>(value - minimum);
}

std::uint64_t inclusive_axis_width(std::int64_t minimum,
                                   std::int64_t maximum) {
    const std::uint64_t delta = coordinate_delta(maximum, minimum);
    if (delta == std::numeric_limits<std::uint64_t>::max()) {
        throw E57Error("E57 spatial grid axis range is too large.");
    }
    return delta + 1U;
}

AxisTiling make_axis_tiling(std::int64_t minimum,
                            std::int64_t maximum,
                            std::uint32_t cells_per_axis) {
    if (cells_per_axis == 0) {
        throw E57Error("E57 spatial grid requires at least one cell per axis.");
    }
    const std::uint64_t width = inclusive_axis_width(minimum, maximum);
    const std::uint64_t divisor = cells_per_axis == 0 ? 1U : cells_per_axis;
    const std::uint64_t cell_size =
        std::max<std::uint64_t>(1U, (width + divisor - 1U) / divisor);
    return AxisTiling{minimum, maximum, cell_size};
}

std::uint32_t cell_coordinate(std::int64_t value,
                              const AxisTiling& axis,
                              std::uint32_t cells_per_axis) {
    if (value <= axis.min) {
        return 0;
    }
    if (value >= axis.max) {
        return cells_per_axis - 1U;
    }
    const std::uint64_t delta = coordinate_delta(value, axis.min);
    std::uint64_t coordinate = delta / axis.cell_size;
    if (coordinate >= cells_per_axis) {
        coordinate = cells_per_axis - 1U;
    }
    return static_cast<std::uint32_t>(coordinate);
}

CellKey cell_key_for_point(const BuildPoint& point, const SpatialGrid& grid) {
    return CellKey{cell_coordinate(point.x, grid.x_axis, grid.cells_per_axis),
                   cell_coordinate(point.y, grid.y_axis, grid.cells_per_axis),
                   cell_coordinate(point.z, grid.z_axis, grid.cells_per_axis)};
}

std::uint64_t cell_linear_index(const CellKey& key,
                                std::uint32_t cells_per_axis) {
    const std::uint64_t axis = cells_per_axis;
    return static_cast<std::uint64_t>(key.x) +
           static_cast<std::uint64_t>(key.y) * axis +
           static_cast<std::uint64_t>(key.z) * axis * axis;
}

std::uint32_t ceil_cuberoot(std::uint64_t value) {
    if (value <= 1) {
        return 1;
    }
    std::uint32_t root = 1;
    while (static_cast<std::uint64_t>(root) * root * root < value &&
           root < 1024U) {
        ++root;
    }
    return root;
}

std::uint32_t choose_e57_spatial_grid_axis(
    const E57ImportOptions& options,
    std::uint64_t declared_point_count) {
    if (options.tiling_mode == TilingMode::FixedGrid) {
        return std::max<std::uint32_t>(1U, options.tiles_per_axis);
    }
    const std::uint64_t target_tile_points =
        std::max<std::uint64_t>(1U, options.max_points_per_tile);
    const std::uint64_t target_cells =
        std::max<std::uint64_t>(
            1U, (declared_point_count + target_tile_points - 1U) /
                    target_tile_points);
    // A streamed grid is deliberately capped: it keeps temp file fan-out
    // bounded while still making very large E57 imports spatially coherent for
    // viewer/range loading. The cap is higher than early alpha builds so
    // billion-point datasets do not collapse into a few oversized cells before
    // the max_points_per_tile split is applied.
    return std::clamp<std::uint32_t>(ceil_cuberoot(target_cells), 1U, 64U);
}

bool has_valid_cartesian_bounds(const e57::CartesianBounds& bounds) noexcept {
    constexpr double kReasonableBound = 1.0e100;
    return std::isfinite(bounds.xMinimum) &&
           std::isfinite(bounds.xMaximum) &&
           std::isfinite(bounds.yMinimum) &&
           std::isfinite(bounds.yMaximum) &&
           std::isfinite(bounds.zMinimum) &&
           std::isfinite(bounds.zMaximum) &&
           bounds.xMinimum <= bounds.xMaximum &&
           bounds.yMinimum <= bounds.yMaximum &&
           bounds.zMinimum <= bounds.zMaximum &&
           std::abs(bounds.xMinimum) < kReasonableBound &&
           std::abs(bounds.xMaximum) < kReasonableBound &&
           std::abs(bounds.yMinimum) < kReasonableBound &&
           std::abs(bounds.yMaximum) < kReasonableBound &&
           std::abs(bounds.zMinimum) < kReasonableBound &&
           std::abs(bounds.zMaximum) < kReasonableBound;
}

BuildPoint convert_world_point(const BuildWorldPoint& point,
                               const CoordinateModel& model) {
    BuildPoint converted;
    converted.x = model.from_world_x(0.0, point.x);
    converted.y = model.from_world_y(0.0, point.y);
    converted.z = model.from_world_z(0.0, point.z);
    converted.classification = point.classification;
    converted.intensity = point.intensity;
    converted.return_number = point.return_number;
    converted.number_of_returns = point.number_of_returns;
    converted.scan_angle_rank = point.scan_angle_rank;
    converted.user_data = point.user_data;
    converted.point_source_id = point.point_source_id;
    converted.gps_time = point.gps_time;
    converted.red = point.red;
    converted.green = point.green;
    converted.blue = point.blue;
    converted.custom_attributes = point.custom_attributes;
    return converted;
}

void expand_bounds(PointBounds& bounds, const BuildPoint& point) {
    bounds.min.x = std::min(bounds.min.x, point.x);
    bounds.min.y = std::min(bounds.min.y, point.y);
    bounds.min.z = std::min(bounds.min.z, point.z);
    bounds.max.x = std::max(bounds.max.x, point.x);
    bounds.max.y = std::max(bounds.max.y, point.y);
    bounds.max.z = std::max(bounds.max.z, point.z);
}

void expand_bounds(PointBounds& bounds, const IntVector3& point) {
    bounds.min.x = std::min(bounds.min.x, point.x);
    bounds.min.y = std::min(bounds.min.y, point.y);
    bounds.min.z = std::min(bounds.min.z, point.z);
    bounds.max.x = std::max(bounds.max.x, point.x);
    bounds.max.y = std::max(bounds.max.y, point.y);
    bounds.max.z = std::max(bounds.max.z, point.z);
}

std::optional<PointBounds> scan_bounds_to_integer_bounds(
    const e57::Data3D& scan,
    const CoordinateModel& model,
    bool apply_pose) {
    if (!has_valid_cartesian_bounds(scan.cartesianBounds)) {
        return std::nullopt;
    }
    const e57::CartesianBounds& bounds = scan.cartesianBounds;
    std::optional<PointBounds> result;
    for (int xi = 0; xi < 2; ++xi) {
        for (int yi = 0; yi < 2; ++yi) {
            for (int zi = 0; zi < 2; ++zi) {
                bool pose_applied = false;
                const BuildWorldPoint world = make_world_point(
                    xi == 0 ? bounds.xMinimum : bounds.xMaximum,
                    yi == 0 ? bounds.yMinimum : bounds.yMaximum,
                    zi == 0 ? bounds.zMinimum : bounds.zMaximum,
                    scan,
                    apply_pose,
                    pose_applied);
                const BuildPoint integer_point =
                    convert_world_point(world, model);
                if (!result) {
                    result = PointBounds{
                        IntVector3{integer_point.x,
                                   integer_point.y,
                                   integer_point.z},
                        IntVector3{integer_point.x,
                                   integer_point.y,
                                   integer_point.z}};
                } else {
                    expand_bounds(*result, integer_point);
                }
            }
        }
    }
    return result;
}

std::optional<PointBounds> make_preflight_bounds(
    const std::vector<E57ScanPreflight>& scans,
    const CoordinateModel& model,
    bool apply_pose) {
    std::optional<PointBounds> result;
    for (const E57ScanPreflight& scan : scans) {
        if (!scan.has_cartesian || scan.point_count == 0) {
            continue;
        }
        const std::optional<PointBounds> scan_bounds =
            scan_bounds_to_integer_bounds(scan.scan, model, apply_pose);
        if (!scan_bounds) {
            return std::nullopt;
        }
        if (!result) {
            result = *scan_bounds;
        } else {
            expand_bounds(*result, scan_bounds->min);
            expand_bounds(*result, scan_bounds->max);
        }
    }
    return result;
}

SpatialGrid make_spatial_grid(const PointBounds& bounds,
                              std::uint32_t cells_per_axis) {
    return SpatialGrid{bounds,
                       make_axis_tiling(bounds.min.x,
                                        bounds.max.x,
                                        cells_per_axis),
                       make_axis_tiling(bounds.min.y,
                                        bounds.max.y,
                                        cells_per_axis),
                       make_axis_tiling(bounds.min.z,
                                        bounds.max.z,
                                        cells_per_axis),
                       cells_per_axis};
}

PointBounds compute_bounds(const std::vector<BuildPoint>& points) {
    PointBounds bounds{IntVector3{points.front().x,
                                  points.front().y,
                                  points.front().z},
                       IntVector3{points.front().x,
                                  points.front().y,
                                  points.front().z}};
    for (const BuildPoint& point : points) {
        bounds.min.x = std::min(bounds.min.x, point.x);
        bounds.min.y = std::min(bounds.min.y, point.y);
        bounds.min.z = std::min(bounds.min.z, point.z);
        bounds.max.x = std::max(bounds.max.x, point.x);
        bounds.max.y = std::max(bounds.max.y, point.y);
        bounds.max.z = std::max(bounds.max.z, point.z);
    }
    return bounds;
}

AttributeSchema make_e57_attribute_schema(const std::vector<E57ScanPreflight>& scans) {
    bool has_intensity = false;
    bool has_color = false;
    bool has_timestamp = false;
    bool has_row = false;
    bool has_column = false;
    bool has_return_index = false;
    bool has_return_count = false;
    for (const E57ScanPreflight& scan : scans) {
        const auto& fields = scan.scan.pointFields;
        has_intensity = has_intensity || fields.intensityField;
        has_color = has_color ||
            (fields.colorRedField && fields.colorGreenField &&
             fields.colorBlueField);
        has_timestamp = has_timestamp || fields.timeStampField;
        has_row = has_row || fields.rowIndexField;
        has_column = has_column || fields.columnIndexField;
        has_return_index = has_return_index || fields.returnIndexField;
        has_return_count = has_return_count || fields.returnCountField;
    }

    AttributeSchema schema;
    if (has_intensity) {
        schema.add_uint16("intensity");
    }
    if (has_return_index) {
        schema.add_uint8("return_number");
    }
    if (has_return_count) {
        schema.add_uint8("number_of_returns");
    }
    if (has_timestamp) {
        schema.add_float64("gps_time");
    }
    if (has_color) {
        schema.add_uint16("red");
        schema.add_uint16("green");
        schema.add_uint16("blue");
    }
    if (has_row) {
        schema.add_uint32("row_index");
    }
    if (has_column) {
        schema.add_uint32("column_index");
    }
    throw_if_invalid(validate_attribute_schema(schema));
    return schema;
}

void append_unsigned_stream(PointTile& tile,
                            const std::string& name,
                            AttributeType type,
                            const std::vector<std::uint64_t>& values) {
    AttributeValueStream stream;
    stream.attribute_name = name;
    stream.type = type;
    stream.unsigned_values = values;
    tile.attribute_streams.push_back(std::move(stream));
}

void append_float_stream(PointTile& tile,
                         const std::string& name,
                         const std::vector<double>& values) {
    AttributeValueStream stream;
    stream.attribute_name = name;
    stream.type = AttributeType::Float64;
    stream.float_values = values;
    tile.attribute_streams.push_back(std::move(stream));
}

PointTile make_streamed_point_tile(const std::vector<BuildPoint>& points,
                                   const AttributeSchema& schema,
                                   CompressionCodec compression) {
    if (points.empty()) {
        throw E57Error("Cannot create an empty E57 PointTile chunk.");
    }
    const PointBounds bounds = compute_bounds(points);
    PointTile tile;
    tile.point_count = static_cast<std::uint64_t>(points.size());
    tile.schema = schema;
    tile.tile_origin = bounds.min;
    tile.tile_bbox_min_delta = {0, 0, 0};
    tile.tile_bbox_max_delta = {
        checked_delta(bounds.max.x, bounds.min.x),
        checked_delta(bounds.max.y, bounds.min.y),
        checked_delta(bounds.max.z, bounds.min.z)};
    const std::int64_t i32_max =
        static_cast<std::int64_t>(std::numeric_limits<std::int32_t>::max());
    const bool use_i32 = tile.tile_bbox_max_delta.x <= i32_max &&
                         tile.tile_bbox_max_delta.y <= i32_max &&
                         tile.tile_bbox_max_delta.z <= i32_max;
    tile.position_delta_type = use_i32 ? PositionDeltaType::Int32
                                       : PositionDeltaType::Int64;
    if (use_i32) {
        tile.positions.x_i32.reserve(points.size());
        tile.positions.y_i32.reserve(points.size());
        tile.positions.z_i32.reserve(points.size());
        for (const BuildPoint& point : points) {
            tile.positions.x_i32.push_back(static_cast<std::int32_t>(
                checked_delta(point.x, bounds.min.x)));
            tile.positions.y_i32.push_back(static_cast<std::int32_t>(
                checked_delta(point.y, bounds.min.y)));
            tile.positions.z_i32.push_back(static_cast<std::int32_t>(
                checked_delta(point.z, bounds.min.z)));
        }
    } else {
        tile.positions.x_i64.reserve(points.size());
        tile.positions.y_i64.reserve(points.size());
        tile.positions.z_i64.reserve(points.size());
        for (const BuildPoint& point : points) {
            tile.positions.x_i64.push_back(
                checked_delta(point.x, bounds.min.x));
            tile.positions.y_i64.push_back(
                checked_delta(point.y, bounds.min.y));
            tile.positions.z_i64.push_back(
                checked_delta(point.z, bounds.min.z));
        }
    }

    for (const AttributeDescriptor& attribute : schema.attributes) {
        if (attribute.name == "intensity") {
            std::vector<std::uint64_t> values;
            values.reserve(points.size());
            for (const BuildPoint& point : points) {
                values.push_back(point.intensity.value_or(0));
            }
            append_unsigned_stream(tile, attribute.name, attribute.type, values);
        } else if (attribute.name == "return_number") {
            std::vector<std::uint64_t> values;
            values.reserve(points.size());
            for (const BuildPoint& point : points) {
                values.push_back(point.return_number.value_or(0));
            }
            append_unsigned_stream(tile, attribute.name, attribute.type, values);
        } else if (attribute.name == "number_of_returns") {
            std::vector<std::uint64_t> values;
            values.reserve(points.size());
            for (const BuildPoint& point : points) {
                values.push_back(point.number_of_returns.value_or(0));
            }
            append_unsigned_stream(tile, attribute.name, attribute.type, values);
        } else if (attribute.name == "gps_time") {
            std::vector<double> values;
            values.reserve(points.size());
            for (const BuildPoint& point : points) {
                values.push_back(point.gps_time.value_or(0.0));
            }
            append_float_stream(tile, attribute.name, values);
        } else if (attribute.name == "red") {
            std::vector<std::uint64_t> values;
            values.reserve(points.size());
            for (const BuildPoint& point : points) {
                values.push_back(point.red.value_or(0));
            }
            append_unsigned_stream(tile, attribute.name, attribute.type, values);
        } else if (attribute.name == "green") {
            std::vector<std::uint64_t> values;
            values.reserve(points.size());
            for (const BuildPoint& point : points) {
                values.push_back(point.green.value_or(0));
            }
            append_unsigned_stream(tile, attribute.name, attribute.type, values);
        } else if (attribute.name == "blue") {
            std::vector<std::uint64_t> values;
            values.reserve(points.size());
            for (const BuildPoint& point : points) {
                values.push_back(point.blue.value_or(0));
            }
            append_unsigned_stream(tile, attribute.name, attribute.type, values);
        } else if (attribute.name == "row_index" ||
                   attribute.name == "column_index") {
            std::vector<std::uint64_t> values(points.size(), 0);
            for (std::size_t i = 0; i < points.size(); ++i) {
                for (const AttributeValueStream& custom :
                     points[i].custom_attributes) {
                    if (custom.attribute_name == attribute.name &&
                        !custom.unsigned_values.empty()) {
                        values[i] = custom.unsigned_values.front();
                        break;
                    }
                }
            }
            append_unsigned_stream(tile, attribute.name, attribute.type, values);
        }
    }

    if (compression != CompressionCodec::None && is_codec_supported(compression)) {
        for (const AttributeDescriptor& attribute : schema.attributes) {
            if (attribute.type == AttributeType::UInt8 ||
                attribute.type == AttributeType::Int8) {
                set_point_tile_attribute_compression(tile,
                                                     attribute.name,
                                                     compression);
            }
        }
    }

    throw_if_invalid(validate_point_tile(tile));
    return tile;
}

constexpr std::size_t kMaxStagedE57PointBytes = 64U;

std::uint64_t estimate_e57_chunk_memory(std::uint64_t chunk_size) {
    constexpr std::uint64_t approximate_bytes_per_point =
        sizeof(BuildWorldPoint) + sizeof(BuildPoint) + 160U +
        kMaxStagedE57PointBytes;
    if (chunk_size >
        std::numeric_limits<std::uint64_t>::max() /
            approximate_bytes_per_point) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return chunk_size * approximate_bytes_per_point;
}

std::uint64_t staged_e57_point_byte_size(const AttributeSchema& schema) {
    std::uint64_t total = 3U * static_cast<std::uint64_t>(sizeof(std::int64_t));
    for (const AttributeDescriptor& attribute : schema.attributes) {
        const std::uint64_t component_bytes =
            saturating_multiply_u64(attribute.component_count,
                                    attribute_type_size(attribute.type));
        total = saturating_add_u64(total, component_bytes);
    }
    return total;
}

std::uint64_t estimate_e57_temp_storage_bytes(std::uint64_t point_count,
                                              const AttributeSchema& schema,
                                              bool spatial_grid) {
    const std::uint64_t per_point =
        std::max<std::uint64_t>(staged_e57_point_byte_size(schema), 1U);
    // Spatial-grid import first bins raw point records into temporary cells,
    // then materializes final PointTile payloads. Sequential fallback only
    // stages the final PointTile payloads. This is an estimate rather than a
    // format contract because per-stream headers and padding vary by schema.
    const std::uint64_t copies = spatial_grid ? 2U : 1U;
    const std::uint64_t point_bytes =
        saturating_multiply_u64(point_count,
                                saturating_multiply_u64(per_point, copies));
    const std::uint64_t overhead =
        std::max<std::uint64_t>(16U * 1024U * 1024U, point_bytes / 20U);
    return saturating_add_u64(point_bytes, overhead);
}

template <typename ChunkConsumer>
std::uint64_t read_scan_points_chunked(e57::Reader& reader,
                                       std::int64_t scan_index,
                                       const e57::Data3D& scan,
                                       std::uint64_t point_count,
                                       const CoordinateModel& model,
                                       const E57ImportOptions& options,
                                       E57ImportReport& report,
                                       ChunkConsumer&& on_chunk) {
    const auto& fields = scan.pointFields;
    if (!fields.cartesianXField || !fields.cartesianYField ||
        !fields.cartesianZField) {
        if (fields.sphericalRangeField || fields.sphericalAzimuthField ||
            fields.sphericalElevationField) {
            append_unique(report.skipped_fields, "spherical_coordinates");
            report.warnings.push_back(
                "E57 scan " + std::to_string(scan_index) +
                " uses spherical coordinates; OPX records the scan "
                "metadata but defers spherical-to-Cartesian import.");
            return 0;
        }
        append_unique(report.skipped_fields, "coordinates");
        report.warnings.push_back("E57 scan " + std::to_string(scan_index) +
                                  " does not provide supported point "
                                  "coordinates and was skipped.");
        return 0;
    }
    report.coordinate_source = "cartesian";
    if (point_count == 0) {
        return 0;
    }
    if (options.chunk_size == 0) {
        throw E57Error("E57 import chunk size must be greater than zero.");
    }
    if (options.chunk_size >
        static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max())) {
        throw E57Error("E57 import chunk size is too large on this platform.");
    }
    if (options.max_memory_mb != 0) {
        const std::uint64_t memory_limit =
            options.max_memory_mb >
                    std::numeric_limits<std::uint64_t>::max() / (1024U * 1024U)
                ? std::numeric_limits<std::uint64_t>::max()
                : options.max_memory_mb * 1024U * 1024U;
        const std::uint64_t estimated_memory =
            estimate_e57_chunk_memory(options.chunk_size);
        if (estimated_memory > memory_limit) {
            throw E57Error("E57 import chunk memory estimate " +
                           std::to_string(estimated_memory) +
                           " bytes exceeds --max-memory-mb " +
                           std::to_string(options.max_memory_mb) + ".");
        }
    }

    const std::size_t buffer_size = static_cast<std::size_t>(
        std::min<std::uint64_t>(point_count, options.chunk_size));
    std::vector<double> x(buffer_size);
    std::vector<double> y(buffer_size);
    std::vector<double> z(buffer_size);
    std::vector<std::int8_t> cartesian_invalid(buffer_size);
    std::vector<double> intensity(buffer_size);
    std::vector<std::int8_t> intensity_invalid(buffer_size);
    std::vector<std::uint16_t> red(buffer_size);
    std::vector<std::uint16_t> green(buffer_size);
    std::vector<std::uint16_t> blue(buffer_size);
    std::vector<std::int8_t> color_invalid(buffer_size);
    std::vector<double> timestamp(buffer_size);
    std::vector<std::int8_t> timestamp_invalid(buffer_size);
    std::vector<std::int32_t> row_index(buffer_size);
    std::vector<std::int32_t> column_index(buffer_size);
    std::vector<std::int8_t> return_index(buffer_size);
    std::vector<std::int8_t> return_count(buffer_size);

    // libE57Format 3.3's MinGW import library does not expose the
    // Data3DPointsData_t destructor. These buffers are non-owning pointers to
    // std::vector storage, so OPX intentionally skips that no-op destructor and
    // releases only the wrapper storage.
    std::unique_ptr<void, void (*)(void*)> buffers_storage(
        ::operator new(sizeof(e57::Data3DPointsDouble)),
        [](void* pointer) { ::operator delete(pointer); });
    auto* buffers_ptr =
        new (buffers_storage.get()) e57::Data3DPointsDouble();
    e57::Data3DPointsDouble& buffers = *buffers_ptr;
    buffers.cartesianX = x.data();
    buffers.cartesianY = y.data();
    buffers.cartesianZ = z.data();
    if (fields.cartesianInvalidStateField) {
        buffers.cartesianInvalidState = cartesian_invalid.data();
    }
    if (fields.intensityField) {
        buffers.intensity = intensity.data();
        append_unique(report.imported_attributes, "intensity");
    }
    if (fields.isIntensityInvalidField) {
        buffers.isIntensityInvalid = intensity_invalid.data();
    }
    if (fields.colorRedField && fields.colorGreenField &&
        fields.colorBlueField) {
        buffers.colorRed = red.data();
        buffers.colorGreen = green.data();
        buffers.colorBlue = blue.data();
        append_unique(report.imported_attributes, "red");
        append_unique(report.imported_attributes, "green");
        append_unique(report.imported_attributes, "blue");
    }
    if (fields.isColorInvalidField) {
        buffers.isColorInvalid = color_invalid.data();
    }
    if (fields.timeStampField) {
        buffers.timeStamp = timestamp.data();
        append_unique(report.imported_attributes, "gps_time");
    }
    if (fields.isTimeStampInvalidField) {
        buffers.isTimeStampInvalid = timestamp_invalid.data();
    }
    if (fields.rowIndexField) {
        buffers.rowIndex = row_index.data();
        append_unique(report.imported_attributes, "row_index");
    }
    if (fields.columnIndexField) {
        buffers.columnIndex = column_index.data();
        append_unique(report.imported_attributes, "column_index");
    }
    if (fields.returnIndexField) {
        buffers.returnIndex = return_index.data();
        append_unique(report.imported_attributes, "return_number");
    }
    if (fields.returnCountField) {
        buffers.returnCount = return_count.data();
        append_unique(report.imported_attributes, "number_of_returns");
    }

    e57::CompressedVectorReader point_reader =
        reader.SetUpData3DPointsData(scan_index, buffer_size, buffers);
    std::uint64_t consumed = 0;
    std::uint64_t imported = 0;
    std::uint64_t skipped_invalid = 0;
    std::uint64_t chunk_index = 0;
    bool pose_applied = false;
    while (consumed < point_count) {
        poll_e57_import_cancellation(options, consumed, true);
        const unsigned read_count = point_reader.read();
        if (read_count == 0) {
            break;
        }
        std::vector<BuildPoint> chunk_points;
        chunk_points.reserve(read_count);
        for (unsigned i = 0; i < read_count; ++i) {
            if (fields.cartesianInvalidStateField &&
                cartesian_invalid[i] != 0) {
                ++skipped_invalid;
                continue;
            }
            if (!finite3(x[i], y[i], z[i])) {
                ++skipped_invalid;
                continue;
            }
            BuildWorldPoint point = make_world_point(
                x[i], y[i], z[i], scan, options.apply_scan_pose, pose_applied);
            if (fields.intensityField &&
                (!fields.isIntensityInvalidField ||
                 intensity_invalid[i] == 0)) {
                point.intensity = clamp_to_u16(
                    normalized_intensity(intensity[i],
                                         scan.intensityLimits));
            }
            if (fields.colorRedField && fields.colorGreenField &&
                fields.colorBlueField &&
                (!fields.isColorInvalidField || color_invalid[i] == 0)) {
                point.red = red[i];
                point.green = green[i];
                point.blue = blue[i];
            }
            if (fields.timeStampField &&
                (!fields.isTimeStampInvalidField ||
                 timestamp_invalid[i] == 0) &&
                std::isfinite(timestamp[i])) {
                point.gps_time = timestamp[i];
            }
            if (fields.rowIndexField && row_index[i] >= 0) {
                point.custom_attributes.push_back(make_uint32_attribute(
                    "row_index", static_cast<std::uint32_t>(row_index[i])));
            }
            if (fields.columnIndexField && column_index[i] >= 0) {
                point.custom_attributes.push_back(make_uint32_attribute(
                    "column_index",
                    static_cast<std::uint32_t>(column_index[i])));
            }
            if (fields.returnIndexField && return_index[i] >= 0) {
                point.return_number =
                    static_cast<std::uint8_t>(return_index[i] + 1);
            }
            if (fields.returnCountField && return_count[i] >= 0) {
                point.number_of_returns =
                    static_cast<std::uint8_t>(return_count[i]);
            }
            chunk_points.push_back(convert_world_point(point, model));
        }
        if (!chunk_points.empty()) {
            imported += static_cast<std::uint64_t>(chunk_points.size());
            if (options.progress_callback) {
                PointCloudImportProgress progress;
                progress.phase = PointCloudImportProgressPhase::ChunkImport;
                progress.message =
                    "Imported E57 scan " + std::to_string(scan_index) +
                    " chunk " + std::to_string(chunk_index) + ".";
                progress.current =
                    std::min<std::uint64_t>(consumed + read_count,
                                            point_count);
                progress.total = point_count;
                progress.scan_index = static_cast<std::uint64_t>(scan_index);
                progress.chunk_index = chunk_index;
                progress.imported_points = imported;
                progress.percent =
                    (static_cast<double>(progress.current) /
                     static_cast<double>(point_count)) *
                    100.0;
                options.progress_callback(progress);
            }
            on_chunk(std::move(chunk_points));
        }
        consumed += read_count;
        ++chunk_index;
    }
    point_reader.close();
    if (consumed != point_count) {
        throw E57Error("E57 point payload ended before the declared scan "
                       "point count.");
    }
    if (skipped_invalid != 0) {
        report.warnings.push_back("Skipped " + std::to_string(skipped_invalid) +
                                  " invalid E57 points in scan " +
                                  std::to_string(scan_index) + ".");
    }
    if (pose_applied) {
        report.pose_status = "imported";
        ++report.pose_count;
    }
    return imported;
}

StreamedTilePayload stage_streamed_point_tile(
    PointTile tile,
    const std::filesystem::path& temp_directory,
    std::uint64_t tile_index) {
    StreamedTilePayload payload;
    payload.point_count = tile.point_count;
    payload.path = temp_directory /
        ("e57-point-tile-" + std::to_string(tile_index) + ".opxtile");

    SpatialNodeDescriptor node;
    node.node_id = tile_index;
    node.parent_node_id = 0;
    node.lod_level = 0;
    node.child_mask = 0;
    node.bbox_min = {tile.tile_origin.x + tile.tile_bbox_min_delta.x,
                     tile.tile_origin.y + tile.tile_bbox_min_delta.y,
                     tile.tile_origin.z + tile.tile_bbox_min_delta.z};
    node.bbox_max = {tile.tile_origin.x + tile.tile_bbox_max_delta.x,
                     tile.tile_origin.y + tile.tile_bbox_max_delta.y,
                     tile.tile_origin.z + tile.tile_bbox_max_delta.z};
    node.point_count = tile.point_count;
    payload.node = node;

    std::ofstream output(payload.path, std::ios::binary | std::ios::trunc);
    if (!output) {
        throw io::BinaryIoError("Failed to stage E57 PointTile chunk.");
    }
    write_point_tile(output, tile);
    output.close();
    if (!output) {
        throw io::BinaryIoError("Failed while staging E57 PointTile chunk.");
    }
    return payload;
}

StreamedTilePayload stage_streamed_point_tile(
    const std::vector<BuildPoint>& points,
    const AttributeSchema& schema,
    CompressionCodec compression,
    const std::filesystem::path& temp_directory,
    std::uint64_t tile_index) {
    return stage_streamed_point_tile(
        make_streamed_point_tile(points, schema, compression),
        temp_directory,
        tile_index);
}

struct StagedE57PointLayout {
    bool intensity = false;
    bool return_number = false;
    bool number_of_returns = false;
    bool gps_time = false;
    bool red = false;
    bool green = false;
    bool blue = false;
    bool row_index = false;
    bool column_index = false;
    std::size_t record_size = 3U * sizeof(std::int64_t);
};

StagedE57PointLayout make_staged_e57_point_layout(
    const AttributeSchema& schema) {
    StagedE57PointLayout layout;
    for (const AttributeDescriptor& attribute : schema.attributes) {
        if (attribute.component_count != 1U) {
            throw E57Error("Staged E57 attributes must have one component.");
        }
        const std::size_t attribute_size =
            static_cast<std::size_t>(attribute_type_size(attribute.type)) *
            attribute.component_count;
        if (attribute.name == "intensity") {
            layout.intensity = true;
        } else if (attribute.name == "return_number") {
            layout.return_number = true;
        } else if (attribute.name == "number_of_returns") {
            layout.number_of_returns = true;
        } else if (attribute.name == "gps_time") {
            layout.gps_time = true;
        } else if (attribute.name == "red") {
            layout.red = true;
        } else if (attribute.name == "green") {
            layout.green = true;
        } else if (attribute.name == "blue") {
            layout.blue = true;
        } else if (attribute.name == "row_index") {
            layout.row_index = true;
        } else if (attribute.name == "column_index") {
            layout.column_index = true;
        } else {
            throw E57Error("Unsupported staged E57 attribute: " +
                           attribute.name + ".");
        }
        if (attribute_size >
            kMaxStagedE57PointBytes - layout.record_size) {
            throw E57Error("Staged E57 point record is too large.");
        }
        layout.record_size += attribute_size;
    }
    return layout;
}

std::uint32_t custom_uint32_value(const BuildPoint& point,
                                  const std::string& name) {
    for (const AttributeValueStream& stream : point.custom_attributes) {
        if (stream.attribute_name == name &&
            !stream.unsigned_values.empty()) {
            return static_cast<std::uint32_t>(
                std::min<std::uint64_t>(stream.unsigned_values.front(),
                                        std::numeric_limits<std::uint32_t>::max()));
        }
    }
    return 0;
}

void append_staged_u8(std::uint8_t* bytes,
                      std::size_t& offset,
                      std::uint8_t value) {
    bytes[offset++] = value;
}

void append_staged_u16(
    std::uint8_t* bytes,
    std::size_t& offset,
    std::uint16_t value) {
    bytes[offset++] = static_cast<std::uint8_t>(value & 0xffU);
    bytes[offset++] = static_cast<std::uint8_t>((value >> 8U) & 0xffU);
}

void append_staged_u32(
    std::uint8_t* bytes,
    std::size_t& offset,
    std::uint32_t value) {
    for (std::size_t i = 0; i < sizeof(value); ++i) {
        bytes[offset++] =
            static_cast<std::uint8_t>((value >> (i * 8U)) & 0xffU);
    }
}

void append_staged_u64(
    std::uint8_t* bytes,
    std::size_t& offset,
    std::uint64_t value) {
    for (std::size_t i = 0; i < sizeof(value); ++i) {
        bytes[offset++] =
            static_cast<std::uint8_t>((value >> (i * 8U)) & 0xffU);
    }
}

std::uint8_t consume_staged_u8(
    const std::uint8_t* bytes,
    std::size_t& offset) {
    return bytes[offset++];
}

std::uint16_t consume_staged_u16(
    const std::uint8_t* bytes,
    std::size_t& offset) {
    const std::uint16_t value =
        static_cast<std::uint16_t>(bytes[offset]) |
        (static_cast<std::uint16_t>(bytes[offset + 1U]) << 8U);
    offset += sizeof(value);
    return value;
}

std::uint32_t consume_staged_u32(
    const std::uint8_t* bytes,
    std::size_t& offset) {
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < sizeof(value); ++i) {
        value |= static_cast<std::uint32_t>(bytes[offset++]) << (i * 8U);
    }
    return value;
}

std::uint64_t consume_staged_u64(
    const std::uint8_t* bytes,
    std::size_t& offset) {
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < sizeof(value); ++i) {
        value |= static_cast<std::uint64_t>(bytes[offset++]) << (i * 8U);
    }
    return value;
}

void encode_staged_e57_point(std::uint8_t* bytes,
                             std::size_t byte_count,
                             const BuildPoint& point,
                             const StagedE57PointLayout& layout) {
    if (byte_count < layout.record_size ||
        layout.record_size > kMaxStagedE57PointBytes) {
        throw io::BinaryIoError("Invalid staged E57 point buffer size.");
    }
    std::size_t offset = 0;
    append_staged_u64(bytes, offset, std::bit_cast<std::uint64_t>(point.x));
    append_staged_u64(bytes, offset, std::bit_cast<std::uint64_t>(point.y));
    append_staged_u64(bytes, offset, std::bit_cast<std::uint64_t>(point.z));
    if (layout.intensity) {
        append_staged_u16(bytes, offset, point.intensity.value_or(0));
    }
    if (layout.return_number) {
        append_staged_u8(bytes, offset, point.return_number.value_or(0));
    }
    if (layout.number_of_returns) {
        append_staged_u8(bytes, offset, point.number_of_returns.value_or(0));
    }
    if (layout.gps_time) {
        append_staged_u64(
            bytes,
            offset,
            std::bit_cast<std::uint64_t>(point.gps_time.value_or(0.0)));
    }
    if (layout.red) {
        append_staged_u16(bytes, offset, point.red.value_or(0));
    }
    if (layout.green) {
        append_staged_u16(bytes, offset, point.green.value_or(0));
    }
    if (layout.blue) {
        append_staged_u16(bytes, offset, point.blue.value_or(0));
    }
    if (layout.row_index) {
        append_staged_u32(bytes,
                          offset,
                          custom_uint32_value(point, "row_index"));
    }
    if (layout.column_index) {
        append_staged_u32(bytes,
                          offset,
                          custom_uint32_value(point, "column_index"));
    }
    if (offset != layout.record_size || offset > byte_count) {
        throw io::BinaryIoError("Invalid staged E57 point layout.");
    }
    // Temporary spatial records are explicit little-endian bytes. They are
    // never raw BuildPoint dumps, so compiler ABI changes cannot alter them.
}

std::size_t staged_e57_byte_count(std::size_t point_count,
                                  std::size_t record_size) {
    if (record_size == 0 ||
        point_count > std::numeric_limits<std::size_t>::max() / record_size) {
        throw E57Error("Staged E57 point byte count exceeds this platform.");
    }
    return point_count * record_size;
}

void append_staged_attribute_value(AttributeValueStream& stream,
                                   const std::uint8_t* bytes,
                                   std::size_t& offset) {
    switch (stream.type) {
    case AttributeType::Int8:
        stream.signed_values.push_back(
            std::bit_cast<std::int8_t>(consume_staged_u8(bytes, offset)));
        break;
    case AttributeType::UInt8:
        stream.unsigned_values.push_back(consume_staged_u8(bytes, offset));
        break;
    case AttributeType::Int16:
        stream.signed_values.push_back(
            std::bit_cast<std::int16_t>(consume_staged_u16(bytes, offset)));
        break;
    case AttributeType::UInt16:
        stream.unsigned_values.push_back(consume_staged_u16(bytes, offset));
        break;
    case AttributeType::Int32:
        stream.signed_values.push_back(
            std::bit_cast<std::int32_t>(consume_staged_u32(bytes, offset)));
        break;
    case AttributeType::UInt32:
        stream.unsigned_values.push_back(consume_staged_u32(bytes, offset));
        break;
    case AttributeType::Int64:
        stream.signed_values.push_back(
            std::bit_cast<std::int64_t>(consume_staged_u64(bytes, offset)));
        break;
    case AttributeType::UInt64:
        stream.unsigned_values.push_back(consume_staged_u64(bytes, offset));
        break;
    case AttributeType::Float32:
        stream.float_values.push_back(
            std::bit_cast<float>(consume_staged_u32(bytes, offset)));
        break;
    case AttributeType::Float64:
        stream.float_values.push_back(
            std::bit_cast<double>(consume_staged_u64(bytes, offset)));
        break;
    }
}

PointTile make_streamed_point_tile_from_staged_records(
    const std::vector<std::uint8_t>& encoded_points,
    std::size_t point_count,
    const AttributeSchema& schema,
    const StagedE57PointLayout& layout,
    CompressionCodec compression) {
    if (point_count == 0 ||
        encoded_points.size() !=
            staged_e57_byte_count(point_count, layout.record_size)) {
        throw io::BinaryIoError("Invalid staged E57 point record batch.");
    }

    PointBounds bounds{};
    for (std::size_t i = 0; i < point_count; ++i) {
        std::size_t offset = 0;
        const std::uint8_t* record =
            encoded_points.data() + i * layout.record_size;
        const std::int64_t x =
            std::bit_cast<std::int64_t>(consume_staged_u64(record, offset));
        const std::int64_t y =
            std::bit_cast<std::int64_t>(consume_staged_u64(record, offset));
        const std::int64_t z =
            std::bit_cast<std::int64_t>(consume_staged_u64(record, offset));
        if (i == 0) {
            bounds = PointBounds{{x, y, z}, {x, y, z}};
        } else {
            bounds.min.x = std::min(bounds.min.x, x);
            bounds.min.y = std::min(bounds.min.y, y);
            bounds.min.z = std::min(bounds.min.z, z);
            bounds.max.x = std::max(bounds.max.x, x);
            bounds.max.y = std::max(bounds.max.y, y);
            bounds.max.z = std::max(bounds.max.z, z);
        }
    }

    PointTile tile;
    tile.point_count = static_cast<std::uint64_t>(point_count);
    tile.schema = schema;
    tile.tile_origin = bounds.min;
    tile.tile_bbox_min_delta = {0, 0, 0};
    tile.tile_bbox_max_delta = {
        checked_delta(bounds.max.x, bounds.min.x),
        checked_delta(bounds.max.y, bounds.min.y),
        checked_delta(bounds.max.z, bounds.min.z)};
    const std::int64_t i32_max =
        static_cast<std::int64_t>(std::numeric_limits<std::int32_t>::max());
    const bool use_i32 = tile.tile_bbox_max_delta.x <= i32_max &&
                         tile.tile_bbox_max_delta.y <= i32_max &&
                         tile.tile_bbox_max_delta.z <= i32_max;
    tile.position_delta_type = use_i32 ? PositionDeltaType::Int32
                                       : PositionDeltaType::Int64;
    if (use_i32) {
        tile.positions.x_i32.reserve(point_count);
        tile.positions.y_i32.reserve(point_count);
        tile.positions.z_i32.reserve(point_count);
    } else {
        tile.positions.x_i64.reserve(point_count);
        tile.positions.y_i64.reserve(point_count);
        tile.positions.z_i64.reserve(point_count);
    }
    tile.attribute_streams.reserve(schema.attributes.size());
    for (const AttributeDescriptor& attribute : schema.attributes) {
        AttributeValueStream stream;
        stream.attribute_name = attribute.name;
        stream.type = attribute.type;
        if (attribute.type == AttributeType::Float32 ||
            attribute.type == AttributeType::Float64) {
            stream.float_values.reserve(point_count);
        } else if (attribute.type == AttributeType::Int8 ||
                   attribute.type == AttributeType::Int16 ||
                   attribute.type == AttributeType::Int32 ||
                   attribute.type == AttributeType::Int64) {
            stream.signed_values.reserve(point_count);
        } else {
            stream.unsigned_values.reserve(point_count);
        }
        tile.attribute_streams.push_back(std::move(stream));
    }

    for (std::size_t i = 0; i < point_count; ++i) {
        std::size_t offset = 0;
        const std::uint8_t* record =
            encoded_points.data() + i * layout.record_size;
        const std::int64_t x =
            std::bit_cast<std::int64_t>(consume_staged_u64(record, offset));
        const std::int64_t y =
            std::bit_cast<std::int64_t>(consume_staged_u64(record, offset));
        const std::int64_t z =
            std::bit_cast<std::int64_t>(consume_staged_u64(record, offset));
        const std::int64_t dx = checked_delta(x, bounds.min.x);
        const std::int64_t dy = checked_delta(y, bounds.min.y);
        const std::int64_t dz = checked_delta(z, bounds.min.z);
        if (use_i32) {
            tile.positions.x_i32.push_back(static_cast<std::int32_t>(dx));
            tile.positions.y_i32.push_back(static_cast<std::int32_t>(dy));
            tile.positions.z_i32.push_back(static_cast<std::int32_t>(dz));
        } else {
            tile.positions.x_i64.push_back(dx);
            tile.positions.y_i64.push_back(dy);
            tile.positions.z_i64.push_back(dz);
        }
        for (AttributeValueStream& stream : tile.attribute_streams) {
            append_staged_attribute_value(stream, record, offset);
        }
        if (offset != layout.record_size) {
            throw io::BinaryIoError("Invalid staged E57 point record.");
        }
    }

    if (compression != CompressionCodec::None &&
        is_codec_supported(compression)) {
        for (const AttributeDescriptor& attribute : schema.attributes) {
            if (attribute.type == AttributeType::UInt8 ||
                attribute.type == AttributeType::Int8) {
                set_point_tile_attribute_compression(tile,
                                                     attribute.name,
                                                     compression);
            }
        }
    }
    throw_if_invalid(validate_point_tile(tile));
    return tile;
}

struct StagedCellPayload {
    std::filesystem::path path;
    std::uint64_t point_count = 0;
};

std::filesystem::path staged_cell_path(const std::filesystem::path& temp_dir,
                                       std::uint64_t cell_index) {
    return temp_dir / ("e57-cell-" + std::to_string(cell_index) + ".opxpoints");
}

class E57SpatialCellStager {
public:
    E57SpatialCellStager(SpatialGrid grid,
                         const AttributeSchema& schema,
                         std::filesystem::path temp_dir)
        : grid_(std::move(grid)),
          schema_(schema),
          layout_(make_staged_e57_point_layout(schema)),
          temp_dir_(std::move(temp_dir)) {}

    void append(const std::vector<BuildPoint>& chunk) {
        // Bucket by pointer into the current chunk instead of copying
        // BuildPoint records. The LRU stream cache then avoids reopening each
        // non-empty cell for every decoded E57 chunk.
        std::unordered_map<std::uint64_t, std::vector<const BuildPoint*>>
            buckets;
        const std::uint64_t axis = grid_.cells_per_axis;
        const std::uint64_t nominal_cells = axis * axis * axis;
        buckets.reserve(static_cast<std::size_t>(std::min<std::uint64_t>(
            chunk.size(), nominal_cells)));
        for (const BuildPoint& point : chunk) {
            const std::uint64_t cell_index =
                cell_linear_index(cell_key_for_point(point, grid_),
                                  grid_.cells_per_axis);
            buckets[cell_index].push_back(&point);
        }
        std::vector<std::uint8_t> encoded_points;
        for (auto& [cell_index, points] : buckets) {
            StagedCellPayload& payload = cells_[cell_index];
            if (payload.path.empty()) {
                payload.path = staged_cell_path(temp_dir_, cell_index);
            }
            std::ofstream& output = cell_output(cell_index, payload);
            const std::size_t byte_count =
                staged_e57_byte_count(points.size(), layout_.record_size);
            encoded_points.resize(byte_count);
            for (std::size_t i = 0; i < points.size(); ++i) {
                encode_staged_e57_point(
                    encoded_points.data() + i * layout_.record_size,
                    layout_.record_size,
                    *points[i],
                    layout_);
            }
            if (!encoded_points.empty()) {
                io::write_bytes(output,
                                encoded_points.data(),
                                encoded_points.size());
            }
            if (!output) {
                throw io::BinaryIoError(
                    "Failed to write staged E57 spatial cell.");
            }
            payload.point_count +=
                static_cast<std::uint64_t>(points.size());
        }
    }

    std::map<std::uint64_t, StagedCellPayload> release_cells() {
        close_outputs();
        return std::move(cells_);
    }

private:
    struct OpenCellOutput {
        // buffer must outlive stream; members are destroyed in reverse order.
        std::vector<char> buffer;
        std::ofstream stream;
        std::uint64_t last_used = 0;
    };

    static void close_output(std::ofstream& stream) {
        stream.flush();
        if (!stream) {
            throw io::BinaryIoError(
                "Failed to flush staged E57 spatial cell.");
        }
        stream.close();
        if (!stream) {
            throw io::BinaryIoError(
                "Failed to close staged E57 spatial cell.");
        }
    }

    std::ofstream& cell_output(std::uint64_t cell_index,
                               const StagedCellPayload& payload) {
        auto found = open_outputs_.find(cell_index);
        if (found != open_outputs_.end()) {
            found->second.last_used = ++access_counter_;
            return found->second.stream;
        }
        if (open_outputs_.size() >= kMaxOpenCellOutputs) {
            const auto oldest = std::min_element(
                open_outputs_.begin(),
                open_outputs_.end(),
                [](const auto& left, const auto& right) {
                    return left.second.last_used < right.second.last_used;
                });
            close_output(oldest->second.stream);
            open_outputs_.erase(oldest);
        }

        OpenCellOutput output;
        output.buffer.resize(kCellStreamBufferBytes);
        output.stream.rdbuf()->pubsetbuf(
            output.buffer.data(),
            static_cast<std::streamsize>(output.buffer.size()));
        output.stream.open(payload.path, std::ios::binary | std::ios::app);
        if (!output.stream) {
            throw io::BinaryIoError(
                "Failed to open staged E57 spatial cell.");
        }
        output.last_used = ++access_counter_;
        const auto inserted = open_outputs_.emplace(cell_index,
                                                    std::move(output));
        return inserted.first->second.stream;
    }

    void close_outputs() {
        for (auto& [cell_index, output] : open_outputs_) {
            (void)cell_index;
            close_output(output.stream);
        }
        open_outputs_.clear();
    }

    static constexpr std::size_t kMaxOpenCellOutputs = 64U;
    static constexpr std::size_t kCellStreamBufferBytes = 64U * 1024U;
    SpatialGrid grid_;
    const AttributeSchema& schema_;
    StagedE57PointLayout layout_;
    std::filesystem::path temp_dir_;
    std::uint64_t access_counter_ = 0;
    std::map<std::uint64_t, StagedCellPayload> cells_;
    std::map<std::uint64_t, OpenCellOutput> open_outputs_;
};

void stage_spatial_cell_tiles(
    const std::map<std::uint64_t, StagedCellPayload>& staged_cells,
    const AttributeSchema& schema,
    CompressionCodec compression,
    const std::filesystem::path& temp_dir,
    std::uint64_t max_points_per_tile,
    std::uint64_t& next_tile_index,
    std::vector<StreamedTilePayload>& staged_tiles,
    const E57ImportOptions& options) {
    const std::uint64_t chunk_limit =
        std::max<std::uint64_t>(1U, max_points_per_tile);
    const StagedE57PointLayout layout =
        make_staged_e57_point_layout(schema);
    for (const auto& [cell_index, cell] : staged_cells) {
        (void)cell_index;
        poll_e57_import_cancellation(options,
                                     staged_tiles.size(),
                                     true);
        std::vector<char> input_buffer(64U * 1024U);
        std::ifstream input;
        input.rdbuf()->pubsetbuf(
            input_buffer.data(),
            static_cast<std::streamsize>(input_buffer.size()));
        input.open(cell.path, std::ios::binary);
        if (!input) {
            throw io::BinaryIoError("Failed to read staged E57 spatial cell.");
        }
        std::uint64_t remaining = cell.point_count;
        std::vector<std::uint8_t> encoded_points;
        while (remaining != 0) {
            const std::uint64_t take = std::min(remaining, chunk_limit);
            if (take >
                static_cast<std::uint64_t>(
                    std::numeric_limits<std::size_t>::max())) {
                throw E57Error(
                    "Staged E57 tile point count exceeds this platform.");
            }
            const std::size_t take_size = static_cast<std::size_t>(take);
            const std::size_t byte_count =
                staged_e57_byte_count(take_size, layout.record_size);
            encoded_points.resize(byte_count);
            if (!encoded_points.empty()) {
                io::read_bytes(input,
                               encoded_points.data(),
                               encoded_points.size());
            }
            staged_tiles.push_back(stage_streamed_point_tile(
                make_streamed_point_tile_from_staged_records(encoded_points,
                                                              take_size,
                                                              schema,
                                                              layout,
                                                              compression),
                temp_dir,
                next_tile_index++));
            remaining -= take;
        }
        input.close();
        remove_temp_file_ignoring_errors(cell.path);
    }
}

DatasetBuildResult write_streamed_e57_opx(
    const std::filesystem::path& output_path,
    const CrsBlock& crs,
    const MetadataBlock& metadata,
    std::vector<StreamedTilePayload>& tiles,
    const E57ImportOptions& options) {
    if (tiles.empty()) {
        throw E57Error("E57 import produced no PointTile chunks.");
    }
    DatasetBuilderOptions builder_options;
    builder_options.output_path = output_path;
    builder_options.layout_profile = options.layout_profile;
    builder_options.with_lod = options.with_lod;
    builder_options.with_integrity = options.with_integrity;
    builder_options.max_lod_level = 2;
    builder_options.crs = crs;
    builder_options.metadata = metadata;
    builder_options.cancellation_requested = options.cancellation_requested;

    DatasetBuilder builder(std::move(builder_options));
    for (const StreamedTilePayload& tile : tiles) {
        builder.add_staged_point_tile(StagedPointTilePayload{
            tile.path,
            tile.point_count,
            tile.node.bbox_min,
            tile.node.bbox_max,
            tile.node.lod_level});
    }
    poll_e57_import_cancellation(options, 0, true);
    return builder.write();
}

#endif

} // namespace

E57Error::E57Error(const std::string& message) : std::runtime_error(message) {}

bool e57_support_built() noexcept {
#if defined(OPX_HAS_E57FORMAT) && OPX_HAS_E57FORMAT
    return true;
#else
    return false;
#endif
}

std::string e57_backend_name() {
#if defined(OPX_HAS_E57FORMAT) && OPX_HAS_E57FORMAT
    return "libE57Format";
#else
    return "none";
#endif
}

E57ImportReport preflight_e57_file(
    const std::filesystem::path& e57_path,
    const E57ImportOptions& options) {
#if defined(OPX_HAS_E57FORMAT) && OPX_HAS_E57FORMAT
    poll_e57_import_cancellation(options, 0, true);
    E57ImportReport report;
    report.backend_name = e57_backend_name();
    report.chunk_size = options.chunk_size;
    report.max_points_per_tile = options.max_points_per_tile;
    report.estimated_chunk_memory_bytes =
        estimate_e57_chunk_memory(options.chunk_size);
    try {
        if (options.chunk_size == 0) {
            throw E57Error("E57 preflight chunk size must be greater than zero.");
        }
#ifdef _WIN32
        const ScopedBinaryFileMode binary_file_mode;
#endif
        e57::ReaderOptions reader_options;
        reader_options.checksumPolicy = e57::ChecksumNone;
        e57::Reader reader(e57_path.string(), reader_options);
        e57::E57Root root;
        if (!reader.GetE57Root(root)) {
            throw E57Error("Failed to read E57 root metadata.");
        }

        report.backend_version = root.e57LibraryVersion;
        report.scan_count =
            static_cast<std::uint64_t>(reader.GetData3DCount());
        report.image_count =
            static_cast<std::uint64_t>(reader.GetImage2DCount());

        const CrsBlock crs = make_e57_crs(options, root.coordinateMetadata);
        if (!root.coordinateMetadata.empty()) {
            report.crs_status =
                crs.wkt2.empty()
                    ? "E57 coordinate metadata preserved"
                    : "E57 WKT coordinate metadata imported";
        } else if (options.epsg_code) {
            report.crs_status =
                "EPSG:" + std::to_string(*options.epsg_code);
        } else {
            report.crs_status = "not present; local engineering CRS used";
        }

        std::vector<E57ScanPreflight> scans;
        scans.reserve(static_cast<std::size_t>(report.scan_count));
        for (std::int64_t scan_index = 0;
             scan_index < static_cast<std::int64_t>(report.scan_count);
             ++scan_index) {
            E57ScanPreflight preflight;
            if (!reader.ReadData3D(scan_index, preflight.scan)) {
                throw E57Error("Failed to read E57 scan metadata for scan " +
                               std::to_string(scan_index) + ".");
            }
            std::int64_t row_max = 0;
            std::int64_t column_max = 0;
            std::int64_t point_count = 0;
            std::int64_t groups_size = 0;
            std::int64_t count_size = 0;
            bool column_index = false;
            if (!reader.GetData3DSizes(scan_index,
                                       row_max,
                                       column_max,
                                       point_count,
                                       groups_size,
                                       count_size,
                                       column_index)) {
                throw E57Error("Failed to read E57 scan sizes for scan " +
                               std::to_string(scan_index) + ".");
            }
            if (point_count < 0) {
                throw E57Error("E57 scan point count is negative.");
            }
            preflight.point_count = static_cast<std::uint64_t>(point_count);
            preflight.has_cartesian =
                preflight.scan.pointFields.cartesianXField &&
                preflight.scan.pointFields.cartesianYField &&
                preflight.scan.pointFields.cartesianZField;
            checked_add_assign(report.declared_point_count,
                               preflight.point_count,
                               "E57 declared point count overflows uint64.");
            report.scan_point_counts.push_back(preflight.point_count);

            Quaternion q{preflight.scan.pose.rotation.w,
                         preflight.scan.pose.rotation.x,
                         preflight.scan.pose.rotation.y,
                         preflight.scan.pose.rotation.z};
            if (normalize(q) &&
                finite3(preflight.scan.pose.translation.x,
                        preflight.scan.pose.translation.y,
                        preflight.scan.pose.translation.z)) {
                ++report.pose_count;
            }

            scans.push_back(std::move(preflight));
        }

        report.point_count = report.declared_point_count;
        report.imported_scan_count = report.scan_count;
        report.pose_status =
            report.pose_count == 0
                ? "not present"
                : "available for " + std::to_string(report.pose_count) +
                      " scan(s)";

        const AttributeSchema schema = make_e57_attribute_schema(scans);
        for (const AttributeDescriptor& descriptor : schema.attributes) {
            report.imported_attributes.push_back(descriptor.name);
        }

        const std::optional<PointBounds> preflight_bounds =
            make_preflight_bounds(scans,
                                  crs.coordinate_model,
                                  options.apply_scan_pose);
        if (preflight_bounds) {
            report.tile_strategy = "spatial_grid";
            const std::uint32_t cells_per_axis =
                choose_e57_spatial_grid_axis(options,
                                             report.declared_point_count);
            report.spatial_grid_cells_per_axis = cells_per_axis;
            report.spatial_grid_nominal_cell_count =
                static_cast<std::uint64_t>(cells_per_axis) *
                cells_per_axis * cells_per_axis;
        } else {
            report.tile_strategy = "chunk_sequence";
            if (report.declared_point_count != 0) {
                report.warnings.push_back(
                    "E57 scan bounds were missing or invalid; conversion "
                    "will stage sequential PointTile chunks instead of "
                    "spatial grid cells.");
            }
        }
        report.estimated_temp_storage_bytes =
            estimate_e57_temp_storage_bytes(report.declared_point_count,
                                            schema,
                                            preflight_bounds.has_value());
        if (std::none_of(scans.begin(), scans.end(),
                         [](const E57ScanPreflight& scan) {
                             return scan.has_cartesian && scan.point_count != 0;
                         }) &&
            report.declared_point_count != 0) {
            report.warnings.push_back(
                "E57 scan metadata does not advertise Cartesian XYZ fields; "
                "conversion may fail because OPX imports Cartesian E57 "
                "point records.");
        }
        report.preflight_complete = true;
        return report;
    } catch (const e57::E57Exception& error) {
        throw E57Error(e57_exception_message(error));
    } catch (const std::bad_alloc&) {
        throw E57Error(
            "Out of memory while preflighting E57 metadata; try closing other "
            "applications or inspect the file with a backend-specific tool.");
    } catch (const ImportCancelledError&) {
        throw;
    } catch (const E57Error&) {
        throw;
    } catch (const std::exception& error) {
        throw E57Error(error.what());
    }
#else
    (void)e57_path;
    (void)options;
    throw E57Error("E57 support is not built.");
#endif
}

DatasetBuildResult import_e57_file_to_opx(
    const std::filesystem::path& e57_path,
    const std::filesystem::path& opx_path,
    const E57ImportOptions& options,
    E57ImportReport* report) {
#if defined(OPX_HAS_E57FORMAT) && OPX_HAS_E57FORMAT
    E57ImportReport local_report;
    local_report.backend_name = e57_backend_name();
    local_report.chunk_size = options.chunk_size;
    local_report.max_points_per_tile = options.max_points_per_tile;
    local_report.estimated_chunk_memory_bytes =
        estimate_e57_chunk_memory(options.chunk_size);
    try {
        poll_e57_import_cancellation(options, 0, true);
        if (options.chunk_size == 0) {
            throw E57Error("E57 import chunk size must be greater than zero.");
        }
        if (options.max_points_per_tile == 0) {
            throw E57Error(
                "E57 import max_points_per_tile must be greater than zero.");
        }
        if (!is_codec_supported(options.point_tile_attribute_compression)) {
            throw E57Error("E57 import requested unsupported PointTile "
                           "attribute compression codec: " +
                           codec_name(options.point_tile_attribute_compression) +
                           ".");
        }
#ifdef _WIN32
        // libE57Format may use CRT file reads internally. Keep the CRT in
        // binary mode while the reader is active so Windows does not treat
        // Ctrl-Z bytes in compressed vector pages as text EOF.
        const ScopedBinaryFileMode binary_file_mode;
#endif
        e57::ReaderOptions reader_options;
        // OPX performs structural validation after conversion; checksum
        // verification remains a producer/consumer policy outside the OPX
        // container. Keeping it off avoids rejecting otherwise importable
        // legacy E57 files during interoperability tests.
        reader_options.checksumPolicy = e57::ChecksumNone;
        e57::Reader reader(e57_path.string(), reader_options);
        e57::E57Root root;
        if (!reader.GetE57Root(root)) {
            throw E57Error("Failed to read E57 root metadata.");
        }
        local_report.backend_version = root.e57LibraryVersion;
        local_report.scan_count =
            static_cast<std::uint64_t>(reader.GetData3DCount());
        local_report.image_count =
            static_cast<std::uint64_t>(reader.GetImage2DCount());
        if (options.progress_callback) {
            options.progress_callback(
                PointCloudImportProgress{PointCloudImportProgressPhase::Preflight,
                                         "Read E57 root metadata.",
                                         1,
                                         4,
                                         0,
                                         0,
                                         0,
                                         25.0});
        }

        CrsBlock crs = make_e57_crs(options, root.coordinateMetadata);
        MetadataBlock metadata;
        metadata.set_string("format.name", "OPX");
        metadata.set_string("generator.name", "opx-import-pointcloud");
        metadata.set_string("import.source_path", e57_path.string());
        metadata.set_string("import.source_format", "E57");
        const std::string project_name = e57_path.stem().string();
        if (!project_name.empty()) {
            metadata.set_string("project.name", project_name);
        }
        metadata.set_string("import.reader", "libE57Format");
        metadata.set_string("import.mode", "chunked");
        metadata.set_uint64("import.chunk_size", options.chunk_size);
        metadata.set_uint64("import.estimated_chunk_memory_bytes",
                            local_report.estimated_chunk_memory_bytes);
        metadata.set_uint64("import.max_memory_mb", options.max_memory_mb);
        if (!options.temp_dir.empty()) {
            metadata.set_string("import.temp_dir", options.temp_dir.string());
        }
        metadata.set_string("e57.format_name", root.formatName);
        metadata.set_uint64("e57.version_major", root.versionMajor);
        metadata.set_uint64("e57.version_minor", root.versionMinor);
        metadata.set_uint64("e57.scan_count", local_report.scan_count);
        metadata.set_uint64("e57.image_count", local_report.image_count);
        if (!root.guid.empty()) {
            metadata.set_string("e57.guid", root.guid);
        }
        if (!root.e57LibraryVersion.empty()) {
            metadata.set_string("e57.library_version", root.e57LibraryVersion);
        }
        if (!root.coordinateMetadata.empty()) {
            metadata.set_string("e57.coordinate_metadata",
                                root.coordinateMetadata);
            local_report.crs_status =
                crs.wkt2.empty()
                    ? "E57 coordinate metadata preserved"
                    : "E57 WKT coordinate metadata imported";
        } else if (options.epsg_code) {
            local_report.crs_status =
                "EPSG:" + std::to_string(*options.epsg_code);
        } else {
            local_report.crs_status = "not present; local engineering CRS used";
        }

        if (options.with_integrity) {
            metadata.set_string("e57.integrity_status",
                                "enabled with bounded staged payload hashing");
        }

        std::vector<E57ScanPreflight> scans;
        scans.reserve(static_cast<std::size_t>(local_report.scan_count));
        for (std::int64_t scan_index = 0;
             scan_index < static_cast<std::int64_t>(local_report.scan_count);
             ++scan_index) {
            poll_e57_import_cancellation(
                options, static_cast<std::uint64_t>(scan_index), true);
            E57ScanPreflight preflight;
            if (!reader.ReadData3D(scan_index, preflight.scan)) {
                throw E57Error("Failed to read E57 scan metadata for scan " +
                               std::to_string(scan_index) + ".");
            }
            std::int64_t row_max = 0;
            std::int64_t column_max = 0;
            std::int64_t point_count = 0;
            std::int64_t groups_size = 0;
            std::int64_t count_size = 0;
            bool column_index = false;
            if (!reader.GetData3DSizes(scan_index,
                                       row_max,
                                       column_max,
                                       point_count,
                                       groups_size,
                                       count_size,
                                       column_index)) {
                throw E57Error("Failed to read E57 scan sizes for scan " +
                               std::to_string(scan_index) + ".");
            }
            if (point_count < 0) {
                throw E57Error("E57 scan point count is negative.");
            }
            preflight.point_count = static_cast<std::uint64_t>(point_count);
            preflight.has_cartesian =
                preflight.scan.pointFields.cartesianXField &&
                preflight.scan.pointFields.cartesianYField &&
                preflight.scan.pointFields.cartesianZField;
            checked_add_assign(local_report.declared_point_count,
                               preflight.point_count,
                               "E57 declared point count overflows uint64.");
            local_report.scan_point_counts.push_back(preflight.point_count);
            store_scan_metadata(metadata,
                                preflight.scan,
                                static_cast<std::uint64_t>(scan_index),
                                preflight.point_count);
            metadata.set_bool("e57.scan." + std::to_string(scan_index) +
                                  ".has_cartesian",
                              preflight.has_cartesian);
            scans.push_back(std::move(preflight));
            if (options.progress_callback) {
                const std::uint64_t current =
                    static_cast<std::uint64_t>(scan_index + 1);
                PointCloudImportProgress progress;
                progress.phase = PointCloudImportProgressPhase::ScanDiscovery;
                progress.message =
                    "Discovered E57 scan " + std::to_string(scan_index) +
                    " metadata.";
                progress.current = current;
                progress.total = local_report.scan_count;
                progress.scan_index = static_cast<std::uint64_t>(scan_index);
                progress.percent = local_report.scan_count == 0
                    ? 100.0
                    : (static_cast<double>(current) /
                       static_cast<double>(local_report.scan_count)) *
                          100.0;
                options.progress_callback(progress);
            }
        }
        metadata.set_uint64("e57.declared_point_count",
                            local_report.declared_point_count);
        metadata.set_bool("e57.preflight_complete", true);
        local_report.preflight_complete = true;

        AttributeSchema schema = make_e57_attribute_schema(scans);
        TempTileDirectory temp_tiles(
            make_temp_tile_directory(opx_path, options.temp_dir));
        std::vector<StreamedTilePayload> staged_tiles;
        std::uint64_t next_tile_index = 1;
        std::uint64_t staged_point_count = 0;
        std::map<std::uint64_t, StagedCellPayload> staged_cells;
        std::unique_ptr<E57SpatialCellStager> spatial_cell_stager;

        const std::optional<PointBounds> preflight_bounds =
            make_preflight_bounds(scans,
                                  crs.coordinate_model,
                                  options.apply_scan_pose);
        bool use_spatial_grid = preflight_bounds.has_value();
        local_report.estimated_temp_storage_bytes =
            estimate_e57_temp_storage_bytes(local_report.declared_point_count,
                                            schema,
                                            use_spatial_grid);
        metadata.set_uint64("import.estimated_temp_storage_bytes",
                            local_report.estimated_temp_storage_bytes);
        if (const std::optional<std::string> storage_error =
                detail::import_temp_storage_guard_error(
                    temp_tiles.path(),
                    local_report.estimated_temp_storage_bytes,
                    local_report.available_temp_storage_bytes)) {
            metadata.set_uint64("import.available_temp_storage_bytes",
                                local_report.available_temp_storage_bytes);
            throw E57Error(*storage_error);
        }
        if (local_report.available_temp_storage_bytes != 0) {
            metadata.set_uint64("import.available_temp_storage_bytes",
                                local_report.available_temp_storage_bytes);
        }
        SpatialGrid spatial_grid;
        if (use_spatial_grid) {
            const std::uint32_t cells_per_axis =
                choose_e57_spatial_grid_axis(options,
                                             local_report.declared_point_count);
            spatial_grid = make_spatial_grid(*preflight_bounds,
                                             cells_per_axis);
            local_report.tile_strategy = "spatial_grid";
            local_report.spatial_grid_cells_per_axis = cells_per_axis;
            local_report.spatial_grid_nominal_cell_count =
                static_cast<std::uint64_t>(cells_per_axis) *
                cells_per_axis * cells_per_axis;
            metadata.set_string("e57.streaming_tile_strategy",
                                "spatial_grid");
            metadata.set_uint64("e57.spatial_grid_cells_per_axis",
                                cells_per_axis);
            metadata.set_uint64(
                "e57.spatial_grid_nominal_cell_count",
                static_cast<std::uint64_t>(cells_per_axis) *
                    cells_per_axis * cells_per_axis);
            metadata.set_uint64("e57.max_points_per_tile",
                                options.max_points_per_tile);
            spatial_cell_stager = std::make_unique<E57SpatialCellStager>(
                spatial_grid, schema, temp_tiles.path());
            local_report.warnings.push_back(
                "E57 import used streamed spatial-grid staging so large "
                "viewer/cloud presets are spatially coherent instead of "
                "sequential scan chunks.");
        } else {
            staged_tiles.reserve(scans.size());
            local_report.tile_strategy = "sequential_chunks";
            metadata.set_string("e57.streaming_tile_strategy",
                                "sequential_chunks");
            local_report.warnings.push_back(
                "E57 scan bounds were missing or invalid; import fell back "
                "to sequential chunk PointTiles.");
        }

        for (std::size_t scan_index = 0; scan_index < scans.size();
             ++scan_index) {
            const E57ScanPreflight& scan = scans[scan_index];
            const std::uint64_t imported_points =
                read_scan_points_chunked(
                    reader,
                    static_cast<std::int64_t>(scan_index),
                    scan.scan,
                    scan.point_count,
                    crs.coordinate_model,
                    options,
                    local_report,
                    [&](std::vector<BuildPoint> chunk) {
                        const std::uint64_t chunk_point_count =
                            static_cast<std::uint64_t>(chunk.size());
                        if (use_spatial_grid) {
                            spatial_cell_stager->append(chunk);
                        } else {
                            staged_tiles.push_back(stage_streamed_point_tile(
                                chunk,
                                schema,
                                options.point_tile_attribute_compression,
                                temp_tiles.path(),
                                next_tile_index++));
                        }
                        checked_add_assign(
                            staged_point_count,
                            chunk_point_count,
                            "E57 staged point count overflows uint64.");
                        if (options.progress_callback) {
                            PointCloudImportProgress progress;
                            progress.phase =
                                PointCloudImportProgressPhase::TileWrite;
                            progress.message = use_spatial_grid
                                ? "Binned E57 chunk into spatial temp cells."
                                : "Staged E57 PointTile chunk " +
                                      std::to_string(next_tile_index - 1) +
                                      ".";
                            progress.current = staged_point_count;
                            progress.total = local_report.declared_point_count;
                            progress.scan_index =
                                static_cast<std::uint64_t>(scan_index);
                            progress.imported_points =
                                staged_point_count;
                            if (progress.total != 0) {
                                progress.percent =
                                    std::min(100.0,
                                             (static_cast<double>(
                                                  progress.current) /
                                              static_cast<double>(
                                                  progress.total)) *
                                                 100.0);
                            }
                            options.progress_callback(progress);
                        }
                    });
            metadata.set_uint64(
                "e57.scan." + std::to_string(scan_index) +
                    ".imported_point_count",
                imported_points);
            checked_add_assign(local_report.point_count,
                               imported_points,
                               "E57 imported point count overflows uint64.");
            if (imported_points != 0) {
                ++local_report.imported_scan_count;
            }
        }
        if (use_spatial_grid) {
            staged_cells = spatial_cell_stager->release_cells();
            local_report.spatial_grid_non_empty_cells =
                static_cast<std::uint64_t>(staged_cells.size());
            metadata.set_uint64(
                "e57.spatial_grid_non_empty_cells",
                local_report.spatial_grid_non_empty_cells);
            if (options.progress_callback) {
                options.progress_callback(PointCloudImportProgress{
                    PointCloudImportProgressPhase::TileWrite,
                    "Materializing E57 spatial cell PointTiles.",
                    0,
                    static_cast<std::uint64_t>(staged_cells.size()),
                    0,
                    0,
                    local_report.point_count,
                    0.0});
            }
            stage_spatial_cell_tiles(staged_cells,
                                     schema,
                                     options.point_tile_attribute_compression,
                                     temp_tiles.path(),
                                     options.max_points_per_tile,
                                     next_tile_index,
                                     staged_tiles,
                                     options);
        }
        if (staged_tiles.empty()) {
            throw E57Error(
                "E57 import produced no points. OPX imports "
                "Cartesian E57 point records; spherical-only or unsupported "
                "records are reported but not converted yet.");
        }
        metadata.set_uint64("e57.imported_scan_count",
                            local_report.imported_scan_count);
        metadata.set_uint64("e57.imported_point_count",
                            local_report.point_count);
        metadata.set_uint64("e57.point_tile_chunk_count",
                            static_cast<std::uint64_t>(staged_tiles.size()));
        local_report.point_tile_chunk_count =
            static_cast<std::uint64_t>(staged_tiles.size());

        if (options.progress_callback) {
            options.progress_callback(
                PointCloudImportProgress{PointCloudImportProgressPhase::SpatialIndexBuild,
                                         "Writing streamed E57 OPX layout.",
                                         1,
                                         1,
                                         0,
                                         0,
                                         local_report.point_count,
                                         100.0});
        }
        DatasetBuildResult result = write_streamed_e57_opx(
            opx_path, crs, metadata, staged_tiles, options);
        local_report.point_count = result.point_count;
        if (local_report.pose_status == "not present" &&
            options.apply_scan_pose) {
            local_report.pose_status = "not present or identity";
        }
        reader.Close();
        if (report != nullptr) {
            *report = std::move(local_report);
        }
        return result;
    } catch (const ImportCancelledError&) {
        if (report != nullptr) {
            *report = local_report;
        }
        throw;
    } catch (const e57::E57Exception& error) {
        if (report != nullptr) {
            *report = local_report;
        }
        throw E57Error(e57_exception_message(error));
    } catch (const std::bad_alloc&) {
        if (report != nullptr) {
            *report = local_report;
        }
        throw;
    } catch (const std::exception& error) {
        if (report != nullptr) {
            *report = local_report;
        }
        throw E57Error(error.what());
    }
#else
    (void)e57_path;
    (void)opx_path;
    if (report != nullptr) {
        report->backend_name = "none";
        report->chunk_size = options.chunk_size;
        report->max_points_per_tile = options.max_points_per_tile;
        report->warnings.push_back("E57 support is not built.");
    }
    throw E57Error("E57 support is not built.");
#endif
}

} // namespace opx
