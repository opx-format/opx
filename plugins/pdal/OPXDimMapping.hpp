#pragma once

#include <string>
#include <string_view>

namespace opx::pdal_plugin {

std::string opx_attribute_to_pdal_dimension(std::string_view name);
std::string pdal_dimension_to_opx_attribute(std::string_view name);
bool is_standard_pdal_mapping(std::string_view name);

} // namespace opx::pdal_plugin
