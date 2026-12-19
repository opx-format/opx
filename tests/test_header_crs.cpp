#include <opx/crs.hpp>

bool test_crs_header() {
    opx::CrsBlock crs;
    crs.epsg_code = 4326;
    return opx::crs_block_serialized_size(crs) >= opx::kCrsFixedPayloadSize;
}

