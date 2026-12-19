#pragma once

#include <opx/las.hpp>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace opx {

enum class LazBackend {
    None,
    LazPerf,
    LASzip
};

struct LazImportOptions {
    LasImportOptions las_options;
};

struct LazImportReport {
    std::string backend_name = "none";
    std::string backend_version;
    std::uint64_t point_count = 0;
    LasImportReport las_report;
    std::vector<std::string> warnings;
};

[[nodiscard]] bool laz_support_built() noexcept;
[[nodiscard]] LazBackend laz_backend() noexcept;
[[nodiscard]] std::string laz_backend_name();

DatasetBuildResult import_laz_file_to_opx(
    const std::filesystem::path& laz_path,
    const std::filesystem::path& opx_path,
    const LazImportOptions& options = {},
    LazImportReport* report = nullptr);

} // namespace opx
