#include <opx/pointcloud_import.hpp>

bool test_pointcloud_import_header() {
    return opx::pointcloud_format_name(
               opx::DetectedPointCloudFormat::Unknown) == "Unknown";
}
