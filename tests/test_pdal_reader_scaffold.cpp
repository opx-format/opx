#include "OPXReader.hpp"

#include <cstdint>
#include <exception>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

} // namespace

int main() {
    try {
        opx::pdal_plugin::OPXReaderSkeleton reader;
        expect(std::string(reader.name()) == "readers.opx",
               "reader stage name should be readers.opx");
        expect(reader.description().find("OPX") != std::string::npos,
               "reader description should mention OPX");
        expect(opx::pdal_plugin::OPXReaderSkeleton::option_summary().find(
                   "filename") != std::string::npos,
               "reader option summary should mention filename");

        opx::pdal_plugin::OPXReaderOptions options;
        options.filename = std::filesystem::path("sample.opx");
        options.bounds = opx::pdal_plugin::ReaderBounds{0, 1, 2, 3, 4, 5};
        options.lod_mode = opx::pdal_plugin::ReaderLodMode::Adaptive;
        options.lod_level = std::uint32_t{2};
        options.max_points = std::uint64_t{100};
        reader.set_options(options);

        expect(reader.filename() == std::filesystem::path("sample.opx"),
               "reader filename should come from options");
        expect(opx::pdal_plugin::reader_lod_mode_name(
                   opx::pdal_plugin::ReaderLodMode::Adaptive) == "adaptive",
               "adaptive LOD mode name should be stable");
        expect(opx::pdal_plugin::parse_reader_lod_mode("coarse") ==
                   opx::pdal_plugin::ReaderLodMode::Coarse,
               "coarse LOD mode should parse");
        expect(!opx::pdal_plugin::parse_reader_lod_mode("unexpected"),
               "unknown LOD mode should not parse");
        expect(opx::pdal_plugin::describe_reader_bounds(*options.bounds) ==
                   "0,1,2,3,4,5",
               "reader bounds description should be stable");

        reader.initialize();
        reader.addDimensions();
        reader.ready();
        expect(reader.run() == 0,
               "reader scaffold should not emit points before PDAL plumbing");
        reader.done();

        std::cout << "PDAL reader scaffold tests passed\n";
    } catch (const std::exception& error) {
        std::cerr << "opx-test-pdal-reader-scaffold: " << error.what()
                  << '\n';
        return 1;
    }

    return 0;
}
