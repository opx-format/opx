#include <opx/point_batch.hpp>

#include <opx/spatial_index.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace opx {

namespace detail {

struct PointBatchBuilderAccess {
    static std::map<std::string, std::vector<std::uint8_t>>&
    uint8_attributes(PointBatch& batch) noexcept {
        return batch.uint8_attributes_;
    }

    static std::map<std::string, std::vector<std::uint16_t>>&
    uint16_attributes(PointBatch& batch) noexcept {
        return batch.uint16_attributes_;
    }

    static std::map<std::string, std::vector<double>>& float64_attributes(
        PointBatch& batch) noexcept {
        return batch.float64_attributes_;
    }
};

} // namespace detail

namespace {

bool checked_add(std::int64_t left,
                 std::int64_t right,
                 std::int64_t& result) noexcept {
    if (right > 0 &&
        left > std::numeric_limits<std::int64_t>::max() - right) {
        return false;
    }
    if (right < 0 &&
        left < std::numeric_limits<std::int64_t>::lowest() - right) {
        return false;
    }
    result = left + right;
    return true;
}

bool point_inside(const Box3i& bounds,
                  std::int64_t x,
                  std::int64_t y,
                  std::int64_t z) noexcept {
    return x >= bounds.min.x && x <= bounds.max.x &&
           y >= bounds.min.y && y <= bounds.max.y &&
           z >= bounds.min.z && z <= bounds.max.z;
}

const AttributeValueStream* find_stream(const PointTile& tile,
                                        const std::string& name) noexcept {
    const auto found = std::find_if(
        tile.attribute_streams.begin(),
        tile.attribute_streams.end(),
        [&name](const AttributeValueStream& stream) {
            return stream.attribute_name == name && stream.component_index == 0;
        });
    return found == tile.attribute_streams.end() ? nullptr : &*found;
}

void require_single_component(const AttributeDescriptor& descriptor) {
    if (descriptor.component_count != 1) {
        throw PointBatchError("PointBatch named attribute access requires "
                              "component_count == 1 for \"" +
                              descriptor.name + "\".");
    }
}

std::size_t checked_point_count(const PointTile& tile) {
    if (tile.point_count >
        static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max())) {
        throw PointBatchError("PointTile point_count is too large for this "
                              "platform.");
    }
    return static_cast<std::size_t>(tile.point_count);
}

std::int64_t delta_at(const std::vector<std::int32_t>& values,
                      std::size_t index) {
    return static_cast<std::int64_t>(values[index]);
}

std::int64_t delta_at(const std::vector<std::int64_t>& values,
                      std::size_t index) {
    return values[index];
}

template <typename Vector>
std::int64_t absolute_coordinate(std::int64_t origin,
                                 const Vector& deltas,
                                 std::size_t index) {
    std::int64_t value = 0;
    if (!checked_add(origin, delta_at(deltas, index), value)) {
        throw PointBatchError("Point coordinate overflows int64.");
    }
    return value;
}

template <typename SourceVector, typename TargetVector, typename Converter>
void copy_selected_values(const SourceVector& source,
                          const std::vector<std::size_t>& selected_indices,
                          TargetVector& target,
                          Converter converter) {
    target.reserve(selected_indices.size());
    for (const std::size_t index : selected_indices) {
        target.push_back(converter(source[index]));
    }
}

void copy_attribute(const PointTile& tile,
                    const AttributeDescriptor& descriptor,
                    const std::vector<std::size_t>& selected_indices,
                    PointBatch& batch) {
    require_single_component(descriptor);

    const AttributeValueStream* stream = find_stream(tile, descriptor.name);
    if (stream == nullptr) {
        throw PointBatchError("PointTile is missing stream for attribute \"" +
                              descriptor.name + "\".");
    }

    switch (descriptor.type) {
    case AttributeType::UInt8: {
        std::vector<std::uint8_t> values;
        copy_selected_values(
            stream->unsigned_values, selected_indices, values,
            [](std::uint64_t value) {
                return static_cast<std::uint8_t>(value);
            });
        detail::PointBatchBuilderAccess::uint8_attributes(batch).emplace(
            descriptor.name, std::move(values));
        break;
    }
    case AttributeType::UInt16: {
        std::vector<std::uint16_t> values;
        copy_selected_values(
            stream->unsigned_values, selected_indices, values,
            [](std::uint64_t value) {
                return static_cast<std::uint16_t>(value);
            });
        detail::PointBatchBuilderAccess::uint16_attributes(batch).emplace(
            descriptor.name, std::move(values));
        break;
    }
    case AttributeType::Float64: {
        std::vector<double> values;
        copy_selected_values(
            stream->float_values, selected_indices, values,
            [](double value) { return value; });
        detail::PointBatchBuilderAccess::float64_attributes(batch).emplace(
            descriptor.name, std::move(values));
        break;
    }
    case AttributeType::Int8:
    case AttributeType::Int16:
    case AttributeType::Int32:
    case AttributeType::UInt32:
    case AttributeType::Int64:
    case AttributeType::UInt64:
    case AttributeType::Float32:
        break;
    }
}

} // namespace

PointBatch make_point_batch_impl(
    const PointTile& tile,
    const Box3i* bounds,
    const std::vector<std::uint32_t>* sample_indices,
    bool exact_filter) {
    if (bounds != nullptr && !bbox_is_valid(bounds->min, bounds->max)) {
        throw std::invalid_argument(
            "PointBatch bounds must have min <= max on every axis.");
    }

    const std::size_t point_count = checked_point_count(tile);
    const std::size_t candidate_count =
        sample_indices == nullptr ? point_count : sample_indices->size();

    PointBatch batch;
    batch.tile_origin_ = tile.tile_origin;
    batch.schema_ = tile.schema;
    batch.x_.reserve(candidate_count);
    batch.y_.reserve(candidate_count);
    batch.z_.reserve(candidate_count);

    std::vector<std::size_t> selected_indices;
    selected_indices.reserve(candidate_count);

    for (std::size_t candidate = 0; candidate < candidate_count; ++candidate) {
        const std::size_t i = sample_indices == nullptr
            ? candidate
            : static_cast<std::size_t>((*sample_indices)[candidate]);
        if (i >= point_count) {
            throw PointBatchError("LOD sample index is outside the PointTile "
                                  "point_count.");
        }
        std::int64_t x = 0;
        std::int64_t y = 0;
        std::int64_t z = 0;
        if (tile.position_delta_type == PositionDeltaType::Int32) {
            x = absolute_coordinate(tile.tile_origin.x, tile.positions.x_i32,
                                    i);
            y = absolute_coordinate(tile.tile_origin.y, tile.positions.y_i32,
                                    i);
            z = absolute_coordinate(tile.tile_origin.z, tile.positions.z_i32,
                                    i);
        } else {
            x = absolute_coordinate(tile.tile_origin.x, tile.positions.x_i64,
                                    i);
            y = absolute_coordinate(tile.tile_origin.y, tile.positions.y_i64,
                                    i);
            z = absolute_coordinate(tile.tile_origin.z, tile.positions.z_i64,
                                    i);
        }

        if (bounds == nullptr || !exact_filter ||
            point_inside(*bounds, x, y, z)) {
            selected_indices.push_back(i);
            batch.x_.push_back(x);
            batch.y_.push_back(y);
            batch.z_.push_back(z);
        }
    }

    for (const AttributeDescriptor& descriptor : tile.schema.attributes) {
        copy_attribute(tile, descriptor, selected_indices, batch);
    }

    return batch;
}

namespace {

const AttributeDescriptor& require_attribute(
    const AttributeSchema& schema,
    const std::string& name) {
    const AttributeDescriptor* descriptor = schema.find(name);
    if (descriptor == nullptr) {
        throw PointBatchError("PointBatch attribute \"" + name +
                              "\" was not found.");
    }
    return *descriptor;
}

template <typename VectorMap>
const typename VectorMap::mapped_type& require_typed_values(
    const VectorMap& values,
    const AttributeDescriptor& descriptor,
    AttributeType expected_type,
    const char* type_name) {
    if (descriptor.type != expected_type) {
        throw PointBatchError("PointBatch attribute \"" + descriptor.name +
                              "\" is not " + type_name + ".");
    }

    const auto found = values.find(descriptor.name);
    if (found == values.end()) {
        throw PointBatchError("PointBatch attribute \"" + descriptor.name +
                              "\" is not available through this accessor.");
    }
    return found->second;
}

} // namespace

PointBatchError::PointBatchError(const std::string& message)
    : std::runtime_error(message) {}

std::size_t PointBatch::size() const noexcept {
    return x_.size();
}

bool PointBatch::empty() const noexcept {
    return x_.empty();
}

const std::vector<std::int64_t>& PointBatch::x() const noexcept {
    return x_;
}

const std::vector<std::int64_t>& PointBatch::y() const noexcept {
    return y_;
}

const std::vector<std::int64_t>& PointBatch::z() const noexcept {
    return z_;
}

const IntVector3& PointBatch::tile_origin() const noexcept {
    return tile_origin_;
}

const AttributeSchema& PointBatch::schema() const noexcept {
    return schema_;
}

bool PointBatch::has_attribute(const std::string& name) const noexcept {
    return schema_.find(name) != nullptr;
}

const std::vector<std::uint8_t>& PointBatch::attribute_uint8(
    const std::string& name) const {
    const AttributeDescriptor& descriptor = require_attribute(schema_, name);
    return require_typed_values(uint8_attributes_,
                                descriptor,
                                AttributeType::UInt8,
                                "UInt8");
}

const std::vector<std::uint16_t>& PointBatch::attribute_uint16(
    const std::string& name) const {
    const AttributeDescriptor& descriptor = require_attribute(schema_, name);
    return require_typed_values(uint16_attributes_,
                                descriptor,
                                AttributeType::UInt16,
                                "UInt16");
}

const std::vector<double>& PointBatch::attribute_float64(
    const std::string& name) const {
    const AttributeDescriptor& descriptor = require_attribute(schema_, name);
    return require_typed_values(float64_attributes_,
                                descriptor,
                                AttributeType::Float64,
                                "Float64");
}

PointBatch make_point_batch(const PointTile& tile) {
    return make_point_batch_impl(tile, nullptr, nullptr, true);
}

PointBatch make_point_batch(const PointTile& tile, Box3i bounds) {
    return make_point_batch_impl(tile, &bounds, nullptr, true);
}

PointBatch make_point_batch(const PointTile& tile,
                            Box3i bounds,
                            const std::vector<std::uint32_t>& sample_indices,
                            bool exact_filter) {
    return make_point_batch_impl(tile, &bounds, &sample_indices, exact_filter);
}

} // namespace opx
