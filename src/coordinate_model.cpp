#include <opx/coordinate_model.hpp>

#include <cmath>
#include <limits>
#include <stdexcept>

namespace opx {

namespace {

bool checked_add(std::int64_t left,
                 std::int64_t right,
                 std::int64_t& result) noexcept {
    if (right > 0 &&
        left > std::numeric_limits<std::int64_t>::max() - right) {
        return false;
    }
    if (right < 0 &&
        left < std::numeric_limits<std::int64_t>::lowest() - right) {
        return false;
    }
    result = left + right;
    return true;
}

bool checked_mul(std::int64_t left,
                 std::int64_t right,
                 std::int64_t& result) noexcept {
    if (left == 0 || right == 0) {
        result = 0;
        return true;
    }

    constexpr std::int64_t max_value =
        std::numeric_limits<std::int64_t>::max();
    constexpr std::int64_t min_value =
        std::numeric_limits<std::int64_t>::lowest();

    if (left > 0) {
        if (right > 0) {
            if (left > max_value / right) {
                return false;
            }
        } else if (right < min_value / left) {
            return false;
        }
    } else {
        if (right > 0) {
            if (left < min_value / right) {
                return false;
            }
        } else if (left < max_value / right) {
            return false;
        }
    }

    result = left * right;
    return true;
}

double to_world_axis(std::int64_t crs_origin,
                     std::int64_t tile_origin,
                     std::int64_t delta,
                     const RationalScale& scale) noexcept {
    const long double world =
        static_cast<long double>(crs_origin) +
        static_cast<long double>(tile_origin) +
        static_cast<long double>(delta) * scale.as_long_double();
    return static_cast<double>(world);
}

std::int64_t from_world_axis(std::int64_t crs_origin,
                             double tile_origin,
                             double world,
                             const RationalScale& scale) {
    if (!scale.is_valid()) {
        throw std::invalid_argument("Coordinate scale must be positive.");
    }
    if (!std::isfinite(tile_origin) || !std::isfinite(world)) {
        throw std::invalid_argument("World coordinate inputs must be finite.");
    }

    const long double scaled_delta =
        (static_cast<long double>(world) - static_cast<long double>(crs_origin) -
         static_cast<long double>(tile_origin)) /
        scale.as_long_double();
    if (!std::isfinite(scaled_delta)) {
        throw std::out_of_range("Coordinate delta is not finite.");
    }
    const long double rounded = std::round(scaled_delta);
    if (rounded < static_cast<long double>(
                      std::numeric_limits<std::int64_t>::lowest()) ||
        rounded > static_cast<long double>(
                      std::numeric_limits<std::int64_t>::max())) {
        throw std::out_of_range("Coordinate delta is outside int64 range.");
    }
    return static_cast<std::int64_t>(rounded);
}

bool to_world_exact_axis(std::int64_t crs_origin,
                         std::int64_t tile_origin,
                         std::int64_t delta,
                         const RationalScale& scale,
                         std::int64_t& world) noexcept {
    if (!scale.is_valid()) {
        return false;
    }

    std::int64_t scaled_delta_numerator = 0;
    if (!checked_mul(delta, scale.numerator, scaled_delta_numerator)) {
        return false;
    }
    if ((scaled_delta_numerator % scale.denominator) != 0) {
        return false;
    }

    std::int64_t origin_sum = 0;
    if (!checked_add(crs_origin, tile_origin, origin_sum)) {
        return false;
    }

    const std::int64_t scaled_delta =
        scaled_delta_numerator / scale.denominator;
    return checked_add(origin_sum, scaled_delta, world);
}

} // namespace

bool RationalScale::is_valid() const noexcept {
    return numerator > 0 && denominator > 0;
}

long double RationalScale::as_long_double() const noexcept {
    return static_cast<long double>(numerator) /
           static_cast<long double>(denominator);
}

bool CoordinateModel::is_valid() const noexcept {
    return scale_x.is_valid() && scale_y.is_valid() && scale_z.is_valid();
}

double CoordinateModel::to_world_x(std::int64_t tile_origin_x,
                                   std::int64_t delta_x) const noexcept {
    return to_world_axis(crs_origin.x, tile_origin_x, delta_x, scale_x);
}

double CoordinateModel::to_world_y(std::int64_t tile_origin_y,
                                   std::int64_t delta_y) const noexcept {
    return to_world_axis(crs_origin.y, tile_origin_y, delta_y, scale_y);
}

double CoordinateModel::to_world_z(std::int64_t tile_origin_z,
                                   std::int64_t delta_z) const noexcept {
    return to_world_axis(crs_origin.z, tile_origin_z, delta_z, scale_z);
}

std::int64_t CoordinateModel::from_world_x(double tile_origin_x,
                                           double world_x) const {
    return from_world_axis(crs_origin.x, tile_origin_x, world_x, scale_x);
}

std::int64_t CoordinateModel::from_world_y(double tile_origin_y,
                                           double world_y) const {
    return from_world_axis(crs_origin.y, tile_origin_y, world_y, scale_y);
}

std::int64_t CoordinateModel::from_world_z(double tile_origin_z,
                                           double world_z) const {
    return from_world_axis(crs_origin.z, tile_origin_z, world_z, scale_z);
}

bool CoordinateModel::to_world_x_exact_int64(
    std::int64_t tile_origin_x,
    std::int64_t delta_x,
    std::int64_t& world_x) const noexcept {
    return to_world_exact_axis(crs_origin.x, tile_origin_x, delta_x, scale_x,
                               world_x);
}

bool CoordinateModel::to_world_y_exact_int64(
    std::int64_t tile_origin_y,
    std::int64_t delta_y,
    std::int64_t& world_y) const noexcept {
    return to_world_exact_axis(crs_origin.y, tile_origin_y, delta_y, scale_y,
                               world_y);
}

bool CoordinateModel::to_world_z_exact_int64(
    std::int64_t tile_origin_z,
    std::int64_t delta_z,
    std::int64_t& world_z) const noexcept {
    return to_world_exact_axis(crs_origin.z, tile_origin_z, delta_z, scale_z,
                               world_z);
}

} // namespace opx
