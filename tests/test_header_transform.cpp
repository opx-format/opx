#include <opx/transform.hpp>

bool test_transform_header() {
    opx::TransformBlock block;
    opx::TransformRecord record;
    record.transform_id = 1;
    record.name = "header-transform";
    record.type = opx::TransformType::Matrix4x4;
    block.transforms.push_back(record);
    return opx::transform_type_value(record.type) == 1 &&
           opx::is_known_transform_type(6) &&
           opx::transform_type_name(opx::TransformType::SensorPose) ==
               "SensorPose";
}
