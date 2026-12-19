#include <opx/sensor_observation.hpp>

bool test_sensor_observation_header() {
    opx::SensorObservationBlock block;
    block.sensor_id = 1;
    block.representation = opx::SensorRepresentation::SensorNative;

    opx::SensorObservationStream stream;
    stream.kind = opx::SensorStreamKind::Row;
    stream.type = opx::SensorStreamType::UInt32;

    return opx::sensor_representation_value(block.representation) == 2 &&
           opx::sensor_stream_type_size(stream.type) == 4 &&
           opx::sensor_stream_kind_name(opx::SensorStreamKind::SlopeDistance) ==
               "SlopeDistance";
}

