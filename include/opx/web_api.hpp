#pragma once

#include <opx/dataset.hpp>

#include <optional>
#include <string>
#include <string_view>

namespace opx {

struct WebApiOptions {
    bool pretty_print = true;
    bool include_block_offsets = true;
    bool include_uuids = true;
};

[[nodiscard]] std::string json_escape(std::string_view text);

[[nodiscard]] std::string build_dataset_info_json(
    const Dataset& dataset,
    const WebApiOptions& options = WebApiOptions{});
[[nodiscard]] std::string build_tiles_json(
    const Dataset& dataset,
    std::optional<Box3i> bounds = std::nullopt,
    const WebApiOptions& options = WebApiOptions{});
[[nodiscard]] std::string build_attributes_schema_json(
    const Dataset& dataset,
    const WebApiOptions& options = WebApiOptions{});
[[nodiscard]] std::string build_images_json(
    const Dataset& dataset,
    const WebApiOptions& options = WebApiOptions{});
[[nodiscard]] std::string build_vectors_json(
    const Dataset& dataset,
    const WebApiOptions& options = WebApiOptions{});
[[nodiscard]] std::string build_control_points_json(
    const Dataset& dataset,
    const WebApiOptions& options = WebApiOptions{});
[[nodiscard]] std::string build_grids_json(
    const Dataset& dataset,
    const WebApiOptions& options = WebApiOptions{});
[[nodiscard]] std::string build_metadata_json(
    const Dataset& dataset,
    const WebApiOptions& options = WebApiOptions{});

} // namespace opx
