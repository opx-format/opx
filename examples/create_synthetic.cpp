#include <opx/opx.hpp>

#include <cstdint>
#include <exception>
#include <filesystem>
#include <iostream>
#include <vector>

int main(int argc, char** argv) {
    const std::filesystem::path output =
        argc > 1 ? std::filesystem::path(argv[1])
                 : std::filesystem::path("example-synthetic.opx");

    try {
        opx::DatasetBuilderOptions options;
        options.output_path = output;
        options.tiles_per_axis = 2;
        options.with_lod = true;
        options.crs.local_engineering_crs_name = "Example local CRS";
        options.crs.coordinate_model.unit_name = "integer_unit";
        options.crs.coordinate_model.scale_x = opx::RationalScale{1, 1};
        options.crs.coordinate_model.scale_y = opx::RationalScale{1, 1};
        options.crs.coordinate_model.scale_z = opx::RationalScale{1, 1};
        options.metadata.set_string("format.name", "OPX");
        options.metadata.set_string("project.name", "example-synthetic");

        std::vector<opx::BuildPoint> points;
        for (std::int64_t i = 0; i < 16; ++i) {
            opx::BuildPoint point;
            point.x = (i % 4) * 1000;
            point.y = ((i / 4) % 4) * 1000;
            point.z = (i / 8) * 100;
            point.classification = static_cast<std::uint8_t>(2 + (i % 3));
            point.intensity = static_cast<std::uint16_t>(100 + i);
            points.push_back(point);
        }

        // DatasetBuilder writes Superblock, RootDirectory, CRS, Metadata,
        // SpatialIndex, optional LOD summaries, and PointTile blocks.
        opx::DatasetBuilder builder(options);
        builder.add_points(points);
        const opx::DatasetBuildResult result = builder.write();

        std::cout << "Created example OPX dataset: " << output.string()
                  << '\n';
        std::cout << "points: " << result.point_count << '\n';
        std::cout << "point_tiles: "
                  << result.point_tile_descriptors.size() << '\n';
    } catch (const std::exception& error) {
        std::cerr << "create_synthetic: " << error.what() << '\n';
        return 1;
    }

    return 0;
}
