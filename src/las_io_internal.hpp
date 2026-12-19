#pragma once

#include <opx/las.hpp>

#include <cstdint>
#include <iosfwd>

namespace opx::detail {

void write_las_header_record(std::ostream& output,
                             const LasPublicHeader& header);
void write_las_vlr_record(std::ostream& output, const LasVlr& vlr);
void write_las_point_record_with_extra(std::ostream& output,
                                       const LasPoint& point,
                                       LasPointFormat format,
                                       std::uint16_t extra_record_length);

} // namespace opx::detail
