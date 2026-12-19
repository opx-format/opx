#include "OPXDimMapping.hpp"

#include <iostream>
#include <string>

namespace {

struct TestContext {
    int failures = 0;

    void expect(bool condition, const char* message) {
        if (!condition) {
            std::cerr << "FAIL: " << message << '\n';
            ++failures;
        }
    }
};

void test_standard_mappings(TestContext& context) {
    using opx::pdal_plugin::opx_attribute_to_pdal_dimension;
    using opx::pdal_plugin::pdal_dimension_to_opx_attribute;

    context.expect(opx_attribute_to_pdal_dimension("x") == "X",
                   "x maps to PDAL X");
    context.expect(opx_attribute_to_pdal_dimension("y") == "Y",
                   "y maps to PDAL Y");
    context.expect(opx_attribute_to_pdal_dimension("z") == "Z",
                   "z maps to PDAL Z");
    context.expect(opx_attribute_to_pdal_dimension("intensity") ==
                       "Intensity",
                   "intensity maps to PDAL Intensity");
    context.expect(opx_attribute_to_pdal_dimension("classification") ==
                       "Classification",
                   "classification maps to PDAL Classification");
    context.expect(opx_attribute_to_pdal_dimension("return_number") ==
                       "ReturnNumber",
                   "return_number maps to PDAL ReturnNumber");
    context.expect(opx_attribute_to_pdal_dimension("number_of_returns") ==
                       "NumberOfReturns",
                   "number_of_returns maps to PDAL NumberOfReturns");
    context.expect(opx_attribute_to_pdal_dimension("gps_time") == "GpsTime",
                   "gps_time maps to PDAL GpsTime");
    context.expect(opx_attribute_to_pdal_dimension("point_source_id") ==
                       "PointSourceId",
                   "point_source_id maps to PDAL PointSourceId");
    context.expect(opx_attribute_to_pdal_dimension("scan_angle_rank") ==
                       "ScanAngleRank",
                   "scan_angle_rank maps to PDAL ScanAngleRank");
    context.expect(opx_attribute_to_pdal_dimension("user_data") == "UserData",
                   "user_data maps to PDAL UserData");

    context.expect(pdal_dimension_to_opx_attribute("Intensity") ==
                       "intensity",
                   "PDAL Intensity maps to intensity");
    context.expect(pdal_dimension_to_opx_attribute("Classification") ==
                       "classification",
                   "PDAL Classification maps to classification");
    context.expect(pdal_dimension_to_opx_attribute("GpsTime") == "gps_time",
                   "PDAL GpsTime maps to gps_time");
}

void test_rgb_mappings(TestContext& context) {
    using opx::pdal_plugin::opx_attribute_to_pdal_dimension;
    using opx::pdal_plugin::pdal_dimension_to_opx_attribute;

    context.expect(opx_attribute_to_pdal_dimension("red") == "Red",
                   "red maps to PDAL Red");
    context.expect(opx_attribute_to_pdal_dimension("green") == "Green",
                   "green maps to PDAL Green");
    context.expect(opx_attribute_to_pdal_dimension("blue") == "Blue",
                   "blue maps to PDAL Blue");
    context.expect(pdal_dimension_to_opx_attribute("Red") == "red",
                   "PDAL Red maps to red");
    context.expect(pdal_dimension_to_opx_attribute("Green") == "green",
                   "PDAL Green maps to green");
    context.expect(pdal_dimension_to_opx_attribute("Blue") == "blue",
                   "PDAL Blue maps to blue");
}

void test_custom_and_standard_detection(TestContext& context) {
    using opx::pdal_plugin::is_standard_pdal_mapping;
    using opx::pdal_plugin::opx_attribute_to_pdal_dimension;
    using opx::pdal_plugin::pdal_dimension_to_opx_attribute;

    context.expect(opx_attribute_to_pdal_dimension("confidence") ==
                       "confidence",
                   "custom OPX attribute maps to itself");
    context.expect(pdal_dimension_to_opx_attribute("CustomDimension") ==
                       "CustomDimension",
                   "custom PDAL dimension maps to itself");
    context.expect(is_standard_pdal_mapping("intensity"),
                   "standard OPX attribute is detected");
    context.expect(is_standard_pdal_mapping("Intensity"),
                   "standard PDAL dimension is detected");
    context.expect(!is_standard_pdal_mapping("confidence"),
                   "custom OPX attribute is not standard");
}

} // namespace

int main() {
    TestContext context;
    test_standard_mappings(context);
    test_rgb_mappings(context);
    test_custom_and_standard_detection(context);

    if (context.failures != 0) {
        std::cerr << context.failures << " PDAL dimension mapping checks failed\n";
        return 1;
    }

    std::cout << "PDAL dimension mapping tests passed\n";
    return 0;
}
