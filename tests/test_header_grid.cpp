#include <opx/grid.hpp>

bool test_grid_header() {
    opx::GridBlock block;
    opx::GridDefinition grid;
    grid.grid_id = 1;
    grid.name = "header-grid";
    grid.grid_type = opx::GridType::GeoidHeightGrid;
    grid.width = 1;
    grid.height = 1;
    grid.component_count = 1;
    grid.values = {0.0};
    block.grids.push_back(grid);

    return opx::grid_type_value(grid.grid_type) == 1 &&
           opx::is_known_grid_type(5) &&
           opx::grid_type_name(opx::GridType::VerticalShiftGrid) ==
               "VerticalShiftGrid";
}
