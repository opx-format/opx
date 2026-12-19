#include "OPXReader.hpp"

#include "OPXDimMapping.hpp"

#include <opx/opx.hpp>

#include <sstream>
#include <stdexcept>
#include <utility>

#if !defined(OPX_ENABLE_PDAL) || OPX_ENABLE_PDAL == 0
#error "OPX PDAL plugin sources are only built when OPX_ENABLE_PDAL=ON"
#endif

namespace opx::pdal_plugin {
namespace {

opx::Box3i to_opx_box(const ReaderBounds& bounds) {
    return opx::Box3i{
        {bounds.min_x, bounds.min_y, bounds.min_z},
        {bounds.max_x, bounds.max_y, bounds.max_z}};
}

opx::LodMode to_opx_lod_mode(ReaderLodMode mode) {
    switch (mode) {
    case ReaderLodMode::FullResolution:
        return opx::LodMode::FullResolution;
    case ReaderLodMode::Coarse:
        return opx::LodMode::Coarse;
    case ReaderLodMode::Adaptive:
        return opx::LodMode::Adaptive;
    }
    return opx::LodMode::FullResolution;
}

opx::QueryOptions to_query_options(const OPXReaderOptions& options) {
    opx::QueryOptions query_options;
    if (options.lod_mode) {
        query_options.lod_mode = to_opx_lod_mode(*options.lod_mode);
    }
    if (options.lod_level) {
        query_options.requested_lod_level = *options.lod_level;
    }
    if (options.max_points) {
        query_options.max_points = *options.max_points;
    }
    query_options.exact_filter = true;
    return query_options;
}

} // namespace

const char* OPXReaderSkeleton::name() const noexcept {
    return kStageName;
}

std::string OPXReaderSkeleton::description() const {
    return "PDAL reader scaffold for OPX datasets";
}

std::string OPXReaderSkeleton::option_summary() {
    return "filename=<path>, bounds=<minx,miny,minz,maxx,maxy,maxz>, "
           "lod_mode=<full|coarse|adaptive>, lod_level=<uint32>, "
           "max_points=<uint64>";
}

void OPXReaderSkeleton::set_filename(std::filesystem::path path) {
    options_.filename = std::move(path);
}

const std::filesystem::path& OPXReaderSkeleton::filename() const noexcept {
    return options_.filename;
}

void OPXReaderSkeleton::set_options(OPXReaderOptions options) {
    options_ = std::move(options);
}

const OPXReaderOptions& OPXReaderSkeleton::options() const noexcept {
    return options_;
}

void OPXReaderSkeleton::initialize() {
    if (options_.filename.empty()) {
        throw std::runtime_error("readers.opx requires a filename option.");
    }

    // TODO(initialize): construct opx::Dataset lazily from filename once the
    // real PDAL Reader stage owns stage state.
    initialized_ = true;
}

void OPXReaderSkeleton::addDimensions() {
    add_dimensions();
}

void OPXReaderSkeleton::add_dimensions() {
    if (!initialized_) {
        throw std::runtime_error("readers.opx addDimensions before initialize.");
    }

    // TODO(addDimensions): inspect AttributeSchema from matching OPX PointTile
    // blocks and register PDAL dimensions using OPXDimMapping.
    (void)opx_attribute_to_pdal_dimension("intensity");
    dimensions_added_ = true;
}

void OPXReaderSkeleton::ready() {
    if (!dimensions_added_) {
        throw std::runtime_error("readers.opx ready before addDimensions.");
    }

    // TODO(ready): open opx::Dataset, prepare bounds and QueryOptions, and
    // validate that unsupported attributes have a documented custom-dimension
    // policy before points are streamed.
    if (options_.bounds) {
        (void)to_opx_box(*options_.bounds);
    }
    (void)to_query_options(options_);
    ready_ = true;
}

std::uint64_t OPXReaderSkeleton::run() {
    if (!ready_) {
        throw std::runtime_error("readers.opx run before ready.");
    }

    // TODO(run): query OPX PointBatch data and append points into the PDAL
    // PointView supplied by the final PDAL Reader implementation.
    return 0;
}

void OPXReaderSkeleton::done() {
    // TODO(done): release dataset/range-reader state once the concrete PDAL
    // Reader stage owns those resources.
    ready_ = false;
    dimensions_added_ = false;
    initialized_ = false;
}

void reader_future_integration_anchor() {
    (void)sizeof(opx::Dataset);
}

std::string reader_lod_mode_name(ReaderLodMode mode) {
    switch (mode) {
    case ReaderLodMode::FullResolution:
        return "full";
    case ReaderLodMode::Coarse:
        return "coarse";
    case ReaderLodMode::Adaptive:
        return "adaptive";
    }
    return "full";
}

std::optional<ReaderLodMode> parse_reader_lod_mode(std::string_view text) {
    if (text == "full" || text == "full_resolution") {
        return ReaderLodMode::FullResolution;
    }
    if (text == "coarse") {
        return ReaderLodMode::Coarse;
    }
    if (text == "adaptive") {
        return ReaderLodMode::Adaptive;
    }
    return std::nullopt;
}

std::string describe_reader_bounds(const ReaderBounds& bounds) {
    std::ostringstream out;
    out << bounds.min_x << ',' << bounds.min_y << ',' << bounds.min_z << ','
        << bounds.max_x << ',' << bounds.max_y << ',' << bounds.max_z;
    return out.str();
}

} // namespace opx::pdal_plugin

extern "C" OPX_PDAL_PLUGIN_EXPORT const char* opx_pdal_reader_name() noexcept {
    return opx::pdal_plugin::OPXReaderSkeleton::kStageName;
}
