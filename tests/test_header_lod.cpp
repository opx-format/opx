#include <opx/lod.hpp>

bool test_lod_header() {
    opx::LodSummaryBlock block;
    const auto uuid = std::array<unsigned char, 16>{
        1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
    opx::add_lod_summaries_for_tile(block, uuid, 4, 1);
    return opx::lod_mode_name(opx::LodMode::Coarse) == "coarse" &&
           block.summaries.size() == 1;
}
