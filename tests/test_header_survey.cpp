#include <opx/survey.hpp>

bool test_survey_header() {
    opx::SurveyBlock survey;
    opx::ControlPoint point;
    point.id = 1;
    point.name = "CP-001";
    point.point_type = opx::ControlPointType::Control;
    survey.network.control_points.push_back(point);

    return opx::control_point_type_value(point.point_type) == 1 &&
           opx::is_known_control_point_type(4) &&
           opx::control_point_type_name(opx::ControlPointType::Check) ==
               "Check";
}
