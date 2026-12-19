#include <opx/geodetic_metadata.hpp>

bool test_geodetic_metadata_header() {
    opx::GeodeticMetadataBlock block;
    opx::GeodeticMetadataRecord record;
    record.record_id = 1;
    record.scope = opx::GeodeticMetadataScope::Dataset;
    record.name = "header-geodetic";
    block.records.push_back(record);

    return opx::geodetic_metadata_scope_value(record.scope) == 1 &&
           opx::is_known_geodetic_metadata_scope(3) &&
           opx::geodetic_metadata_scope_name(
               opx::GeodeticMetadataScope::Transform) == "Transform";
}

