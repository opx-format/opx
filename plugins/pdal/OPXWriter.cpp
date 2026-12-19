#include "OPXWriter.hpp"

#include <opx/opx.hpp>

#include <utility>

#if !defined(OPX_ENABLE_PDAL) || OPX_ENABLE_PDAL == 0
#error "OPX PDAL plugin sources are only built when OPX_ENABLE_PDAL=ON"
#endif

namespace opx::pdal_plugin {

const char* OPXWriterSkeleton::name() const noexcept {
    return kStageName;
}

std::string OPXWriterSkeleton::description() const {
    return "PDAL writer skeleton for OPX datasets";
}

void OPXWriterSkeleton::set_filename(std::filesystem::path path) {
    filename_ = std::move(path);
}

const std::filesystem::path& OPXWriterSkeleton::filename() const noexcept {
    return filename_;
}

// TODO: Replace this skeleton with a real PDAL Writer stage once the PDAL
// point-view mapping is designed. The future implementation should translate
// PDAL dimensions into opx::AttributeSchema and write through
// opx::DatasetBuilder without changing OPX core binary layout.
void writer_future_integration_anchor() {
    (void)sizeof(opx::DatasetBuilder);
}

} // namespace opx::pdal_plugin

extern "C" OPX_PDAL_PLUGIN_EXPORT const char* opx_pdal_writer_name() noexcept {
    return opx::pdal_plugin::OPXWriterSkeleton::kStageName;
}
