#include <opx/attribute_schema.hpp>

bool test_attribute_schema_header() {
    opx::AttributeSchema schema;
    schema.add_uint8("classification");
    return schema.find("classification") != nullptr &&
           opx::attribute_type_size(opx::AttributeType::UInt8) == 1;
}
