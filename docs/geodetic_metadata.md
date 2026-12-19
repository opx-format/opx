# Geodetic Metadata

OPX 0.3.0 added an optional `GeodeticMetadata` top-level block for
survey-grade geodetic provenance that should travel with a dataset but should
not be forced into the CRS text itself.

The block is intentionally descriptive. It records vertical datum, geoid model,
coordinate epoch, deflection-of-the-vertical, and related metadata. It does not
evaluate transformations, interpolate grids, or prove that a coordinate
workflow is geodetically correct.

## Block Scope

Each `GeodeticMetadataRecord` has:

- `record_id`: stable nonzero id inside the block.
- `scope`: `Dataset`, `Station`, or `Transform`.
- `target_id`: optional id in the scoped namespace, such as station id or
  transform id.
- `name`: non-empty human-readable record name.
- vertical datum authority/name/code fields.
- geoid model name, version, authority, and URI.
- optional coordinate epoch.
- optional deflection-of-the-vertical values, `xi` and `eta`, in arcseconds.
- MetadataValue entries for profile-specific provenance.

The first implementation keeps this as a separate optional block so existing
CRS, Grid, Survey, and Transform payloads remain stable.

## Validation

The validator checks:

- payload magic `OPXQ` and version `1.0`.
- flags are zero.
- record ids are nonzero and unique.
- scopes are known.
- names are non-empty.
- coordinate epoch and deflection values are finite.
- nested metadata entries have valid keys and supported value types.
- descriptor-bounded reads fail on truncation.

The validator also emits a warning when vertical grid/transformation data is
present but no geoid metadata is present.

## Relationship To Other Blocks

Use `CrsBlock` for machine-readable CRS text, EPSG code, coordinate epoch, and
integer precision model. Use `GridBlock` for geoid and shift grids. Use
`TransformBlock` for transform records. Use `GeodeticMetadataBlock` for
provenance, citations, authority names, and project-level geodetic context
that downstream tools should display and preserve.

Future profile work may require specific metadata keys for national mapping
agency workflows, but generic OPX readers should keep the block optional.
