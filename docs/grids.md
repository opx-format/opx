# OPX Grids

Grid blocks store survey-grade correction and transformation metadata used by
vertical workflows, corridors, local engineering systems, and future
coordinate operations. This draft stores definitions and values only; it does
not evaluate coordinate transformations.

## Block Model

A Grid block uses block type `Grid` (`0x0009`) and payload magic `OPXH`.
Payload version 1.0 contains:

- zero or more `GridDefinition` records
- zero or more `TransformationDefinition` records

Supported grid types are:

- `GeoidHeightGrid`
- `HorizontalShiftGrid`
- `VerticalShiftGrid`
- `CombinedTransformationGrid`
- `GenericScalarGrid`

Each grid has a stable `grid_id`, non-empty name, source and target CRS text,
unit name, integer origin, rational X/Y spacing, width, height, component
count, optional no-data value, float64 values, and MetadataValue entries.
Values are stored row-major and component-interleaved.

Each transformation has a stable id, name, source CRS, target CRS, method,
referenced grid ids, and MetadataValue parameters. Referenced grid ids must
exist in the same Grid block.

## Geodetic Metadata

Grid metadata can preserve grid-local provenance. Dataset-level vertical datum
and geoid model provenance should use GeodeticMetadataBlock when possible.
Recommended grid-local keys include:

- `geoid.name`
- `geoid.version`
- `geoid.authority`
- `vertical.datum`
- `vertical.crs`
- `vertical.height_type`
- `grid.interpolation_method`
- `grid.applicability_bounds`
- `grid.source_checksum`
- `deflection.model_name`
- `deflection.component_units`

These keys are optional in the current generic validator. Future validation
profiles may require them for vertical correction or survey adjustment
workflows.

## Value Layout

For a grid with `width`, `height`, and `component_count`, the value array must
contain exactly:

```text
width * height * component_count
```

float64 values. The first cell stores all of its components before the next
cell:

```text
row 0, column 0, component 0
row 0, column 0, component 1
...
row 0, column 1, component 0
...
```

All values must be finite unless `no_data_present` is true and the value
matches `no_data_value`. A NaN no-data value is allowed only when explicitly
declared as the no-data value.

## Validation

Grid validation rejects unsupported payload flags, unsupported versions,
unknown grid types, duplicate grid ids, duplicate transformation ids, empty
grid names, zero dimensions, zero component counts, zero spacing
denominators, wrong value counts, non-finite values that are not the declared
no-data value, transformations that reference missing grid ids, duplicate
metadata keys, and truncated payloads.

## Dataset And CLI

`opx::Dataset::grid_blocks()` returns parsed Grid blocks in RootDirectory
order. `opx-info` prints the number of Grid blocks, each block's grid and
transformation counts, and each grid's name, type, size, and component count.

`opx-create-sample --with-grid` writes a small 2x2 `GeoidHeightGrid` and one
transformation definition referencing it.

## Transformation Gaps

Current `TransformationDefinition` records are stored inside Grid blocks and
can reference grid ids in the same block. They are not yet a separated
scene-wide transform graph, and point tiles, images, vectors, scan setups, and
sensor-native observations cannot yet reference a common transform record.

Planned non-breaking work includes dedicated transformation records for 4x4
matrices, quaternion plus translation, station poses, sensor poses, local
project transforms, plant/facility/engineering transforms, 7-parameter Helmert
transforms, and transform chains. See [transformations.md](transformations.md).
