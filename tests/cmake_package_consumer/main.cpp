#include <opx/opx.hpp>

int main() {
    const opx::OpxSuperblock superblock =
        opx::make_default_superblock(opx::kSuperblockSerializedSize);
    return superblock.major_version == opx::kSupportedMajorVersion ? 0 : 1;
}
