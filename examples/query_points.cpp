#include <opx/opx.hpp>

#include <cstdint>
#include <exception>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

std::int64_t parse_i64(const std::string& text, const char* name) {
    std::size_t parsed = 0;
    const long long value = std::stoll(text, &parsed, 10);
    if (parsed != text.size()) {
        throw std::invalid_argument(std::string(name) +
                                    " must be a signed integer.");
    }
    return static_cast<std::int64_t>(value);
}

opx::Box3i parse_box(char** argv) {
    return opx::Box3i{
        opx::IntVector3{parse_i64(argv[2], "minx"),
                        parse_i64(argv[3], "miny"),
                        parse_i64(argv[4], "minz")},
        opx::IntVector3{parse_i64(argv[5], "maxx"),
                        parse_i64(argv[6], "maxy"),
                        parse_i64(argv[7], "maxz")}};
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2 && argc != 8) {
        std::cerr << "Usage: query_points <file.opx> "
                     "[minx miny minz maxx maxy maxz]\n";
        return 2;
    }

    try {
        const opx::Dataset dataset =
            opx::open_dataset(std::filesystem::path(argv[1]));
        if (!dataset.spatial_index()) {
            throw opx::DatasetError("Dataset has no SpatialIndex.");
        }

        // With no box arguments, query the whole indexed root bounds.
        const opx::Box3i bounds = argc == 8
            ? parse_box(argv)
            : opx::Box3i{dataset.spatial_index()->root_bbox_min,
                         dataset.spatial_index()->root_bbox_max};

        const std::vector<opx::SpatialNodeDescriptor> tiles =
            dataset.query_tiles(bounds);
        const std::uint64_t point_count = dataset.count_points(bounds);
        const std::vector<opx::PointBatch> batches =
            dataset.query_points(bounds);

        std::cout << "matching_tiles: " << tiles.size() << '\n';
        std::cout << "matching_points: " << point_count << '\n';
        std::cout << "point_batches: " << batches.size() << '\n';
    } catch (const std::exception& error) {
        std::cerr << "query_points: " << error.what() << '\n';
        return 1;
    }

    return 0;
}
