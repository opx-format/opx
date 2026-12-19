#include <opx/web_api.hpp>

#include <opx/attribute_schema.hpp>
#include <opx/block_directory.hpp>
#include <opx/grid.hpp>
#include <opx/image.hpp>
#include <opx/metadata.hpp>
#include <opx/point_tile.hpp>
#include <opx/spatial_index.hpp>
#include <opx/survey.hpp>
#include <opx/vector_layer.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <ios>
#include <map>
#include <optional>
#include <ostream>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace opx {

namespace {

class JsonWriter {
public:
    explicit JsonWriter(WebApiOptions options)
        : options_(options) {}

    void begin_object() {
        output_ << '{';
        counts_.push_back(0);
        ++indent_;
    }

    void end_object() {
        const std::size_t count = counts_.back();
        counts_.pop_back();
        --indent_;
        if (count != 0) {
            newline();
        }
        output_ << '}';
    }

    void begin_array() {
        output_ << '[';
        counts_.push_back(0);
        ++indent_;
    }

    void end_array() {
        const std::size_t count = counts_.back();
        counts_.pop_back();
        --indent_;
        if (count != 0) {
            newline();
        }
        output_ << ']';
    }

    void member(std::string_view key) {
        separator();
        write_quoted(key);
        output_ << (options_.pretty_print ? ": " : ":");
    }

    void element() {
        separator();
    }

    void string(std::string_view value) {
        write_quoted(value);
    }

    template <typename T>
    void integer(T value) {
        output_ << value;
    }

    void floating(double value) {
        if (!std::isfinite(value)) {
            null();
            return;
        }
        output_ << std::setprecision(17) << value;
    }

    void boolean(bool value) {
        output_ << (value ? "true" : "false");
    }

    void null() {
        output_ << "null";
    }

    [[nodiscard]] std::string str() const {
        return output_.str();
    }

private:
    void newline() {
        if (!options_.pretty_print) {
            return;
        }
        output_ << '\n';
        for (int i = 0; i < indent_; ++i) {
            output_ << "  ";
        }
    }

    void separator() {
        if (counts_.empty()) {
            return;
        }
        std::size_t& count = counts_.back();
        if (count != 0) {
            output_ << ',';
        }
        ++count;
        newline();
    }

    void write_quoted(std::string_view value) {
        output_ << '"' << json_escape(value) << '"';
    }

    WebApiOptions options_;
    std::ostringstream output_;
    std::vector<std::size_t> counts_;
    int indent_ = 0;
};

std::array<std::uint8_t, 16> uuid_to_array(const std::uint8_t uuid[16]) {
    std::array<std::uint8_t, 16> result{};
    std::copy(uuid, uuid + result.size(), result.begin());
    return result;
}

std::string uuid_to_string(const std::uint8_t uuid[16]) {
    std::ostringstream output;
    output << std::hex << std::setfill('0');
    for (int i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) {
            output << '-';
        }
        output << std::setw(2) << static_cast<unsigned int>(uuid[i]);
    }
    return output.str();
}

void write_int_vector(JsonWriter& json, const IntVector3& value) {
    json.begin_array();
    json.element();
    json.integer(value.x);
    json.element();
    json.integer(value.y);
    json.element();
    json.integer(value.z);
    json.end_array();
}

void write_rational(JsonWriter& json, const RationalScale& scale) {
    json.begin_object();
    json.member("numerator");
    json.integer(scale.numerator);
    json.member("denominator");
    json.integer(scale.denominator);
    json.end_object();
}

void write_bbox(JsonWriter& json,
                const IntVector3& bbox_min,
                const IntVector3& bbox_max) {
    json.begin_object();
    json.member("min");
    write_int_vector(json, bbox_min);
    json.member("max");
    write_int_vector(json, bbox_max);
    json.end_object();
}

void write_metadata_value(JsonWriter& json, const MetadataValue& value) {
    switch (value.type) {
    case MetadataValueType::Null:
        json.null();
        break;
    case MetadataValueType::String:
        json.string(value.string_value);
        break;
    case MetadataValueType::Int64:
        json.integer(value.int64_value);
        break;
    case MetadataValueType::UInt64:
        json.integer(value.uint64_value);
        break;
    case MetadataValueType::Float64:
        json.floating(value.float64_value);
        break;
    case MetadataValueType::Bool:
        json.boolean(value.bool_value);
        break;
    }
}

std::vector<const MetadataEntry*> sorted_metadata_entries(
    const std::vector<MetadataEntry>& entries) {
    std::vector<const MetadataEntry*> sorted;
    sorted.reserve(entries.size());
    for (const MetadataEntry& entry : entries) {
        sorted.push_back(&entry);
    }
    std::sort(sorted.begin(),
              sorted.end(),
              [](const MetadataEntry* left, const MetadataEntry* right) {
                  return left->key < right->key;
              });
    return sorted;
}

void write_metadata_entry_array(JsonWriter& json,
                                const std::vector<MetadataEntry>& entries) {
    json.begin_array();
    for (const MetadataEntry* entry : sorted_metadata_entries(entries)) {
        json.element();
        json.begin_object();
        json.member("key");
        json.string(entry->key);
        json.member("type");
        json.string(metadata_value_type_name(entry->value.type));
        json.member("value");
        write_metadata_value(json, entry->value);
        json.end_object();
    }
    json.end_array();
}

std::vector<BlockDescriptor> descriptors_for_type(const Dataset& dataset,
                                                  BlockType type) {
    std::vector<BlockDescriptor> descriptors;
    for (const BlockDescriptor& descriptor :
         dataset.root_directory().descriptors) {
        if (descriptor.block_type == block_type_value(type)) {
            descriptors.push_back(descriptor);
        }
    }
    return descriptors;
}

void write_descriptor_summary(JsonWriter& json,
                              const BlockDescriptor& descriptor,
                              const WebApiOptions& options) {
    if (options.include_uuids) {
        json.member("uuid");
        json.string(uuid_to_string(descriptor.uuid));
    }
    if (options.include_block_offsets) {
        json.member("payload_offset");
        json.integer(descriptor.payload_offset);
        json.member("payload_size");
        json.integer(descriptor.payload_size);
    }
}

void write_attribute_descriptor(JsonWriter& json,
                                const AttributeDescriptor& attribute) {
    json.begin_object();
    json.member("name");
    json.string(attribute.name);
    json.member("type");
    json.string(attribute_type_name(attribute.type));
    json.member("component_count");
    json.integer(attribute.component_count);
    json.member("unit");
    json.string(attribute.unit);
    json.member("scale");
    write_rational(json, attribute.scale);
    json.member("offset");
    json.integer(attribute.offset);
    json.member("no_data_present");
    json.boolean(attribute.no_data_present);
    json.end_object();
}

void write_schema(JsonWriter& json, const AttributeSchema& schema) {
    json.begin_object();
    json.member("schema_id");
    json.integer(schema.schema_id);
    json.member("version");
    json.begin_object();
    json.member("major");
    json.integer(schema.version_major);
    json.member("minor");
    json.integer(schema.version_minor);
    json.end_object();
    json.member("attributes");
    json.begin_array();
    for (const AttributeDescriptor& attribute : schema.attributes) {
        json.element();
        write_attribute_descriptor(json, attribute);
    }
    json.end_array();
    json.end_object();
}

} // namespace

std::string json_escape(std::string_view text) {
    std::ostringstream output;
    output << std::hex << std::setfill('0');
    for (const unsigned char ch : text) {
        switch (ch) {
        case '"':
            output << "\\\"";
            break;
        case '\\':
            output << "\\\\";
            break;
        case '\b':
            output << "\\b";
            break;
        case '\f':
            output << "\\f";
            break;
        case '\n':
            output << "\\n";
            break;
        case '\r':
            output << "\\r";
            break;
        case '\t':
            output << "\\t";
            break;
        default:
            if (ch < 0x20U) {
                output << "\\u" << std::setw(4)
                       << static_cast<unsigned int>(ch);
            } else {
                output << static_cast<char>(ch);
            }
            break;
        }
    }
    return output.str();
}

std::string build_dataset_info_json(const Dataset& dataset,
                                    const WebApiOptions& options) {
    JsonWriter json(options);
    const OpxSuperblock& superblock = dataset.superblock();

    json.begin_object();
    json.member("version");
    json.begin_object();
    json.member("major");
    json.integer(superblock.major_version);
    json.member("minor");
    json.integer(superblock.minor_version);
    json.end_object();
    json.member("file_size");
    json.integer(superblock.file_size);
    json.member("block_count");
    json.integer(dataset.root_directory().descriptors.size());
    json.member("point_tile_count");
    json.integer(dataset.point_tile_blocks().size());
    json.member("crs");
    if (dataset.crs()) {
        const CrsBlock& crs = *dataset.crs();
        json.begin_object();
        json.member("present");
        json.boolean(true);
        json.member("epsg_code");
        json.integer(crs.epsg_code);
        json.member("unit_name");
        json.string(crs.coordinate_model.unit_name);
        json.member("local_engineering_crs_name");
        json.string(crs.local_engineering_crs_name);
        json.member("coordinate_epoch_present");
        json.boolean(crs.coordinate_epoch_present);
        if (crs.coordinate_epoch_present) {
            json.member("coordinate_epoch");
            json.floating(crs.coordinate_epoch);
        }
        json.end_object();
    } else {
        json.begin_object();
        json.member("present");
        json.boolean(false);
        json.end_object();
    }
    json.member("spatial_index");
    json.begin_object();
    json.member("present");
    json.boolean(dataset.spatial_index().has_value());
    json.member("node_count");
    json.integer(dataset.spatial_index()
                     ? dataset.spatial_index()->nodes.size()
                     : std::size_t{0});
    if (dataset.spatial_index()) {
        json.member("root_bbox");
        write_bbox(json,
                   dataset.spatial_index()->root_bbox_min,
                   dataset.spatial_index()->root_bbox_max);
    }
    json.end_object();
    json.member("metadata_keys");
    json.begin_array();
    if (dataset.metadata()) {
        std::vector<std::string> keys;
        keys.reserve(dataset.metadata()->entries.size());
        for (const MetadataEntry& entry : dataset.metadata()->entries) {
            keys.push_back(entry.key);
        }
        std::sort(keys.begin(), keys.end());
        for (const std::string& key : keys) {
            json.element();
            json.string(key);
        }
    }
    json.end_array();
    json.end_object();
    return json.str();
}

std::string build_tiles_json(const Dataset& dataset,
                             std::optional<Box3i> bounds,
                             const WebApiOptions& options) {
    JsonWriter json(options);
    std::vector<SpatialNodeDescriptor> nodes;
    if (bounds) {
        nodes = dataset.query_tiles(*bounds);
    } else if (dataset.spatial_index()) {
        nodes = dataset.spatial_index()->nodes;
    } else {
        throw DatasetError("Dataset has no SpatialIndex.");
    }

    json.begin_object();
    json.member("tile_count");
    json.integer(nodes.size());
    json.member("tiles");
    json.begin_array();
    for (const SpatialNodeDescriptor& node : nodes) {
        json.element();
        json.begin_object();
        json.member("node_id");
        json.integer(node.node_id);
        json.member("lod_level");
        json.integer(node.lod_level);
        json.member("bbox");
        write_bbox(json, node.bbox_min, node.bbox_max);
        json.member("point_count");
        json.integer(node.point_count);
        if (options.include_uuids) {
            json.member("point_tile_uuid");
            json.string(uuid_to_string(node.point_tile_block_uuid));
        }
        if (options.include_block_offsets) {
            json.member("payload_offset");
            json.integer(node.point_tile_payload_offset);
            json.member("payload_size");
            json.integer(node.point_tile_payload_size);
        }
        json.end_object();
    }
    json.end_array();
    json.end_object();
    return json.str();
}

std::string build_attributes_schema_json(const Dataset& dataset,
                                         const WebApiOptions& options) {
    JsonWriter json(options);
    std::set<std::uint32_t> emitted_schema_ids;

    json.begin_object();
    json.member("schema_count");
    const std::size_t schema_count_position = 0;
    (void)schema_count_position;

    std::vector<PointTile> tiles;
    for (const BlockDescriptor& descriptor : dataset.point_tile_blocks()) {
        const PointTile tile =
            dataset.read_point_tile_by_uuid(uuid_to_array(descriptor.uuid));
        if (emitted_schema_ids.insert(tile.schema.schema_id).second) {
            tiles.push_back(tile);
        }
    }

    json.integer(tiles.size());
    json.member("schemas");
    json.begin_array();
    for (const PointTile& tile : tiles) {
        json.element();
        write_schema(json, tile.schema);
    }
    json.end_array();
    json.end_object();
    return json.str();
}

std::string build_images_json(const Dataset& dataset,
                              const WebApiOptions& options) {
    JsonWriter json(options);
    const std::vector<ImageBlock> images = dataset.images();
    const std::vector<BlockDescriptor> descriptors =
        descriptors_for_type(dataset, BlockType::Image);

    json.begin_object();
    json.member("image_count");
    json.integer(images.size());
    json.member("images");
    json.begin_array();
    for (std::size_t i = 0; i < images.size(); ++i) {
        const ImageBlock& image = images[i];
        json.element();
        json.begin_object();
        json.member("index");
        json.integer(i);
        if (i < descriptors.size()) {
            write_descriptor_summary(json, descriptors[i], options);
        }
        json.member("type");
        json.string(image_type_name(image.image_type));
        json.member("encoding");
        json.string(image_encoding_name(image.encoding));
        json.member("width");
        json.integer(image.width);
        json.member("height");
        json.integer(image.height);
        json.member("pose_present");
        json.boolean(image.pose.has_value());
        json.member("intrinsics_present");
        json.boolean(image.intrinsics.has_value());
        json.member("georef_present");
        json.boolean(image.georeferencing.has_value());
        json.member("linked_tile_count");
        json.integer(image.linked_point_tile_uuids.size());
        json.member("encoded_byte_count");
        json.integer(image.encoded_image.size());
        json.end_object();
    }
    json.end_array();
    json.end_object();
    return json.str();
}

std::string build_vectors_json(const Dataset& dataset,
                               const WebApiOptions& options) {
    JsonWriter json(options);
    const std::vector<VectorLayerBlock> layers = dataset.vector_layers();
    const std::vector<BlockDescriptor> descriptors =
        descriptors_for_type(dataset, BlockType::VectorLayer);

    json.begin_object();
    json.member("vector_layer_count");
    json.integer(layers.size());
    json.member("layers");
    json.begin_array();
    for (std::size_t i = 0; i < layers.size(); ++i) {
        const VectorLayerBlock& layer = layers[i];
        json.element();
        json.begin_object();
        json.member("index");
        json.integer(i);
        if (i < descriptors.size()) {
            write_descriptor_summary(json, descriptors[i], options);
        }
        json.member("layer_name");
        json.string(layer.layer_name);
        json.member("geometry_type");
        json.string(vector_geometry_type_name(layer.geometry_type));
        json.member("feature_count");
        json.integer(layer.features.size());
        json.member("crs_override_present");
        json.boolean(layer.crs_override.has_value());
        json.member("metadata_entry_count");
        json.integer(layer.layer_metadata.entries.size());
        json.end_object();
    }
    json.end_array();
    json.end_object();
    return json.str();
}

std::string build_control_points_json(const Dataset& dataset,
                                      const WebApiOptions& options) {
    JsonWriter json(options);
    const std::vector<SurveyBlock> survey_blocks = dataset.survey_blocks();
    const std::vector<BlockDescriptor> descriptors =
        descriptors_for_type(dataset, BlockType::ControlPoints);

    std::size_t control_point_count = 0;
    for (const SurveyBlock& survey : survey_blocks) {
        control_point_count += survey.network.control_points.size();
    }

    json.begin_object();
    json.member("survey_block_count");
    json.integer(survey_blocks.size());
    json.member("control_point_count");
    json.integer(control_point_count);
    json.member("survey_blocks");
    json.begin_array();
    for (std::size_t i = 0; i < survey_blocks.size(); ++i) {
        const SurveyBlock& survey = survey_blocks[i];
        json.element();
        json.begin_object();
        json.member("index");
        json.integer(i);
        if (i < descriptors.size()) {
            write_descriptor_summary(json, descriptors[i], options);
        }
        json.member("control_point_count");
        json.integer(survey.network.control_points.size());
        json.member("scan_setup_count");
        json.integer(survey.network.scan_setups.size());
        json.member("observation_count");
        json.integer(survey.network.observations.size());
        json.end_object();
    }
    json.end_array();
    json.member("control_points");
    json.begin_array();
    for (std::size_t survey_index = 0;
         survey_index < survey_blocks.size();
         ++survey_index) {
        const SurveyBlock& survey = survey_blocks[survey_index];
        for (const ControlPoint& point : survey.network.control_points) {
            json.element();
            json.begin_object();
            json.member("survey_index");
            json.integer(survey_index);
            json.member("id");
            json.integer(point.id);
            json.member("name");
            json.string(point.name);
            json.member("point_type");
            json.string(control_point_type_name(point.point_type));
            json.member("position");
            write_int_vector(json, point.position);
            json.member("accuracy");
            json.begin_array();
            json.element();
            json.floating(point.accuracy_x);
            json.element();
            json.floating(point.accuracy_y);
            json.element();
            json.floating(point.accuracy_z);
            json.end_array();
            json.end_object();
        }
    }
    json.end_array();
    json.end_object();
    return json.str();
}

std::string build_grids_json(const Dataset& dataset,
                             const WebApiOptions& options) {
    JsonWriter json(options);
    const std::vector<GridBlock> grid_blocks = dataset.grid_blocks();
    const std::vector<BlockDescriptor> descriptors =
        descriptors_for_type(dataset, BlockType::Grid);

    std::size_t grid_count = 0;
    std::size_t transformation_count = 0;
    for (const GridBlock& block : grid_blocks) {
        grid_count += block.grids.size();
        transformation_count += block.transformations.size();
    }

    json.begin_object();
    json.member("grid_block_count");
    json.integer(grid_blocks.size());
    json.member("grid_count");
    json.integer(grid_count);
    json.member("transformation_count");
    json.integer(transformation_count);
    json.member("grid_blocks");
    json.begin_array();
    for (std::size_t i = 0; i < grid_blocks.size(); ++i) {
        const GridBlock& block = grid_blocks[i];
        json.element();
        json.begin_object();
        json.member("index");
        json.integer(i);
        if (i < descriptors.size()) {
            write_descriptor_summary(json, descriptors[i], options);
        }
        json.member("grid_count");
        json.integer(block.grids.size());
        json.member("transformation_count");
        json.integer(block.transformations.size());
        json.end_object();
    }
    json.end_array();
    json.member("grids");
    json.begin_array();
    for (std::size_t block_index = 0;
         block_index < grid_blocks.size();
         ++block_index) {
        const GridBlock& block = grid_blocks[block_index];
        for (const GridDefinition& grid : block.grids) {
            json.element();
            json.begin_object();
            json.member("block_index");
            json.integer(block_index);
            json.member("grid_id");
            json.integer(grid.grid_id);
            json.member("name");
            json.string(grid.name);
            json.member("type");
            json.string(grid_type_name(grid.grid_type));
            json.member("width");
            json.integer(grid.width);
            json.member("height");
            json.integer(grid.height);
            json.member("component_count");
            json.integer(grid.component_count);
            json.member("unit_name");
            json.string(grid.unit_name);
            json.member("metadata_entry_count");
            json.integer(grid.metadata.size());
            json.end_object();
        }
    }
    json.end_array();
    json.member("transformations");
    json.begin_array();
    for (std::size_t block_index = 0;
         block_index < grid_blocks.size();
         ++block_index) {
        const GridBlock& block = grid_blocks[block_index];
        for (const TransformationDefinition& transformation :
             block.transformations) {
            json.element();
            json.begin_object();
            json.member("block_index");
            json.integer(block_index);
            json.member("id");
            json.integer(transformation.id);
            json.member("name");
            json.string(transformation.name);
            json.member("method");
            json.string(transformation.method);
            json.member("grid_ref_count");
            json.integer(transformation.grid_ids.size());
            json.end_object();
        }
    }
    json.end_array();
    json.end_object();
    return json.str();
}

std::string build_metadata_json(const Dataset& dataset,
                                const WebApiOptions& options) {
    JsonWriter json(options);
    json.begin_object();
    json.member("metadata_present");
    json.boolean(dataset.metadata().has_value());
    json.member("entry_count");
    json.integer(dataset.metadata() ? dataset.metadata()->entries.size()
                                    : std::size_t{0});
    json.member("entries");
    if (dataset.metadata()) {
        write_metadata_entry_array(json, dataset.metadata()->entries);
    } else {
        json.begin_array();
        json.end_array();
    }
    json.end_object();
    return json.str();
}

} // namespace opx
