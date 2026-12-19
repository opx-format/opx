#include <opx/point_batch.hpp>

#include <cstdint>

bool test_point_batch_header() {
    opx::PointTile tile;
    tile.point_count = 1;
    tile.position_delta_type = opx::PositionDeltaType::Int32;
    tile.positions.x_i32 = {1};
    tile.positions.y_i32 = {2};
    tile.positions.z_i32 = {3};
    tile.tile_origin = opx::IntVector3{10, 20, 30};
    tile.schema.add_uint8("classification");
    tile.set_attribute<std::uint8_t>("classification", {2});

    const opx::PointBatch batch = opx::make_point_batch(tile);
    return batch.size() == 1 && batch.x()[0] == 11 &&
           batch.attribute_uint8("classification")[0] == 2;
}
