#include <opx/opx.hpp>

#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>

namespace {

void write_text(const std::filesystem::path& path, const std::string& text) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        throw std::runtime_error("Failed to write " + path.string());
    }
    output << text << '\n';
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 3) {
        std::cerr << "Usage: export_webapi <file.opx> <output_dir>\n";
        return 2;
    }

    try {
        const opx::Dataset dataset =
            opx::open_dataset(std::filesystem::path(argv[1]));
        const std::filesystem::path output_dir(argv[2]);
        std::filesystem::create_directories(output_dir);

        // The Web API helpers generate response bodies only; this example
        // writes two of them to files without running a web server.
        opx::WebApiOptions options;
        options.pretty_print = true;
        write_text(output_dir / "dataset_info.json",
                   opx::build_dataset_info_json(dataset, options));
        write_text(output_dir / "tiles.json",
                   opx::build_tiles_json(dataset, std::nullopt, options));

        std::cout << "Wrote Web API JSON to: " << output_dir.string()
                  << '\n';
    } catch (const std::exception& error) {
        std::cerr << "export_webapi: " << error.what() << '\n';
        return 1;
    }

    return 0;
}
