# OPX Validator

`opx-validate` is the canonical command-line validator for OPX files in the
reference implementation. It is intentionally named as a validation tool, not
as a verifier of every possible survey or geodetic workflow.

The validator reads the Superblock, RootDirectory, known top-level payloads,
and cross-block references that the current reader understands. It returns
exit code `0` for valid files and a nonzero exit code with structured error
names and clear messages for invalid files.

Validation messages have severities:

- `Error`: invalid file; CLI exits nonzero.
- `Warning`: advisory issue; CLI exits zero when no errors are present.
- `Info`: informational diagnostic.

## Current Validation Scope

Current validation covers:

- Superblock magic, version, header size, declared file size, reserved bytes,
  alignment, offsets, and known feature flags.
- RootDirectory magic, version, descriptor count, descriptor alignment,
  descriptor flags, payload ranges, overlapping ranges, required block
  presence, and unknown required block rejection.
- Forward compatibility behavior for unknown optional blocks. Unknown optional
  blocks are allowed when their descriptor ranges are structurally valid, and
  the Dataset rewrite path preserves their payload bytes.
- CRS payload magic, version, flags, bounded strings, coordinate epoch, and
  rational coordinate scale validity.
- Metadata payload magic, version, flags, duplicate keys, empty keys, value
  types, padding, and truncation.
- Image payload type, dimensions, pose/intrinsics/georef requirements, linked
  PointTile UUID references, and encoded byte bounds.
- Vector layer names, geometry validity, feature ids, linked PointTile/Image
  UUID references, attributes, and truncation.
- Survey block ids, observation references, finite/non-negative accuracy and
  sigma values, quaternion finiteness, attributes, and truncation.
- Grid block ids, transformation ids, grid dimensions, component counts,
  spacing denominators, finite values, transformation grid references,
  metadata, and truncation.
- TransformBlock versions, flags, names, unique transform ids, finite numeric
  parameters, nonzero quaternions, parent references, metadata, and truncation.
- IntegrityBlock versions, flags, duplicate entries, referenced block UUIDs,
  descriptor offset/size matches, algorithms, CRC32 checksum mismatches, and
  truncation.
- GeodeticMetadataBlock versions, flags, unique nonzero record ids, known
  scopes, non-empty names, finite coordinate epochs and vertical deflection
  values, metadata, and truncation.
- QualityBlock versions, flags, covariance type/value-count consistency,
  finite covariance values, non-negative scalar and diagonal covariance values,
  PointTile UUID references, metadata, and truncation.
- SensorObservationBlock versions, flags, known representation and stream
  kinds, scale denominators, finite offsets, compression descriptors, linked
  PointTile UUID references, spherical angle/range stream requirements, and
  truncation.
- SpatialIndex root and node bounds, node ids, node flags, PointTile UUID and
  payload references, file-range bounds, and truncation.
- LodSummary payload versions, PointTile UUID references, unique LOD levels,
  sorted unique sample indices, point-count bounds, and truncation.
- AttributeSchema names, types, component counts, scale denominators, flags,
  and padding.
- PointTile magic, version, flags, position delta type, stream counts, schema
  consistency, stream value counts, compression descriptors, supported codecs,
  decompressed sizes, and truncation.

`opx_release_check` is a CMake target that runs the current CTest suite,
including release-style sample generation, validation, query, rewrite, Web API
export, and LAS smoke tests. It is the preferred release gate for the reference
implementation.

## Current Limits

`opx-validate` does not yet prove that a dataset is geodetically correct. It
does not evaluate CRS transformations, geoid models, adjustment networks,
Helmert parameters, covariance propagation, photogrammetric calibration
quality, scanner corrections, or application-specific metadata semantics.
Those checks require additional schema rules, domain tolerances, and sometimes
external authoritative data.

The validator does not require checksums, but if an IntegrityBlock is present
its entries are checked. A structurally valid file
may still need application-level integrity checks, transport checks, or future
per-block hashes for archival workflows.

## Planned Validation Expansion

Future validator work should add non-breaking checks for:

- CRS consistency between dataset CRS, vector CRS overrides, image georefs,
  grids, transformations, survey setups, and LAS-imported metadata.
- Geoid metadata completeness: vertical datum, geoid model name/version,
  interpolation method, epoch, source authority, and stated accuracy.
- Grid and transformation semantics: supported method names, parameter units,
  source/target CRS compatibility, transform graph acyclicity, and transform
  references from point tiles, images, vectors, scan setups, and external
  project models.
- Survey quality metadata: covariance matrices, station covariance, control
  point quality classes, observation uncertainty, residual statistics, and
  adjustment provenance.
- Coordinate quality metadata for point tiles and derived products.
- Optional checksums for block payloads, stream payloads, and whole-file
  manifests.
- Version compatibility rules for minor-version readers, optional feature
  negotiation, and extension registry entries.
- Required metadata profile checks for domain-specific workflows, while
  keeping optional metadata truly optional for generic readers.
