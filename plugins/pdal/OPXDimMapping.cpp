#include "OPXDimMapping.hpp"

#include <array>

namespace opx::pdal_plugin {
namespace {

struct DimensionMapping {
    std::string_view opx_name;
    std::string_view pdal_name;
};

constexpr std::array<DimensionMapping, 14> kStandardMappings{{
    {"x", "X"},
    {"y", "Y"},
    {"z", "Z"},
    {"intensity", "Intensity"},
    {"classification", "Classification"},
    {"return_number", "ReturnNumber"},
    {"number_of_returns", "NumberOfReturns"},
    {"gps_time", "GpsTime"},
    {"red", "Red"},
    {"green", "Green"},
    {"blue", "Blue"},
    {"point_source_id", "PointSourceId"},
    {"scan_angle_rank", "ScanAngleRank"},
    {"user_data", "UserData"},
}};

} // namespace

std::string opx_attribute_to_pdal_dimension(std::string_view name) {
    for (const DimensionMapping& mapping : kStandardMappings) {
        if (mapping.opx_name == name) {
            return std::string(mapping.pdal_name);
        }
    }
    return std::string(name);
}

std::string pdal_dimension_to_opx_attribute(std::string_view name) {
    for (const DimensionMapping& mapping : kStandardMappings) {
        if (mapping.pdal_name == name) {
            return std::string(mapping.opx_name);
        }
    }
    return std::string(name);
}

bool is_standard_pdal_mapping(std::string_view name) {
    for (const DimensionMapping& mapping : kStandardMappings) {
        if (mapping.opx_name == name || mapping.pdal_name == name) {
            return true;
        }
    }
    return false;
}

} // namespace opx::pdal_plugin
