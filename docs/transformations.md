# OPX Transformations Roadmap

OPX currently stores transformation metadata in `GridBlock` as
`TransformationDefinition` records. These records can reference grid ids and
store method parameters, but the reference implementation does not evaluate
coordinate transformations yet.

This document records the planned direction for separated transformation
records and transform references across OPX scene content.

## Current Support

Current Grid blocks support:

- geoid height grids
- horizontal shift grids
- vertical shift grids
- combined transformation grids
- generic scalar grids
- transformation definitions with source CRS, target CRS, method text,
  referenced grid ids, and MetadataValue parameters

The current validator checks version, ids, names, grid dimensions, component
counts, spacing denominators, finite values, and references from
TransformationDefinition records to GridDefinition records in the same block.
It does not evaluate transformation math.

## Planned Separated Transformation Records

Future OPX versions should add a dedicated transformation model that can be
referenced by multiple block types. The model should support:

- 4x4 matrix transforms.
- quaternion plus translation transforms.
- station pose transforms.
- sensor pose transforms.
- local project transforms.
- plant, facility, and engineering transforms.
- 7-parameter Helmert transforms.
- transform chains and transform graphs.
- references to geoid, horizontal shift, vertical shift, and combined grids.

The dedicated model can be added as a new optional block type or as a new
minor-version payload alongside current Grid blocks. Existing Grid blocks and
TransformationDefinition records should remain valid.

## Transform References

The following content types should eventually be able to reference a transform
record by id or UUID:

- PointTile payloads.
- Image pose and orthophoto georeferencing records.
- VectorLayer coordinate sets.
- mesh and future scene graph nodes.
- IFC, plant, facility, and local engineering project references.
- scan setups.
- sensor-native observations.
- external extension blocks.

References should be explicit and optional. Content that already uses the
dataset CRS should not need a transform reference.

## Helmert And Engineering Workflows

Helmert support should include:

- source CRS and target CRS.
- translation X/Y/Z.
- rotation X/Y/Z with declared convention.
- scale factor and unit.
- epoch and coordinate frame notes.
- optional covariance and parameter quality metadata.
- direction semantics: forward, inverse, or explicitly bidirectional.

Plant, facility, and local engineering workflows need local project transforms
that are not always EPSG-addressable. OPX should store those transforms with
names, provenance, and declared axes instead of forcing them into an EPSG-only
model.

## Validation Direction

Future validator profiles should check:

- transform ids and UUIDs are unique.
- transform references resolve.
- transform graph chains are acyclic unless a cycle is explicitly allowed by a
  future graph model.
- parameter units and required method parameters are present.
- referenced grids exist and have compatible source/target CRS metadata.
- matrix, quaternion, Helmert, covariance, and uncertainty values are finite.
