#pragma once

#include <opx/attribute_schema.hpp>
#include <opx/coordinate_model.hpp>
#include <opx/point_tile.hpp>

#include <cstddef>
#include <cstdint>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace opx {

namespace detail {
struct PointBatchBuilderAccess;
} // namespace detail

struct Box3i {
    IntVector3 min;
    IntVector3 max;
};

class PointBatchError final : public std::runtime_error {
public:
    explicit PointBatchError(const std::string& message);
};

class PointBatch {
public:
    [[nodiscard]] std::size_t size() const noexcept;
    [[nodiscard]] bool empty() const noexcept;

    [[nodiscard]] const std::vector<std::int64_t>& x() const noexcept;
    [[nodiscard]] const std::vector<std::int64_t>& y() const noexcept;
    [[nodiscard]] const std::vector<std::int64_t>& z() const noexcept;

    [[nodiscard]] const IntVector3& tile_origin() const noexcept;
    [[nodiscard]] const AttributeSchema& schema() const noexcept;

    [[nodiscard]] bool has_attribute(const std::string& name) const noexcept;

    [[nodiscard]] const std::vector<std::uint8_t>& attribute_uint8(
        const std::string& name) const;
    [[nodiscard]] const std::vector<std::uint16_t>& attribute_uint16(
        const std::string& name) const;
    [[nodiscard]] const std::vector<double>& attribute_float64(
        const std::string& name) const;

    template <typename T>
    [[nodiscard]] const std::vector<T>& attribute(
        const std::string& name) const;

private:
    friend struct detail::PointBatchBuilderAccess;
    friend PointBatch make_point_batch_impl(
        const PointTile& tile,
        const Box3i* bounds,
        const std::vector<std::uint32_t>* sample_indices,
        bool exact_filter);
    friend PointBatch make_point_batch(const PointTile& tile);
    friend PointBatch make_point_batch(const PointTile& tile,
                                       Box3i bounds);
    friend PointBatch make_point_batch(const PointTile& tile,
                                       Box3i bounds,
                                       const std::vector<std::uint32_t>&
                                           sample_indices,
                                       bool exact_filter);

    IntVector3 tile_origin_;
    AttributeSchema schema_;
    std::vector<std::int64_t> x_;
    std::vector<std::int64_t> y_;
    std::vector<std::int64_t> z_;
    std::map<std::string, std::vector<std::uint8_t>> uint8_attributes_;
    std::map<std::string, std::vector<std::uint16_t>> uint16_attributes_;
    std::map<std::string, std::vector<double>> float64_attributes_;
};

[[nodiscard]] PointBatch make_point_batch(const PointTile& tile);
[[nodiscard]] PointBatch make_point_batch(const PointTile& tile,
                                          Box3i bounds);
[[nodiscard]] PointBatch make_point_batch(
    const PointTile& tile,
    Box3i bounds,
    const std::vector<std::uint32_t>& sample_indices,
    bool exact_filter = true);

template <>
inline const std::vector<std::uint8_t>& PointBatch::attribute<std::uint8_t>(
    const std::string& name) const {
    return attribute_uint8(name);
}

template <>
inline const std::vector<std::uint16_t>& PointBatch::attribute<std::uint16_t>(
    const std::string& name) const {
    return attribute_uint16(name);
}

template <>
inline const std::vector<double>& PointBatch::attribute<double>(
    const std::string& name) const {
    return attribute_float64(name);
}

} // namespace opx
