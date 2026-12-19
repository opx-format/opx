#include <opx/superblock.hpp>

bool test_superblock_header() {
    const opx::OpxSuperblock superblock = opx::make_default_superblock();
    return opx::has_valid_magic(superblock);
}

