#pragma once

#include <filesystem>
#include <string>

namespace opx::pdal_plugin {

class OPXWriterSkeleton final {
public:
    static constexpr const char* kStageName = "writers.opx";

    const char* name() const noexcept;
    std::string description() const;

    void set_filename(std::filesystem::path path);
    const std::filesystem::path& filename() const noexcept;

private:
    std::filesystem::path filename_;
};

} // namespace opx::pdal_plugin

#ifndef OPX_PDAL_PLUGIN_EXPORT
#if defined(_WIN32)
#define OPX_PDAL_PLUGIN_EXPORT __declspec(dllexport)
#else
#define OPX_PDAL_PLUGIN_EXPORT __attribute__((visibility("default")))
#endif
#endif

extern "C" OPX_PDAL_PLUGIN_EXPORT const char* opx_pdal_writer_name() noexcept;
