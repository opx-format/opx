#include <opx/opx.hpp>

#include <exception>
#include <filesystem>
#include <iostream>

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "Usage: read_dataset <file.opx>\n";
        return 2;
    }

    try {
        const opx::Dataset dataset =
            opx::open_dataset(std::filesystem::path(argv[1]));

        // Dataset loads lightweight discovery blocks immediately and leaves
        // PointTile payloads lazy until a query or read requests them.
        std::cout << "version: " << dataset.superblock().major_version << '.'
                  << dataset.superblock().minor_version << '\n';
        std::cout << "file_size: " << dataset.superblock().file_size << '\n';
        std::cout << "block_count: "
                  << dataset.root_directory().descriptors.size() << '\n';
        std::cout << "point_tile_count: "
                  << dataset.point_tile_blocks().size() << '\n';
        std::cout << "metadata_entries: "
                  << (dataset.metadata() ? dataset.metadata()->entries.size()
                                         : 0U)
                  << '\n';
        std::cout << "spatial_index_nodes: "
                  << (dataset.spatial_index()
                          ? dataset.spatial_index()->nodes.size()
                          : 0U)
                  << '\n';
    } catch (const std::exception& error) {
        std::cerr << "read_dataset: " << error.what() << '\n';
        return 1;
    }

    return 0;
}
