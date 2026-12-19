#include <opx/opx.hpp>

#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

enum class AttributeKind {
    UInt8,
    UInt16
};

struct RequestedAttribute {
    std::string name;
    AttributeKind kind;
};

struct CliOptions {
    std::filesystem::path path;
    opx::Box3i bounds;
    std::uint64_t limit = std::numeric_limits<std::uint64_t>::max();
    std::vector<RequestedAttribute> attributes;
    opx::QueryOptions query_options;
};

void print_usage() {
    std::cerr
        << "Usage: opx-dump-points <file.opx> "
           "minx miny minz maxx maxy maxz "
           "[--limit N] "
           "[--attributes classification,intensity,red,green,blue] "
           "[--lod full|coarse|adaptive] [--lod-level N] "
           "[--max-points N]\n";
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

std::uint64_t parse_u64(const std::string& text, const char* field_name) {
    std::size_t parsed = 0;
    const unsigned long long value = std::stoull(text, &parsed, 10);
    if (parsed != text.size()) {
        throw std::invalid_argument(std::string(field_name) +
                                    " must be an unsigned integer.");
    }
    return static_cast<std::uint64_t>(value);
}

RequestedAttribute parse_attribute_name(const std::string& name) {
    if (name == "classification") {
        return RequestedAttribute{name, AttributeKind::UInt8};
    }
    if (name == "intensity" || name == "red" || name == "green" ||
        name == "blue") {
        return RequestedAttribute{name, AttributeKind::UInt16};
    }
    throw std::invalid_argument("Unsupported dump attribute: " + name);
}

std::vector<RequestedAttribute> parse_attributes(const std::string& text) {
    std::vector<RequestedAttribute> attributes;
    std::stringstream input(text);
    std::string name;
    while (std::getline(input, name, ',')) {
        if (name.empty()) {
            throw std::invalid_argument("Attribute list contains an empty "
                                        "name.");
        }
        attributes.push_back(parse_attribute_name(name));
    }
    return attributes;
}

opx::LodMode parse_lod_mode(const std::string& text) {
    if (text == "full") {
        return opx::LodMode::FullResolution;
    }
    if (text == "coarse") {
        return opx::LodMode::Coarse;
    }
    if (text == "adaptive") {
        return opx::LodMode::Adaptive;
    }
    throw std::invalid_argument("Unsupported LOD mode: " + text);
}

CliOptions parse_args(int argc, char** argv) {
    if (argc < 8) {
        throw std::invalid_argument("Missing required arguments.");
    }

    CliOptions options;
    options.path = argv[1];
    options.bounds.min.x = parse_i64(argv[2], "minx");
    options.bounds.min.y = parse_i64(argv[3], "miny");
    options.bounds.min.z = parse_i64(argv[4], "minz");
    options.bounds.max.x = parse_i64(argv[5], "maxx");
    options.bounds.max.y = parse_i64(argv[6], "maxy");
    options.bounds.max.z = parse_i64(argv[7], "maxz");

    for (int i = 8; i < argc; ++i) {
        const std::string argument(argv[i]);
        const auto require_value = [&](const char* option_name) -> std::string {
            if (i + 1 >= argc) {
                throw std::invalid_argument(std::string(option_name) +
                                            " requires a value.");
            }
            ++i;
            return std::string(argv[i]);
        };

        if (argument == "--limit") {
            options.limit = parse_u64(require_value("--limit"), "--limit");
        } else if (argument == "--attributes") {
            options.attributes =
                parse_attributes(require_value("--attributes"));
        } else if (argument == "--lod") {
            options.query_options.lod_mode =
                parse_lod_mode(require_value("--lod"));
        } else if (argument == "--lod-level") {
            options.query_options.requested_lod_level =
                static_cast<std::uint32_t>(
                    parse_u64(require_value("--lod-level"), "--lod-level"));
        } else if (argument == "--max-points") {
            options.query_options.max_points =
                parse_u64(require_value("--max-points"), "--max-points");
        } else {
            throw std::invalid_argument("Unknown option: " + argument);
        }
    }

    return options;
}

void print_header(const std::vector<RequestedAttribute>& attributes) {
    std::cout << "x,y,z";
    for (const RequestedAttribute& attribute : attributes) {
        std::cout << ',' << attribute.name;
    }
    std::cout << '\n';
}

void print_attribute_value(const opx::PointBatch& batch,
                           const RequestedAttribute& attribute,
                           std::size_t index) {
    if (attribute.kind == AttributeKind::UInt8) {
        std::cout << ','
                  << static_cast<unsigned int>(
                         batch.attribute_uint8(attribute.name)[index]);
    } else {
        std::cout << ',' << batch.attribute_uint16(attribute.name)[index];
    }
}

} // namespace

int main(int argc, char** argv) {
    if (argc == 2 &&
        (std::string(argv[1]) == "--help" || std::string(argv[1]) == "-h")) {
        print_usage();
        return 0;
    }

    try {
        const CliOptions options = parse_args(argc, argv);
        const opx::Dataset dataset = opx::open_dataset(options.path);
        const std::vector<opx::PointBatch> batches =
            dataset.query_points(options.bounds, options.query_options);

        print_header(options.attributes);

        std::uint64_t written = 0;
        for (const opx::PointBatch& batch : batches) {
            for (std::size_t i = 0; i < batch.size(); ++i) {
                if (written >= options.limit) {
                    return 0;
                }
                std::cout << batch.x()[i] << ',' << batch.y()[i] << ','
                          << batch.z()[i];
                for (const RequestedAttribute& attribute :
                     options.attributes) {
                    print_attribute_value(batch, attribute, i);
                }
                std::cout << '\n';
                ++written;
            }
        }
    } catch (const std::exception& error) {
        std::cerr << "opx-dump-points: " << error.what() << '\n';
        print_usage();
        return 1;
    }

    return 0;
}
