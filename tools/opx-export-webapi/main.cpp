#include <opx/opx.hpp>

#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void print_usage() {
    std::cerr << "Usage: opx-export-webapi <input.opx> <output_dir> "
                 "[--bbox minx miny minz maxx maxy maxz] "
                 "[--compact] [--no-offsets] [--no-uuids]\n";
}

std::int64_t parse_i64(const std::string& text, const char* field_name) {
    std::size_t parsed = 0;
    const long long value = std::stoll(text, &parsed, 10);
    if (parsed != text.size()) {
        throw std::invalid_argument(std::string(field_name) +
                                    " must be a signed integer.");
    }
    static_assert(sizeof(long long) >= sizeof(std::int64_t));
    return static_cast<std::int64_t>(value);
}

void write_text_file(const std::filesystem::path& path,
                     const std::string& text) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        throw std::runtime_error("Failed to open " + path.string() +
                                 " for writing.");
    }
    output << text;
    if (!text.empty() && text.back() != '\n') {
        output << '\n';
    }
}

void write_named_json(const std::filesystem::path& directory,
                      const std::string& filename,
                      const std::string& json) {
    const std::filesystem::path path = directory / filename;
    write_text_file(path, json);
    std::cout << "wrote: " << path.string() << '\n';
}

} // namespace

int main(int argc, char** argv) {
    if (argc == 2 &&
        (std::string(argv[1]) == "--help" || std::string(argv[1]) == "-h")) {
        print_usage();
        return 0;
    }

    if (argc < 3) {
        print_usage();
        return 2;
    }

    try {
        const std::filesystem::path input_path(argv[1]);
        const std::filesystem::path output_dir(argv[2]);
        std::optional<opx::Box3i> bbox;
        opx::WebApiOptions options;

        for (int i = 3; i < argc; ++i) {
            const std::string argument(argv[i]);
            if (argument == "--bbox") {
                if (i + 6 >= argc) {
                    throw std::invalid_argument(
                        "--bbox requires six integer values.");
                }
                opx::Box3i parsed_bbox;
                parsed_bbox.min.x = parse_i64(argv[++i], "minx");
                parsed_bbox.min.y = parse_i64(argv[++i], "miny");
                parsed_bbox.min.z = parse_i64(argv[++i], "minz");
                parsed_bbox.max.x = parse_i64(argv[++i], "maxx");
                parsed_bbox.max.y = parse_i64(argv[++i], "maxy");
                parsed_bbox.max.z = parse_i64(argv[++i], "maxz");
                bbox = parsed_bbox;
            } else if (argument == "--compact") {
                options.pretty_print = false;
            } else if (argument == "--no-offsets") {
                options.include_block_offsets = false;
            } else if (argument == "--no-uuids") {
                options.include_uuids = false;
            } else {
                throw std::invalid_argument("Unknown option: " + argument);
            }
        }

        std::filesystem::create_directories(output_dir);
        const opx::Dataset dataset = opx::open_dataset(input_path);

        write_named_json(output_dir,
                         "dataset_info.json",
                         opx::build_dataset_info_json(dataset, options));
        write_named_json(output_dir,
                         "tiles.json",
                         opx::build_tiles_json(dataset, bbox, options));
        write_named_json(
            output_dir,
            "attributes_schema.json",
            opx::build_attributes_schema_json(dataset, options));
        write_named_json(output_dir,
                         "images.json",
                         opx::build_images_json(dataset, options));
        write_named_json(output_dir,
                         "vectors.json",
                         opx::build_vectors_json(dataset, options));
        write_named_json(
            output_dir,
            "control_points.json",
            opx::build_control_points_json(dataset, options));
        write_named_json(output_dir,
                         "grids.json",
                         opx::build_grids_json(dataset, options));
        write_named_json(output_dir,
                         "metadata.json",
                         opx::build_metadata_json(dataset, options));

        const std::size_t tile_count = bbox
            ? dataset.query_tiles(*bbox).size()
            : (dataset.spatial_index() ? dataset.spatial_index()->nodes.size()
                                       : std::size_t{0});
        std::size_t control_point_count = 0;
        for (const opx::SurveyBlock& survey : dataset.survey_blocks()) {
            control_point_count += survey.network.control_points.size();
        }
        std::size_t grid_count = 0;
        for (const opx::GridBlock& block : dataset.grid_blocks()) {
            grid_count += block.grids.size();
        }

        std::cout << "tiles: " << tile_count << '\n';
        std::cout << "images: " << dataset.images().size() << '\n';
        std::cout << "vectors: " << dataset.vector_layers().size() << '\n';
        std::cout << "control_points: " << control_point_count << '\n';
        std::cout << "grids: " << grid_count << '\n';
        std::cout << "summary: images=" << dataset.images().size()
                  << " vectors=" << dataset.vector_layers().size()
                  << " control_points=" << control_point_count
                  << " grids=" << grid_count << '\n';
    } catch (const std::exception& error) {
        std::cerr << "opx-export-webapi: " << error.what() << '\n';
        return 1;
    }

    return 0;
}
