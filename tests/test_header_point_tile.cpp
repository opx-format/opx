#include <opx/point_tile.hpp>

#include <cstdint>

bool test_point_tile_header() {
    opx::PointTile tile;
    tile.point_count = 1;
    tile.positions.x_i32 = {0};
    tile.positions.y_i32 = {0};
    tile.positions.z_i32 = {0};
    tile.schema.add_uint8("classification");
    tile.set_attribute<std::uint8_t>("classification", {2});
    return opx::point_tile_stream_count(tile) == 4;
}
