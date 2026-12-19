#include <opx/coordinate_model.hpp>

bool test_coordinate_model_header() {
    opx::CoordinateModel model;
    model.unit_name = "metre";
    return model.is_valid();
}

