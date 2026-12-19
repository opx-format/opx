#include <opx/builder.hpp>

#include <cstdint>

bool test_builder_header() {
    opx::DatasetBuilderOptions options;
    options.output_path = "header-test.opx";
    options.tiling_mode = opx::TilingMode::AdaptiveOctree;
    options.tiles_per_axis = 2;
    options.max_points_per_tile = 10;
    opx::DatasetBuilder builder(options);

    opx::BuildPoint point;
    point.x = 1;
    point.y = 2;
    point.z = 3;
    point.classification = static_cast<std::uint8_t>(2);
    builder.add_point(point);

    const opx::AttributeSchema schema =
        opx::make_attribute_schema_for_points(builder.points());
    const opx::PointTile tile =
        opx::make_point_tile_for_points(builder.points(), schema);
    const opx::StagedPointTilePayload staged{};
    return schema.find("classification") != nullptr && tile.point_count == 1 &&
           staged.point_count == 0 &&
           builder.options().tiles_per_axis == 2 &&
           builder.options().tiling_mode == opx::TilingMode::AdaptiveOctree;
}
