#include <opx/vector_layer.hpp>

bool test_vector_layer_header() {
    opx::VectorLayerBlock layer;
    layer.layer_name = "header-test";
    layer.features.push_back(opx::VectorFeature{});

    return opx::vector_geometry_type_value(
               opx::VectorGeometryType::LineString) == 1 &&
           opx::is_known_vector_geometry_type(5) &&
           opx::vector_geometry_type_name(
               opx::VectorGeometryType::TextLabel) == "TextLabel";
}
