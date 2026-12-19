#include <opx/opx.hpp>

bool test_opx_header() {
    const opx::OpxSuperblock superblock = opx::make_default_superblock();
    return opx::validate_superblock(superblock).ok();
}

