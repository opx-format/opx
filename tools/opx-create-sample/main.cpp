#include <opx/opx.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {

std::uint64_t align_up_to_8(std::uint64_t value) {
    return ((value + 7U) / 8U) * static_cast<std::uint64_t>(8U);
}

void write_zero_padding_to(std::ostream& output,
                           std::uint64_t current_offset,
                           std::uint64_t target_offset) {
    if (target_offset < current_offset) {
        throw opx::io::BinaryIoError("Sample block offsets are inconsistent.");
    }

    const std::array<char, 8> padding{};
    std::uint64_t remaining = target_offset - current_offset;
    while (remaining != 0) {
        const std::size_t chunk =
            static_cast<std::size_t>(std::min<std::uint64_t>(
                remaining, padding.size()));
        opx::io::write_bytes(output, padding.data(), chunk);
        remaining -= chunk;
    }
}

void print_usage() {
    std::cerr
        << "Usage: opx-create-sample [--with-point-tile] "
           "[--with-image] [--with-vector] [--with-survey] "
           "[--with-grid] [--with-transform] [--with-integrity] "
           "[--with-geodetic-metadata] [--with-quality] "
           "[--with-sensor-observations] "
           "[--with-lod] [--compress-rle] [--compress-zstd] <output.opx>\n";
}

std::vector<std::uint8_t> string_to_bytes(const std::string& bytes) {
    return std::vector<std::uint8_t>(bytes.begin(), bytes.end());
}

template <typename Writer>
std::vector<std::uint8_t> serialize_to_bytes(Writer writer) {
    std::ostringstream output(std::ios::out | std::ios::binary);
    writer(output);
    return string_to_bytes(output.str());
}

void apply_zstd_to_attribute_streams(opx::PointTile& tile) {
    for (const opx::AttributeDescriptor& attribute : tile.schema.attributes) {
        for (std::uint16_t component = 0;
             component < attribute.component_count;
             ++component) {
            const std::uint32_t stream_index =
                opx::point_tile_attribute_stream_index(
                    tile, attribute.name, component);
            if (!tile.stream_compression.empty() &&
                tile.stream_compression[stream_index].codec ==
                    opx::CompressionCodec::RleUInt8) {
                continue;
            }
            opx::set_point_tile_attribute_compression(
                tile, attribute.name, opx::CompressionCodec::Zstd,
                component);
        }
    }
}

opx::PointTile make_sample_point_tile(bool compress_rle,
                                      bool compress_zstd) {
    opx::PointTile tile;
    tile.point_count = 3;
    tile.schema.schema_id = 1;
    tile.schema.add_uint16("intensity");
    tile.schema.add_uint8("classification");
    tile.schema.add_uint16("red");
    tile.schema.add_uint16("green");
    tile.schema.add_uint16("blue");
    tile.tile_origin = opx::IntVector3{0, 5700000, 0};
    tile.tile_bbox_min_delta = opx::IntVector3{0, 0, 0};
    tile.tile_bbox_max_delta = opx::IntVector3{2000, 2000, 100};
    tile.position_delta_type = opx::PositionDeltaType::Int32;
    tile.positions.x_i32 = {0, 1000, 2000};
    tile.positions.y_i32 = {0, 1000, 2000};
    tile.positions.z_i32 = {0, 0, 100};
    tile.set_attribute<std::uint16_t>("intensity", {100, 110, 120});
    tile.set_attribute<std::uint8_t>("classification", {2, 2, 6});
    tile.set_attribute<std::uint16_t>("red", {65535, 60000, 50000});
    tile.set_attribute<std::uint16_t>("green", {10000, 20000, 30000});
    tile.set_attribute<std::uint16_t>("blue", {5000, 7000, 9000});
    if (compress_rle) {
        opx::set_point_tile_attribute_compression(
            tile, "classification", opx::CompressionCodec::RleUInt8);
    }
    if (compress_zstd) {
        apply_zstd_to_attribute_streams(tile);
    }
    return tile;
}

opx::SpatialIndex make_sample_spatial_index(
    const opx::PointTile& point_tile,
    const opx::BlockDescriptor& point_tile_descriptor) {
    opx::SpatialIndex index;
    index.root_bbox_min = opx::IntVector3{
        point_tile.tile_origin.x + point_tile.tile_bbox_min_delta.x,
        point_tile.tile_origin.y + point_tile.tile_bbox_min_delta.y,
        point_tile.tile_origin.z + point_tile.tile_bbox_min_delta.z};
    index.root_bbox_max = opx::IntVector3{
        point_tile.tile_origin.x + point_tile.tile_bbox_max_delta.x,
        point_tile.tile_origin.y + point_tile.tile_bbox_max_delta.y,
        point_tile.tile_origin.z + point_tile.tile_bbox_max_delta.z};

    opx::SpatialNodeDescriptor node;
    node.node_id = 1;
    node.lod_level = 0;
    node.bbox_min = index.root_bbox_min;
    node.bbox_max = index.root_bbox_max;
    node.point_count = point_tile.point_count;
    std::copy_n(point_tile_descriptor.uuid,
                sizeof(point_tile_descriptor.uuid),
                node.point_tile_block_uuid);
    node.point_tile_payload_offset = point_tile_descriptor.payload_offset;
    node.point_tile_payload_size = point_tile_descriptor.payload_size;
    index.nodes.push_back(node);
    return index;
}

opx::ImageBlock make_sample_image(
    const opx::BlockDescriptor* point_tile_descriptor) {
    opx::ImageBlock image;
    image.image_type = opx::ImageType::Perspective;
    image.encoding = opx::ImageEncoding::JPEG;
    image.width = 2;
    image.height = 2;

    opx::ImagePose pose;
    pose.position = opx::IntVector3{500000, 5700000, 100};
    pose.orientation_quaternion = {0.0, 0.0, 0.0, 1.0};
    image.pose = pose;

    opx::PerspectiveCameraIntrinsics intrinsics;
    intrinsics.width = image.width;
    intrinsics.height = image.height;
    intrinsics.focal_x = 1200.0;
    intrinsics.focal_y = 1200.0;
    intrinsics.principal_x = 1.0;
    intrinsics.principal_y = 1.0;
    intrinsics.distortion_model = "none";
    image.intrinsics = intrinsics;

    if (point_tile_descriptor != nullptr) {
        std::array<std::uint8_t, 16> uuid{};
        std::copy_n(point_tile_descriptor->uuid,
                    sizeof(point_tile_descriptor->uuid),
                    uuid.begin());
        image.linked_point_tile_uuids.push_back(uuid);
    }

    image.encoded_image = {0xffU, 0xd8U, 0xffU, 0xe0U,
                           0x00U, 0x10U, 0xffU, 0xd9U};
    return image;
}

std::array<std::uint8_t, 16> descriptor_uuid(
    const opx::BlockDescriptor& descriptor) {
    std::array<std::uint8_t, 16> uuid{};
    std::copy_n(descriptor.uuid, sizeof(descriptor.uuid), uuid.begin());
    return uuid;
}

opx::LodSummaryBlock make_sample_lod_summary(
    const opx::BlockDescriptor& point_tile_descriptor,
    const opx::PointTile& point_tile) {
    opx::LodSummaryBlock block;
    opx::add_lod_summaries_for_tile(block,
                                    descriptor_uuid(point_tile_descriptor),
                                    point_tile.point_count,
                                    2);
    return block;
}

opx::MetadataValue make_string_metadata_value(std::string value) {
    opx::MetadataValue metadata_value;
    metadata_value.type = opx::MetadataValueType::String;
    metadata_value.string_value = std::move(value);
    return metadata_value;
}

opx::MetadataValue make_uint64_metadata_value(std::uint64_t value) {
    opx::MetadataValue metadata_value;
    metadata_value.type = opx::MetadataValueType::UInt64;
    metadata_value.uint64_value = value;
    return metadata_value;
}

opx::VectorLayerBlock make_sample_vector_layer(
    const opx::BlockDescriptor* point_tile_descriptor,
    const opx::BlockDescriptor* image_descriptor) {
    opx::VectorLayerBlock layer;
    layer.geometry_type = opx::VectorGeometryType::LineString;
    layer.layer_name = "sample-vector";
    layer.layer_metadata.set_string("layer.kind", "survey-line");
    layer.layer_metadata.set_string("generator.name", "opx-create-sample");

    opx::VectorFeature feature;
    feature.feature_id = 1;

    opx::VectorGeometryPart part;
    part.points = {opx::VectorPoint{0, 5700000, 0},
                   opx::VectorPoint{1000, 5701000, 0},
                   opx::VectorPoint{2000, 5702000, 100}};
    feature.parts.push_back(std::move(part));
    feature.attributes.push_back(opx::MetadataEntry{
        "feature.kind", make_string_metadata_value("sample-line")});

    if (point_tile_descriptor != nullptr) {
        feature.linked_point_tile_uuids.push_back(
            descriptor_uuid(*point_tile_descriptor));
    }
    if (image_descriptor != nullptr) {
        feature.linked_image_uuids.push_back(descriptor_uuid(*image_descriptor));
    }

    layer.features.push_back(std::move(feature));
    return layer;
}

opx::SurveyBlock make_sample_survey_block() {
    opx::SurveyBlock survey;

    opx::ControlPoint control_a;
    control_a.id = 1;
    control_a.name = "CP-001";
    control_a.position = opx::IntVector3{0, 5700000, 0};
    control_a.accuracy_x = 0.002;
    control_a.accuracy_y = 0.002;
    control_a.accuracy_z = 0.003;
    control_a.point_type = opx::ControlPointType::Control;
    control_a.attributes.push_back(opx::MetadataEntry{
        "marker.kind", make_string_metadata_value("brass-disc")});

    opx::ControlPoint control_b;
    control_b.id = 2;
    control_b.name = "CHK-001";
    control_b.position = opx::IntVector3{2000, 5702000, 100};
    control_b.accuracy_x = 0.003;
    control_b.accuracy_y = 0.003;
    control_b.accuracy_z = 0.004;
    control_b.point_type = opx::ControlPointType::Check;
    control_b.attributes.push_back(opx::MetadataEntry{
        "marker.kind", make_string_metadata_value("painted-target")});

    survey.network.control_points.push_back(std::move(control_a));
    survey.network.control_points.push_back(std::move(control_b));

    opx::ScanSetup setup;
    setup.id = 10;
    setup.name = "SETUP-001";
    setup.position = opx::IntVector3{500, 5700500, 150};
    setup.orientation_quaternion = {0.0, 0.0, 0.0, 1.0};
    setup.timestamp = "2026-05-29T10:00:00Z";
    setup.instrument_name = "sample scanner";
    setup.serial_number = "SN-SAMPLE";
    setup.attributes.push_back(opx::MetadataEntry{
        "occupation.index", make_uint64_metadata_value(1)});
    survey.network.scan_setups.push_back(std::move(setup));

    opx::SurveyObservation observation_a;
    observation_a.id = 100;
    observation_a.setup_id = 10;
    observation_a.target_control_point_id = 1;
    observation_a.observed_position = opx::IntVector3{1, 5700001, 0};
    observation_a.residual_x = 0.001;
    observation_a.residual_y = -0.001;
    observation_a.residual_z = 0.0;
    observation_a.sigma_x = 0.002;
    observation_a.sigma_y = 0.002;
    observation_a.sigma_z = 0.003;

    opx::SurveyObservation observation_b;
    observation_b.id = 101;
    observation_b.setup_id = 10;
    observation_b.target_control_point_id = 2;
    observation_b.observed_position = opx::IntVector3{1999, 5701999, 99};
    observation_b.residual_x = -0.001;
    observation_b.residual_y = 0.001;
    observation_b.residual_z = -0.001;
    observation_b.sigma_x = 0.003;
    observation_b.sigma_y = 0.003;
    observation_b.sigma_z = 0.004;

    survey.network.observations.push_back(std::move(observation_a));
    survey.network.observations.push_back(std::move(observation_b));
    return survey;
}

opx::GridBlock make_sample_grid_block() {
    opx::GridBlock block;

    opx::GridDefinition grid;
    grid.grid_id = 100;
    grid.name = "sample-geoid";
    grid.grid_type = opx::GridType::GeoidHeightGrid;
    grid.source_crs = "EPSG:32633";
    grid.target_crs = "EPSG:32633+sample-geoid";
    grid.unit_name = "metre";
    grid.origin = opx::IntVector3{0, 5700000, 0};
    grid.spacing_x = opx::RationalScale{1, 1};
    grid.spacing_y = opx::RationalScale{1, 1};
    grid.width = 2;
    grid.height = 2;
    grid.component_count = 1;
    grid.no_data_present = false;
    grid.no_data_value = -9999.0;
    grid.values = {42.0, 42.1, 42.2, 42.3};
    grid.metadata.push_back(opx::MetadataEntry{
        "grid.kind", make_string_metadata_value("geoid-height")});
    block.grids.push_back(std::move(grid));

    opx::TransformationDefinition transformation;
    transformation.id = 1;
    transformation.name = "sample-vertical-correction";
    transformation.source_crs = "EPSG:32633";
    transformation.target_crs = "EPSG:32633+sample-geoid";
    transformation.method = "geoid-height-grid";
    transformation.grid_ids.push_back(100);
    transformation.parameters.push_back(opx::MetadataEntry{
        "parameter.direction", make_string_metadata_value("ellipsoid-to-orthometric")});
    block.transformations.push_back(std::move(transformation));

    return block;
}

opx::TransformBlock make_sample_transform_block() {
    opx::TransformBlock block;

    opx::TransformRecord local;
    local.transform_id = 1;
    local.name = "sample-local-engineering";
    local.type = opx::TransformType::LocalEngineeringTransform;
    local.source_crs = "EPSG:32633";
    local.target_crs = "sample-local-site";
    local.local_engineering.origin = opx::IntVector3{500000, 5700000, 0};
    local.local_engineering.rotation_quaternion = {0.0, 0.0, 0.0, 1.0};
    local.local_engineering.scale = 1.0;
    local.metadata.push_back(opx::MetadataEntry{
        "transform.kind", make_string_metadata_value("local-engineering")});
    for (std::size_t i = 0; i < local.uuid.size(); ++i) {
        local.uuid[i] = static_cast<std::uint8_t>(0x10U + i);
    }
    block.transforms.push_back(std::move(local));

    opx::TransformRecord helmert;
    helmert.transform_id = 2;
    helmert.name = "sample-helmert";
    helmert.type = opx::TransformType::Helmert7Parameter;
    helmert.source_crs = "EPSG:32633";
    helmert.target_crs = "sample-adjusted";
    helmert.parent_transform_id = 1;
    helmert.helmert7.tx = 0.01;
    helmert.helmert7.ty = -0.02;
    helmert.helmert7.tz = 0.005;
    helmert.helmert7.scale_ppm = 0.0;
    for (std::size_t i = 0; i < helmert.uuid.size(); ++i) {
        helmert.uuid[i] = static_cast<std::uint8_t>(0x20U + i);
    }
    block.transforms.push_back(std::move(helmert));

    opx::TransformRecord station;
    station.transform_id = 3;
    station.name = "sample-station-pose";
    station.type = opx::TransformType::StationPose;
    station.source_crs = "sample-local-site";
    station.target_crs = "scanner-frame";
    station.parent_transform_id = 1;
    station.station_pose.station_id = 10;
    station.station_pose.position = opx::IntVector3{500, 5700500, 150};
    station.station_pose.orientation_quaternion = {0.0, 0.0, 0.0, 1.0};
    for (std::size_t i = 0; i < station.uuid.size(); ++i) {
        station.uuid[i] = static_cast<std::uint8_t>(0x30U + i);
    }
    block.transforms.push_back(std::move(station));

    return block;
}

opx::GeodeticMetadataBlock make_sample_geodetic_metadata_block() {
    opx::GeodeticMetadataBlock block;
    opx::GeodeticMetadataRecord record;
    record.record_id = 1;
    record.scope = opx::GeodeticMetadataScope::Dataset;
    record.name = "sample geodetic metadata";
    record.vertical_datum_name = "EVRF2019";
    record.vertical_datum_authority = "EPSG";
    record.vertical_datum_code = "7837";
    record.geoid_model_name = "Sample geoid model";
    record.geoid_model_version = "1.0";
    record.geoid_model_authority = "OPX";
    record.geoid_model_uri = "https://example.invalid/opx/sample-geoid";
    record.coordinate_epoch = 2024.5;
    record.vertical_deflection_present = true;
    record.deflection_xi_arcsec = 0.12;
    record.deflection_eta_arcsec = -0.08;
    opx::MetadataEntry geoid_kind;
    geoid_kind.key = "geoid.kind";
    geoid_kind.value.type = opx::MetadataValueType::String;
    geoid_kind.value.string_value = "sample";
    record.metadata.push_back(std::move(geoid_kind));
    block.records.push_back(std::move(record));
    return block;
}

opx::QualityBlock make_sample_quality_block(
    const opx::BlockDescriptor* point_tile_descriptor) {
    opx::QualityBlock block;

    opx::QualityRecord dataset_quality;
    dataset_quality.target_kind = opx::QualityTargetKind::Dataset;
    dataset_quality.covariance_type = opx::CovarianceType::Diagonal3;
    dataset_quality.values = {0.000001, 0.000001, 0.000004};
    dataset_quality.unit = "m^2";
    dataset_quality.confidence_level = 0.95;
    block.records.push_back(std::move(dataset_quality));

    if (point_tile_descriptor != nullptr) {
        opx::QualityRecord tile_quality;
        tile_quality.target_kind = opx::QualityTargetKind::PointTile;
        tile_quality.target_uuid = descriptor_uuid(*point_tile_descriptor);
        tile_quality.covariance_type = opx::CovarianceType::Scalar;
        tile_quality.values = {0.000001};
        tile_quality.unit = "m^2";
        opx::MetadataEntry source;
        source.key = "quality.source";
        source.value.type = opx::MetadataValueType::String;
        source.value.string_value = "synthetic";
        tile_quality.metadata.push_back(std::move(source));
        block.records.push_back(std::move(tile_quality));
    }
    return block;
}

std::vector<std::uint8_t> make_f64_stream(
    const std::vector<double>& values) {
    return serialize_to_bytes([&](std::ostream& out) {
        for (const double value : values) {
            opx::io::write_f64_le(out, value);
        }
    });
}

opx::SensorObservationStream make_sensor_stream(
    opx::SensorStreamKind kind,
    const std::vector<double>& values) {
    opx::SensorObservationStream stream;
    stream.kind = kind;
    stream.type = opx::SensorStreamType::Float64;
    stream.scale = {1, 1};
    stream.data = make_f64_stream(values);
    stream.compression.codec = opx::CompressionCodec::None;
    stream.compression.uncompressed_size =
        static_cast<std::uint64_t>(stream.data.size());
    stream.compression.compressed_size =
        static_cast<std::uint64_t>(stream.data.size());
    return stream;
}

opx::SensorObservationBlock make_sample_sensor_observation_block(
    const opx::BlockDescriptor* point_tile_descriptor) {
    opx::SensorObservationBlock block;
    block.sensor_id = 1;
    block.station_id = 1;
    if (point_tile_descriptor != nullptr) {
        block.linked_point_tile_uuid = descriptor_uuid(*point_tile_descriptor);
    }
    block.representation = opx::SensorRepresentation::Spherical;
    block.observation_count = 3;
    block.streams.push_back(make_sensor_stream(
        opx::SensorStreamKind::HorizontalAngle, {0.0, 0.1, 0.2}));
    block.streams.push_back(make_sensor_stream(
        opx::SensorStreamKind::VerticalAngle, {0.0, 0.01, 0.02}));
    block.streams.push_back(make_sensor_stream(
        opx::SensorStreamKind::SlopeDistance, {10.0, 11.0, 12.0}));
    block.streams.push_back(make_sensor_stream(
        opx::SensorStreamKind::Intensity, {100.0, 110.0, 120.0}));
    return block;
}

} // namespace

int main(int argc, char** argv) {
    bool with_point_tile = false;
    bool with_image = false;
    bool with_vector = false;
    bool with_survey = false;
    bool with_grid = false;
    bool with_transform = false;
    bool with_integrity = false;
    bool with_geodetic_metadata = false;
    bool with_quality = false;
    bool with_sensor_observations = false;
    bool compress_rle = false;
    bool compress_zstd = false;
    bool with_lod = false;
    const char* output_path = nullptr;

    for (int i = 1; i < argc; ++i) {
        const std::string argument(argv[i]);
        if (argument == "--help" || argument == "-h") {
            print_usage();
            return 0;
        }
        if (argument == "--with-point-tile") {
            with_point_tile = true;
        } else if (argument == "--with-image") {
            with_image = true;
        } else if (argument == "--with-vector") {
            with_vector = true;
        } else if (argument == "--with-survey") {
            with_survey = true;
        } else if (argument == "--with-grid") {
            with_grid = true;
        } else if (argument == "--with-transform") {
            with_transform = true;
        } else if (argument == "--with-integrity") {
            with_integrity = true;
        } else if (argument == "--with-geodetic-metadata") {
            with_geodetic_metadata = true;
        } else if (argument == "--with-quality") {
            with_quality = true;
        } else if (argument == "--with-sensor-observations") {
            with_sensor_observations = true;
        } else if (argument == "--compress-rle") {
            compress_rle = true;
        } else if (argument == "--compress-zstd") {
            compress_zstd = true;
        } else if (argument == "--with-lod") {
            with_lod = true;
        } else if (output_path == nullptr) {
            output_path = argv[i];
        } else {
            output_path = nullptr;
            break;
        }
    }

    if (output_path == nullptr) {
        print_usage();
        return 2;
    }
    if ((compress_rle || compress_zstd || with_lod) && !with_point_tile) {
        std::cerr << "opx-create-sample: --compress-rle, --compress-zstd, "
                     "and --with-lod require --with-point-tile\n";
        return 2;
    }
    if (with_sensor_observations && !with_point_tile) {
        std::cerr << "opx-create-sample: --with-sensor-observations "
                     "requires --with-point-tile\n";
        return 2;
    }
    if (compress_zstd && !opx::zstd_support_built()) {
        std::cerr << "opx-create-sample: --compress-zstd requires an OPX "
                     "build configured with OPX_ENABLE_ZSTD=ON\n";
        return 2;
    }

    try {
        opx::MetadataBlock metadata;
        metadata.set_string("format.name", "OPX");
        metadata.set_string("generator.name", "opx-create-sample");
        metadata.set_string("project.name", "sample");
        opx::CrsBlock crs;
        crs.epsg_code = 32633;
        crs.coordinate_model.crs_origin = opx::IntVector3{500000, 0, 0};
        crs.coordinate_model.scale_x = opx::RationalScale{1, 1000000};
        crs.coordinate_model.scale_y = opx::RationalScale{1, 1000000};
        crs.coordinate_model.scale_z = opx::RationalScale{1, 1000000};
        crs.coordinate_model.unit_name = "metre";

        opx::PointTile point_tile;
        if (with_point_tile) {
            point_tile = make_sample_point_tile(compress_rle, compress_zstd);
        }

        const std::uint32_t descriptor_count =
            2U + (with_point_tile ? 2U : 0U) + (with_image ? 1U : 0U) +
            (with_vector ? 1U : 0U) + (with_survey ? 1U : 0U) +
            (with_grid ? 1U : 0U) + (with_transform ? 1U : 0U) +
            (with_geodetic_metadata ? 1U : 0U) +
            (with_quality ? 1U : 0U) +
            (with_sensor_observations ? 1U : 0U) +
            (with_lod ? 1U : 0U) + (with_integrity ? 1U : 0U);
        const std::uint64_t root_directory_offset =
            opx::kSuperblockSerializedSize;
        std::uint64_t next_payload_offset =
            root_directory_offset +
            opx::root_directory_serialized_size(descriptor_count);

        const std::uint64_t crs_payload_offset = next_payload_offset;
        const std::uint64_t crs_payload_size =
            opx::crs_block_serialized_size(crs);
        next_payload_offset =
            align_up_to_8(crs_payload_offset + crs_payload_size);

        const std::uint64_t spatial_index_payload_offset =
            with_point_tile ? next_payload_offset : 0U;
        const std::uint64_t spatial_index_payload_size =
            with_point_tile ? opx::spatial_index_serialized_size(1) : 0U;
        if (with_point_tile) {
            next_payload_offset = align_up_to_8(
                spatial_index_payload_offset + spatial_index_payload_size);
        }

        const std::uint64_t metadata_payload_size =
            opx::metadata_block_serialized_size(metadata);
        const std::uint64_t metadata_payload_offset = next_payload_offset;
        next_payload_offset =
            align_up_to_8(metadata_payload_offset + metadata_payload_size);

        const std::uint64_t point_tile_payload_size =
            with_point_tile ? opx::point_tile_serialized_size(point_tile) : 0U;
        const std::uint64_t point_tile_payload_offset = with_point_tile
            ? next_payload_offset
            : 0U;
        if (with_point_tile) {
            next_payload_offset = align_up_to_8(
                point_tile_payload_offset + point_tile_payload_size);
        }

        opx::BlockDescriptor point_tile_descriptor{};
        if (with_point_tile) {
            point_tile_descriptor =
                opx::make_block_descriptor(opx::BlockType::PointTile,
                                           point_tile_payload_offset,
                                           point_tile_payload_size);
            for (std::size_t i = 0;
                 i < sizeof(point_tile_descriptor.uuid);
                 ++i) {
                point_tile_descriptor.uuid[i] =
                    static_cast<std::uint8_t>(0xB0U + i);
            }
        }

        opx::LodSummaryBlock lod_summary;
        opx::BlockDescriptor lod_descriptor{};
        const std::uint64_t lod_payload_offset = with_lod
            ? next_payload_offset
            : 0U;
        std::uint64_t lod_payload_size = 0;
        if (with_lod) {
            lod_summary = make_sample_lod_summary(point_tile_descriptor,
                                                  point_tile);
            lod_payload_size =
                opx::lod_summary_block_serialized_size(lod_summary);
            next_payload_offset =
                align_up_to_8(lod_payload_offset + lod_payload_size);
            lod_descriptor =
                opx::make_block_descriptor(opx::BlockType::LodSummary,
                                           lod_payload_offset,
                                           lod_payload_size);
            for (std::size_t i = 0; i < sizeof(lod_descriptor.uuid); ++i) {
                lod_descriptor.uuid[i] =
                    static_cast<std::uint8_t>(0xB8U + i);
            }
        }

        opx::ImageBlock image;
        opx::BlockDescriptor image_descriptor{};
        const std::uint64_t image_payload_offset = with_image
            ? next_payload_offset
            : 0U;
        std::uint64_t image_payload_size = 0;
        if (with_image) {
            image = make_sample_image(
                with_point_tile ? &point_tile_descriptor : nullptr);
            image_payload_size = opx::image_block_serialized_size(image);
            next_payload_offset =
                align_up_to_8(image_payload_offset + image_payload_size);
            image_descriptor = opx::make_block_descriptor(
                opx::BlockType::Image,
                image_payload_offset,
                image_payload_size);
            for (std::size_t i = 0; i < sizeof(image_descriptor.uuid); ++i) {
                image_descriptor.uuid[i] =
                    static_cast<std::uint8_t>(0xC0U + i);
            }
        }

        opx::VectorLayerBlock vector_layer;
        const std::uint64_t vector_payload_offset = with_vector
            ? next_payload_offset
            : 0U;
        std::uint64_t vector_payload_size = 0;
        if (with_vector) {
            vector_layer = make_sample_vector_layer(
                with_point_tile ? &point_tile_descriptor : nullptr,
                with_image ? &image_descriptor : nullptr);
            vector_payload_size =
                opx::vector_layer_block_serialized_size(vector_layer);
            next_payload_offset =
                align_up_to_8(vector_payload_offset + vector_payload_size);
        }

        opx::SurveyBlock survey;
        const std::uint64_t survey_payload_offset = with_survey
            ? next_payload_offset
            : 0U;
        std::uint64_t survey_payload_size = 0;
        if (with_survey) {
            survey = make_sample_survey_block();
            survey_payload_size = opx::survey_block_serialized_size(survey);
            next_payload_offset =
                align_up_to_8(survey_payload_offset + survey_payload_size);
        }

        opx::GridBlock grid_block;
        const std::uint64_t grid_payload_offset = with_grid
            ? next_payload_offset
            : 0U;
        std::uint64_t grid_payload_size = 0;
        if (with_grid) {
            grid_block = make_sample_grid_block();
            grid_payload_size = opx::grid_block_serialized_size(grid_block);
            next_payload_offset =
                align_up_to_8(grid_payload_offset + grid_payload_size);
        }

        opx::TransformBlock transform_block;
        const std::uint64_t transform_payload_offset = with_transform
            ? next_payload_offset
            : 0U;
        std::uint64_t transform_payload_size = 0;
        if (with_transform) {
            transform_block = make_sample_transform_block();
            transform_payload_size =
                opx::transform_block_serialized_size(transform_block);
            next_payload_offset =
                align_up_to_8(transform_payload_offset +
                              transform_payload_size);
        }

        opx::GeodeticMetadataBlock geodetic_metadata;
        const std::uint64_t geodetic_payload_offset =
            with_geodetic_metadata ? next_payload_offset : 0U;
        std::uint64_t geodetic_payload_size = 0;
        if (with_geodetic_metadata) {
            geodetic_metadata = make_sample_geodetic_metadata_block();
            geodetic_payload_size =
                opx::geodetic_metadata_block_serialized_size(
                    geodetic_metadata);
            next_payload_offset =
                align_up_to_8(geodetic_payload_offset +
                              geodetic_payload_size);
        }

        opx::QualityBlock quality_block;
        const std::uint64_t quality_payload_offset =
            with_quality ? next_payload_offset : 0U;
        std::uint64_t quality_payload_size = 0;
        if (with_quality) {
            quality_block = make_sample_quality_block(
                with_point_tile ? &point_tile_descriptor : nullptr);
            quality_payload_size =
                opx::quality_block_serialized_size(quality_block);
            next_payload_offset =
                align_up_to_8(quality_payload_offset +
                              quality_payload_size);
        }

        opx::SensorObservationBlock sensor_observation;
        const std::uint64_t sensor_payload_offset =
            with_sensor_observations ? next_payload_offset : 0U;
        std::uint64_t sensor_payload_size = 0;
        if (with_sensor_observations) {
            sensor_observation = make_sample_sensor_observation_block(
                with_point_tile ? &point_tile_descriptor : nullptr);
            sensor_payload_size =
                opx::sensor_observation_block_serialized_size(
                    sensor_observation);
            next_payload_offset =
                align_up_to_8(sensor_payload_offset + sensor_payload_size);
        }

        const std::uint64_t integrity_payload_offset = with_integrity
            ? next_payload_offset
            : 0U;
        std::uint64_t integrity_payload_size = 0;
        if (with_integrity) {
            const std::uint64_t integrity_entry_count =
                static_cast<std::uint64_t>(descriptor_count - 1U);
            integrity_payload_size =
                opx::kIntegrityBlockHeaderSize +
                integrity_entry_count * opx::kIntegrityEntrySerializedSize;
            next_payload_offset =
                align_up_to_8(integrity_payload_offset +
                              integrity_payload_size);
        }

        const std::uint64_t file_size = next_payload_offset;

        opx::OpxSuperblock superblock = opx::make_default_superblock(file_size);
        superblock.root_directory_offset = root_directory_offset;
        if (with_point_tile) {
            superblock.spatial_index_offset = spatial_index_payload_offset;
        }
        superblock.metadata_offset = metadata_payload_offset;
        superblock.feature_flags = opx::kFeatureRequiresMetadataBlock |
                                   opx::kFeatureRequiresCrsBlock;
        if (with_point_tile) {
            superblock.feature_flags |=
                opx::kFeatureRequiresSpatialIndexBlock;
        }
        for (std::size_t i = 0; i < sizeof(superblock.uuid); ++i) {
            superblock.uuid[i] = static_cast<std::uint8_t>(i);
        }

        opx::RootDirectory directory;
        opx::BlockDescriptor crs_descriptor = opx::make_block_descriptor(
            opx::BlockType::Crs,
            crs_payload_offset,
            crs_payload_size,
            opx::kBlockFlagRequired);
        for (std::size_t i = 0; i < sizeof(crs_descriptor.uuid); ++i) {
            crs_descriptor.uuid[i] = static_cast<std::uint8_t>(0x80U + i);
        }
        directory.descriptors.push_back(crs_descriptor);

        opx::SpatialIndex spatial_index;
        if (with_point_tile) {
            opx::BlockDescriptor spatial_index_descriptor =
                opx::make_block_descriptor(opx::BlockType::SpatialIndex,
                                           spatial_index_payload_offset,
                                           spatial_index_payload_size,
                                           opx::kBlockFlagRequired);
            for (std::size_t i = 0;
                 i < sizeof(spatial_index_descriptor.uuid);
                 ++i) {
                spatial_index_descriptor.uuid[i] =
                    static_cast<std::uint8_t>(0x90U + i);
            }
            directory.descriptors.push_back(spatial_index_descriptor);

            spatial_index =
                make_sample_spatial_index(point_tile, point_tile_descriptor);
        }

        opx::BlockDescriptor metadata_descriptor = opx::make_block_descriptor(
            opx::BlockType::Metadata,
            metadata_payload_offset,
            metadata_payload_size,
            opx::kBlockFlagRequired);
        for (std::size_t i = 0; i < sizeof(metadata_descriptor.uuid); ++i) {
            metadata_descriptor.uuid[i] =
                static_cast<std::uint8_t>(0xA0U + i);
        }
        directory.descriptors.push_back(metadata_descriptor);
        if (with_point_tile) {
            directory.descriptors.push_back(point_tile_descriptor);
        }
        if (with_lod) {
            directory.descriptors.push_back(lod_descriptor);
        }
        if (with_image) {
            directory.descriptors.push_back(image_descriptor);
        }
        if (with_vector) {
            opx::BlockDescriptor vector_descriptor =
                opx::make_block_descriptor(opx::BlockType::VectorLayer,
                                           vector_payload_offset,
                                           vector_payload_size);
            for (std::size_t i = 0; i < sizeof(vector_descriptor.uuid); ++i) {
                vector_descriptor.uuid[i] =
                    static_cast<std::uint8_t>(0xD0U + i);
            }
            directory.descriptors.push_back(vector_descriptor);
        }
        if (with_survey) {
            opx::BlockDescriptor survey_descriptor =
                opx::make_block_descriptor(opx::BlockType::ControlPoints,
                                           survey_payload_offset,
                                           survey_payload_size);
            for (std::size_t i = 0; i < sizeof(survey_descriptor.uuid); ++i) {
                survey_descriptor.uuid[i] =
                    static_cast<std::uint8_t>(0xE0U + i);
            }
            directory.descriptors.push_back(survey_descriptor);
        }
        if (with_grid) {
            opx::BlockDescriptor grid_descriptor =
                opx::make_block_descriptor(opx::BlockType::Grid,
                                           grid_payload_offset,
                                           grid_payload_size);
            for (std::size_t i = 0; i < sizeof(grid_descriptor.uuid); ++i) {
                grid_descriptor.uuid[i] =
                    static_cast<std::uint8_t>(0xF0U + i);
            }
            directory.descriptors.push_back(grid_descriptor);
        }
        opx::BlockDescriptor transform_descriptor{};
        if (with_transform) {
            transform_descriptor =
                opx::make_block_descriptor(opx::BlockType::Transform,
                                           transform_payload_offset,
                                           transform_payload_size);
            for (std::size_t i = 0;
                 i < sizeof(transform_descriptor.uuid);
                 ++i) {
                transform_descriptor.uuid[i] =
                    static_cast<std::uint8_t>(0x70U + i);
            }
            directory.descriptors.push_back(transform_descriptor);
        }
        opx::BlockDescriptor geodetic_descriptor{};
        if (with_geodetic_metadata) {
            geodetic_descriptor = opx::make_block_descriptor(
                opx::BlockType::GeodeticMetadata,
                geodetic_payload_offset,
                geodetic_payload_size);
            for (std::size_t i = 0;
                 i < sizeof(geodetic_descriptor.uuid);
                 ++i) {
                geodetic_descriptor.uuid[i] =
                    static_cast<std::uint8_t>(0x50U + i);
            }
            directory.descriptors.push_back(geodetic_descriptor);
        }
        opx::BlockDescriptor quality_descriptor{};
        if (with_quality) {
            quality_descriptor = opx::make_block_descriptor(
                opx::BlockType::Quality,
                quality_payload_offset,
                quality_payload_size);
            for (std::size_t i = 0;
                 i < sizeof(quality_descriptor.uuid);
                 ++i) {
                quality_descriptor.uuid[i] =
                    static_cast<std::uint8_t>(0x40U + i);
            }
            directory.descriptors.push_back(quality_descriptor);
        }
        opx::BlockDescriptor sensor_descriptor{};
        if (with_sensor_observations) {
            sensor_descriptor = opx::make_block_descriptor(
                opx::BlockType::SensorObservation,
                sensor_payload_offset,
                sensor_payload_size);
            for (std::size_t i = 0;
                 i < sizeof(sensor_descriptor.uuid);
                 ++i) {
                sensor_descriptor.uuid[i] =
                    static_cast<std::uint8_t>(0x30U + i);
            }
            directory.descriptors.push_back(sensor_descriptor);
        }
        opx::BlockDescriptor integrity_descriptor{};
        if (with_integrity) {
            integrity_descriptor =
                opx::make_block_descriptor(opx::BlockType::Integrity,
                                           integrity_payload_offset,
                                           integrity_payload_size);
            for (std::size_t i = 0;
                 i < sizeof(integrity_descriptor.uuid);
                 ++i) {
                integrity_descriptor.uuid[i] =
                    static_cast<std::uint8_t>(0x60U + i);
            }
            directory.descriptors.push_back(integrity_descriptor);
        }

        opx::IntegrityBlock integrity_block;
        if (with_integrity) {
            std::map<std::array<std::uint8_t, 16>,
                     std::vector<std::uint8_t>>
                payloads_by_uuid;
            payloads_by_uuid.emplace(
                descriptor_uuid(crs_descriptor),
                serialize_to_bytes([&](std::ostream& out) {
                    opx::write_crs_block(out, crs);
                }));
            if (with_point_tile) {
                payloads_by_uuid.emplace(
                    descriptor_uuid(directory.descriptors[1]),
                    serialize_to_bytes([&](std::ostream& out) {
                        opx::write_spatial_index(out, spatial_index);
                    }));
            }
            payloads_by_uuid.emplace(
                descriptor_uuid(metadata_descriptor),
                serialize_to_bytes([&](std::ostream& out) {
                    opx::write_metadata_block(out, metadata);
                }));
            if (with_point_tile) {
                payloads_by_uuid.emplace(
                    descriptor_uuid(point_tile_descriptor),
                    serialize_to_bytes([&](std::ostream& out) {
                        opx::write_point_tile(out, point_tile);
                    }));
            }
            if (with_lod) {
                payloads_by_uuid.emplace(
                    descriptor_uuid(lod_descriptor),
                    serialize_to_bytes([&](std::ostream& out) {
                        opx::write_lod_summary_block(out, lod_summary);
                    }));
            }
            if (with_image) {
                payloads_by_uuid.emplace(
                    descriptor_uuid(image_descriptor),
                    serialize_to_bytes([&](std::ostream& out) {
                        opx::write_image_block(out, image);
                    }));
            }
            if (with_vector) {
                const auto vector_it = std::find_if(
                    directory.descriptors.begin(),
                    directory.descriptors.end(),
                    [](const opx::BlockDescriptor& descriptor) {
                        return descriptor.block_type ==
                               opx::block_type_value(
                                   opx::BlockType::VectorLayer);
                    });
                payloads_by_uuid.emplace(
                    descriptor_uuid(*vector_it),
                    serialize_to_bytes([&](std::ostream& out) {
                        opx::write_vector_layer_block(out, vector_layer);
                    }));
            }
            if (with_survey) {
                const auto survey_it = std::find_if(
                    directory.descriptors.begin(),
                    directory.descriptors.end(),
                    [](const opx::BlockDescriptor& descriptor) {
                        return descriptor.block_type ==
                               opx::block_type_value(
                                   opx::BlockType::ControlPoints);
                    });
                payloads_by_uuid.emplace(
                    descriptor_uuid(*survey_it),
                    serialize_to_bytes([&](std::ostream& out) {
                        opx::write_survey_block(out, survey);
                    }));
            }
            if (with_grid) {
                const auto grid_it = std::find_if(
                    directory.descriptors.begin(),
                    directory.descriptors.end(),
                    [](const opx::BlockDescriptor& descriptor) {
                        return descriptor.block_type ==
                               opx::block_type_value(opx::BlockType::Grid);
                    });
                payloads_by_uuid.emplace(
                    descriptor_uuid(*grid_it),
                    serialize_to_bytes([&](std::ostream& out) {
                        opx::write_grid_block(out, grid_block);
                    }));
            }
            if (with_transform) {
                payloads_by_uuid.emplace(
                    descriptor_uuid(transform_descriptor),
                    serialize_to_bytes([&](std::ostream& out) {
                        opx::write_transform_block(out, transform_block);
                    }));
            }
            if (with_geodetic_metadata) {
                payloads_by_uuid.emplace(
                    descriptor_uuid(geodetic_descriptor),
                    serialize_to_bytes([&](std::ostream& out) {
                        opx::write_geodetic_metadata_block(
                            out, geodetic_metadata);
                    }));
            }
            if (with_quality) {
                payloads_by_uuid.emplace(
                    descriptor_uuid(quality_descriptor),
                    serialize_to_bytes([&](std::ostream& out) {
                        opx::write_quality_block(out, quality_block);
                    }));
            }
            if (with_sensor_observations) {
                payloads_by_uuid.emplace(
                    descriptor_uuid(sensor_descriptor),
                    serialize_to_bytes([&](std::ostream& out) {
                        opx::write_sensor_observation_block(
                            out, sensor_observation);
                    }));
            }
            integrity_block =
                opx::make_integrity_block(directory, payloads_by_uuid);
        }

        const std::filesystem::path path(output_path);
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        if (!output) {
            throw opx::io::BinaryIoError("Failed to open sample for writing.");
        }

        opx::write_superblock(output, superblock);
        opx::write_root_directory(output, directory);
        opx::write_crs_block(output, crs);
        std::uint64_t current_offset = crs_payload_offset + crs_payload_size;
        if (with_point_tile) {
            write_zero_padding_to(output,
                                  current_offset,
                                  spatial_index_payload_offset);
            opx::write_spatial_index(output, spatial_index);
            current_offset =
                spatial_index_payload_offset + spatial_index_payload_size;
            write_zero_padding_to(output,
                                  current_offset,
                                  metadata_payload_offset);
            current_offset = metadata_payload_offset;
        } else {
            write_zero_padding_to(output, current_offset,
                                  metadata_payload_offset);
            current_offset = metadata_payload_offset;
        }
        opx::write_metadata_block(output, metadata);
        current_offset += metadata_payload_size;
        if (with_point_tile) {
            write_zero_padding_to(output, current_offset,
                                  point_tile_payload_offset);
            opx::write_point_tile(output, point_tile);
            current_offset = point_tile_payload_offset + point_tile_payload_size;
        }
        if (with_lod) {
            write_zero_padding_to(output, current_offset, lod_payload_offset);
            opx::write_lod_summary_block(output, lod_summary);
            current_offset = lod_payload_offset + lod_payload_size;
        }
        if (with_image) {
            write_zero_padding_to(output, current_offset, image_payload_offset);
            opx::write_image_block(output, image);
            current_offset = image_payload_offset + image_payload_size;
        }
        if (with_vector) {
            write_zero_padding_to(output,
                                  current_offset,
                                  vector_payload_offset);
            opx::write_vector_layer_block(output, vector_layer);
            current_offset = vector_payload_offset + vector_payload_size;
        }
        if (with_survey) {
            write_zero_padding_to(output,
                                  current_offset,
                                  survey_payload_offset);
            opx::write_survey_block(output, survey);
            current_offset = survey_payload_offset + survey_payload_size;
        }
        if (with_grid) {
            write_zero_padding_to(output, current_offset, grid_payload_offset);
            opx::write_grid_block(output, grid_block);
            current_offset = grid_payload_offset + grid_payload_size;
        }
        if (with_transform) {
            write_zero_padding_to(output,
                                  current_offset,
                                  transform_payload_offset);
            opx::write_transform_block(output, transform_block);
            current_offset =
                transform_payload_offset + transform_payload_size;
        }
        if (with_geodetic_metadata) {
            write_zero_padding_to(output,
                                  current_offset,
                                  geodetic_payload_offset);
            opx::write_geodetic_metadata_block(output, geodetic_metadata);
            current_offset = geodetic_payload_offset + geodetic_payload_size;
        }
        if (with_quality) {
            write_zero_padding_to(output,
                                  current_offset,
                                  quality_payload_offset);
            opx::write_quality_block(output, quality_block);
            current_offset = quality_payload_offset + quality_payload_size;
        }
        if (with_sensor_observations) {
            write_zero_padding_to(output,
                                  current_offset,
                                  sensor_payload_offset);
            opx::write_sensor_observation_block(output, sensor_observation);
            current_offset = sensor_payload_offset + sensor_payload_size;
        }
        if (with_integrity) {
            write_zero_padding_to(output,
                                  current_offset,
                                  integrity_payload_offset);
            opx::write_integrity_block(output, integrity_block);
            current_offset =
                integrity_payload_offset + integrity_payload_size;
        }
        write_zero_padding_to(output, current_offset, file_size);
        std::cout << "Created sample OPX file: " << path.string() << '\n';
    } catch (const std::exception& error) {
        std::cerr << "opx-create-sample: " << error.what() << '\n';
        return 1;
    }

    return 0;
}
