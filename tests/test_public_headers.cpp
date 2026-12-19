bool test_binary_io_header();
bool test_attribute_schema_header();
bool test_block_directory_header();
bool test_builder_header();
bool test_compression_header();
bool test_coordinate_model_header();
bool test_crs_header();
bool test_dataset_header();
bool test_e57_header();
bool test_geodetic_metadata_header();
bool test_grid_header();
bool test_image_header();
bool test_import_control_header();
bool test_integrity_header();
bool test_laz_header();
bool test_lod_header();
bool test_metadata_header();
bool test_opx_header();
bool test_point_batch_header();
bool test_pointcloud_import_header();
bool test_point_tile_header();
bool test_sensor_observation_header();
bool test_spatial_index_header();
bool test_streaming_header();
bool test_superblock_header();
bool test_survey_header();
bool test_transform_header();
bool test_uncertainty_header();
bool test_validation_header();
bool test_vector_layer_header();
bool test_web_api_header();

int main() {
    if (!test_binary_io_header()) {
        return 1;
    }
    if (!test_attribute_schema_header()) {
        return 1;
    }
    if (!test_block_directory_header()) {
        return 1;
    }
    if (!test_builder_header()) {
        return 1;
    }
    if (!test_compression_header()) {
        return 1;
    }
    if (!test_coordinate_model_header()) {
        return 1;
    }
    if (!test_crs_header()) {
        return 1;
    }
    if (!test_dataset_header()) {
        return 1;
    }
    if (!test_e57_header()) {
        return 1;
    }
    if (!test_geodetic_metadata_header()) {
        return 1;
    }
    if (!test_grid_header()) {
        return 1;
    }
    if (!test_image_header()) {
        return 1;
    }
    if (!test_import_control_header()) {
        return 1;
    }
    if (!test_integrity_header()) {
        return 1;
    }
    if (!test_laz_header()) {
        return 1;
    }
    if (!test_lod_header()) {
        return 1;
    }
    if (!test_metadata_header()) {
        return 1;
    }
    if (!test_opx_header()) {
        return 1;
    }
    if (!test_point_batch_header()) {
        return 1;
    }
    if (!test_pointcloud_import_header()) {
        return 1;
    }
    if (!test_point_tile_header()) {
        return 1;
    }
    if (!test_sensor_observation_header()) {
        return 1;
    }
    if (!test_spatial_index_header()) {
        return 1;
    }
    if (!test_streaming_header()) {
        return 1;
    }
    if (!test_superblock_header()) {
        return 1;
    }
    if (!test_survey_header()) {
        return 1;
    }
    if (!test_transform_header()) {
        return 1;
    }
    if (!test_uncertainty_header()) {
        return 1;
    }
    if (!test_validation_header()) {
        return 1;
    }
    if (!test_vector_layer_header()) {
        return 1;
    }
    return test_web_api_header() ? 0 : 1;
}
