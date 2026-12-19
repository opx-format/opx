#include <opx/spatial_index.hpp>

bool test_spatial_index_header() {
    opx::SpatialIndex index;
    index.root_bbox_min = opx::IntVector3{0, 0, 0};
    index.root_bbox_max = opx::IntVector3{10, 10, 10};

    opx::SpatialNodeDescriptor node;
    node.node_id = 1;
    node.bbox_min = index.root_bbox_min;
    node.bbox_max = index.root_bbox_max;
    node.point_tile_payload_offset = 1024;
    node.point_tile_payload_size = 128;
    index.nodes.push_back(node);

    return opx::bbox_is_valid(index.root_bbox_min, index.root_bbox_max) &&
           index.query_box(opx::IntVector3{5, 5, 5},
                           opx::IntVector3{6, 6, 6})
                   .size() == 1;
}
