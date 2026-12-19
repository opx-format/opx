#include <opx/docsys_project.hpp>
#include <iostream>
#include <string_view>

int main(int argc, char** argv) {
    auto usage = [](std::ostream& out) {
        out << "Usage: opx-project-info --docsys input.opx [--state|--verify-ifc|--component OWNER]\n";
    };
    if (argc == 2 && std::string_view(argv[1]) == "--help") {
        usage(std::cout);
        return 0;
    }
    if (argc >= 3 && std::string_view(argv[1]) == "--docsys") {
        const std::string_view option = argc > 3 ? argv[3] : "";
        if (!(argc == 3 || (argc == 4 && (option == "--state" || option == "--verify-ifc")) ||
              (argc == 5 && option == "--component"))) {
            usage(std::cerr);
            return 2;
        }
        try {
            opx::FileRangeReader file(argv[2]);
            const opx::DocSysProject project(file);
            std::cout << "generation: " << project.generation() << "\nmembers: " << project.members().size()
                      << "\nmanifest: " << project.manifest_json() << '\n';
            for (const auto& cloud : project.clouds())
                std::cout << "cloud: " << cloud.id << " tiles=" << cloud.tiles.size() << " tile_points=" << cloud.points << '\n';
            if (option == "--component") {
                std::cout << project.component_json(argv[4]) << '\n';
            } else if (option == "--verify-ifc") {
                project.verify_ifc();
                std::cout << "IFC and index SHA-256 verified\n";
            } else if (argc == 4) std::cout << project.state_json() << '\n';
            return 0;
        } catch (const std::exception& error) {
            std::cerr << error.what() << '\n';
            return 1;
        }
    }
    usage(std::cerr);
    return 2;
}
