#include <opx/opx.hpp>

#include <cstdint>
#include <exception>
#include <filesystem>
#include <iostream>
#include <string>

namespace {
constexpr std::uint64_t kLargeRewriteWarningBytes =
    4ULL * 1024ULL * 1024ULL * 1024ULL;
}

int main(int argc, char** argv) {
    if (argc == 2 &&
        (std::string(argv[1]) == "--help" || std::string(argv[1]) == "-h")) {
        std::cout << "Usage: opx-rewrite <input.opx> <output.opx>\n";
        return 0;
    }

    if (argc != 3) {
        std::cerr << "Usage: opx-rewrite <input.opx> <output.opx>\n";
        return 2;
    }

    try {
        const std::filesystem::path input_path(argv[1]);
        const std::filesystem::path output_path(argv[2]);
        const std::uint64_t input_size =
            static_cast<std::uint64_t>(std::filesystem::file_size(input_path));
        if (input_size > kLargeRewriteWarningBytes) {
            std::cerr
                << "warning: opx-rewrite currently rebuilds the output file; "
                   "large OPX files may require a full copy and comparable "
                   "temporary storage.\n";
        }

        opx::DatasetRewriteOptions options;
        options.validate_output = true;
        opx::rewrite_dataset_preserving_unknown_blocks(
            input_path, output_path, options);

        const opx::Dataset output = opx::open_dataset(output_path);
        std::cout << "Rewritten OPX file: " << output_path.string() << '\n';
        std::cout << "block_count: "
                  << output.root_directory().descriptors.size() << '\n';
        std::cout << "unknown_optional_blocks: "
                  << output.unknown_optional_blocks().size() << '\n';
    } catch (const std::exception& error) {
        std::cerr << "opx-rewrite: " << error.what() << '\n';
        return 1;
    }

    return 0;
}
