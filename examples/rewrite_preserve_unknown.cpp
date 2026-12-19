#include <opx/opx.hpp>

#include <exception>
#include <filesystem>
#include <iostream>

int main(int argc, char** argv) {
    if (argc != 3) {
        std::cerr << "Usage: rewrite_preserve_unknown <input.opx> "
                     "<output.opx>\n";
        return 2;
    }

    try {
        // Rewrites known blocks and copies unknown optional block payloads
        // byte-for-byte so newer OPX extensions are not discarded.
        opx::DatasetRewriteOptions options;
        options.validate_output = true;
        opx::rewrite_dataset_preserving_unknown_blocks(
            std::filesystem::path(argv[1]),
            std::filesystem::path(argv[2]),
            options);

        std::cout << "Rewritten OPX file: " << argv[2] << '\n';
    } catch (const std::exception& error) {
        std::cerr << "rewrite_preserve_unknown: " << error.what() << '\n';
        return 1;
    }

    return 0;
}
