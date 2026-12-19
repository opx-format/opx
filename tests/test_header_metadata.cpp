#include <opx/metadata.hpp>

bool test_metadata_header() {
    opx::MetadataBlock metadata;
    metadata.set_string("format.name", "OPX");
    metadata.set_bool("example.enabled", true);

    return metadata.has("format.name") &&
           metadata.get_string("format.name") == "OPX" &&
           metadata.get_bool("example.enabled") &&
           opx::metadata_value_type_value(opx::MetadataValueType::String) == 1;
}
