#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

std::string read_text(const std::filesystem::path& path) {
    std::ifstream input(path);
    if (!input) {
        throw std::runtime_error("Failed to open " + path.string());
    }
    return std::string(std::istreambuf_iterator<char>(input),
                       std::istreambuf_iterator<char>());
}

bool contains(std::string_view text, std::string_view needle) {
    return text.find(needle) != std::string_view::npos;
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "Usage: opx-test-pdal-reader-contract <contract.md>\n";
        return 2;
    }

    try {
        const std::string text = read_text(argv[1]);
        const std::vector<std::string_view> required_terms{
            "readers.opx",
            "filename",
            "bounds",
            "lod_mode",
            "lod_level",
            "max_points",
            "Box3i",
            "QueryOptions",
            "MetadataBlock",
            "OPXDimMapping"};
        int failures = 0;
        for (const std::string_view term : required_terms) {
            if (!contains(text, term)) {
                std::cerr << "Missing reader contract term: " << term << '\n';
                ++failures;
            }
        }
        if (failures != 0) {
            return 1;
        }
        std::cout << "PDAL reader contract checks passed\n";
    } catch (const std::exception& error) {
        std::cerr << "opx-test-pdal-reader-contract: " << error.what()
                  << '\n';
        return 1;
    }

    return 0;
}
