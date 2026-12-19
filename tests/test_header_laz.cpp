#include <opx/laz.hpp>

bool test_laz_header() {
    return opx::laz_backend_name().empty() == false ||
           opx::laz_backend() == opx::LazBackend::None;
}
