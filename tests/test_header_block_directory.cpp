#include <opx/block_directory.hpp>

bool test_block_directory_header() {
    const opx::BlockDescriptor descriptor = opx::make_block_descriptor(
        opx::BlockType::Metadata, 0, 0);
    return descriptor.block_type == opx::block_type_value(opx::BlockType::Metadata);
}

