#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace opx::pdal_plugin {

enum class ReaderLodMode {
    FullResolution,
    Coarse,
    Adaptive
};

struct ReaderBounds {
    std::int64_t min_x = 0;
    std::int64_t min_y = 0;
    std::int64_t min_z = 0;
    std::int64_t max_x = 0;
    std::int64_t max_y = 0;
    std::int64_t max_z = 0;
};

struct OPXReaderOptions {
    std::filesystem::path filename;
    std::optional<ReaderBounds> bounds;
    std::optional<ReaderLodMode> lod_mode;
    std::optional<std::uint32_t> lod_level;
    std::optional<std::uint64_t> max_points;
};

class OPXReaderSkeleton final {
public:
    static constexpr const char* kStageName = "readers.opx";

    const char* name() const noexcept;
    std::string description() const;
    static std::string option_summary();

    void set_filename(std::filesystem::path path);
    const std::filesystem::path& filename() const noexcept;
    void set_options(OPXReaderOptions options);
    const OPXReaderOptions& options() const noexcept;

    void initialize();
    void addDimensions();
    void add_dimensions();
    void ready();
    std::uint64_t run();
    void done();

private:
    OPXReaderOptions options_;
    bool initialized_ = false;
    bool dimensions_added_ = false;
    bool ready_ = false;
};

std::string reader_lod_mode_name(ReaderLodMode mode);
std::optional<ReaderLodMode> parse_reader_lod_mode(std::string_view text);
std::string describe_reader_bounds(const ReaderBounds& bounds);

} // namespace opx::pdal_plugin

#ifndef OPX_PDAL_PLUGIN_EXPORT
#if defined(_WIN32)
#define OPX_PDAL_PLUGIN_EXPORT __declspec(dllexport)
#else
#define OPX_PDAL_PLUGIN_EXPORT __attribute__((visibility("default")))
#endif
#endif

extern "C" OPX_PDAL_PLUGIN_EXPORT const char* opx_pdal_reader_name() noexcept;
