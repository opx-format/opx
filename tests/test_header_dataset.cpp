#include <opx/dataset.hpp>

#include <array>
#include <cstdint>

bool test_dataset_header() {
    opx::Box3i bounds;
    bounds.min = opx::IntVector3{0, 0, 0};
    bounds.max = opx::IntVector3{1, 1, 1};

    const opx::Superblock superblock = opx::make_default_superblock();
    const std::array<std::uint8_t, 16> uuid{};
    return superblock.header_size == opx::kSuperblockSerializedSize &&
           opx::bbox_is_valid(bounds.min, bounds.max) && uuid.size() == 16;
}
