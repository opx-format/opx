#pragma once

#include <cstdint>
#include <string>

namespace opx {

struct RationalScale {
    std::int64_t numerator = 1;
    std::int64_t denominator = 1;

    [[nodiscard]] bool is_valid() const noexcept;
    [[nodiscard]] long double as_long_double() const noexcept;
};

struct IntVector3 {
    std::int64_t x = 0;
    std::int64_t y = 0;
    std::int64_t z = 0;
};

struct CoordinateModel {
    IntVector3 crs_origin;
    RationalScale scale_x;
    RationalScale scale_y;
    RationalScale scale_z;
    std::string unit_name;

    [[nodiscard]] bool is_valid() const noexcept;

    [[nodiscard]] double to_world_x(std::int64_t tile_origin_x,
                                    std::int64_t delta_x) const noexcept;
    [[nodiscard]] double to_world_y(std::int64_t tile_origin_y,
                                    std::int64_t delta_y) const noexcept;
    [[nodiscard]] double to_world_z(std::int64_t tile_origin_z,
                                    std::int64_t delta_z) const noexcept;

    [[nodiscard]] std::int64_t from_world_x(double tile_origin_x,
                                            double world_x) const;
    [[nodiscard]] std::int64_t from_world_y(double tile_origin_y,
                                            double world_y) const;
    [[nodiscard]] std::int64_t from_world_z(double tile_origin_z,
                                            double world_z) const;

    [[nodiscard]] bool to_world_x_exact_int64(
        std::int64_t tile_origin_x,
        std::int64_t delta_x,
        std::int64_t& world_x) const noexcept;
    [[nodiscard]] bool to_world_y_exact_int64(
        std::int64_t tile_origin_y,
        std::int64_t delta_y,
        std::int64_t& world_y) const noexcept;
    [[nodiscard]] bool to_world_z_exact_int64(
        std::int64_t tile_origin_z,
        std::int64_t delta_z,
        std::int64_t& world_z) const noexcept;
};

} // namespace opx
