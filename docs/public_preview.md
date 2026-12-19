# OPX 0.1.0 Public Preview

OPX 0.1.0 is a developer preview of Open Project Exchange, an open geospatial
and reality capture project container. It is designed to make the project
concrete enough for implementation feedback while leaving room to refine the
binary format before a stable 1.0 contract.

This page describes the tagged `v0.1.0` preview, the internal `0.2.0` and
`0.3.0` milestone lines, the `0.4.0` import interoperability milestone, the
`0.4.1` E57 import hardening milestone, and the `0.7.0-dev` Interactive Viewer
line. OPX 0.7.0-dev carries the first end-user conversion and viewer workflows on top of
the 0.4.x import expansion and the 0.3.0 geodetic metadata,
quality/covariance, and sensor-observation foundations; see
`docs/interoperability_status.md` and `docs/converter.md`.

## What It Is

- A C++20 reference implementation for the initial OPX container foundation.
- A typed block model covering point tiles, spatial indexes, CRS, metadata,
  imagery, vectors, survey control, grids, LOD summaries, and compatibility
  preservation.
- A set of CLI tools for creating, validating, inspecting, querying, rewriting,
  checking layout, and exporting JSON summaries.
- A CMake-installable library with examples and package-consumer tests.
- A starting point for discussing binary layout, query APIs, cloud layout, and
  cross-domain geospatial scene packaging.

## What It Is Not Yet

- It is not a production performance release.
- It is not a final stable file-format guarantee.
- It does not include production Zstd compression.
- It does not include a real HTTP range client backend.
- It does not include language bindings beyond C++.
- It does not yet provide LAZ export, production E57 image/spherical-record
  coverage, a production PDAL pipeline, GeoTIFF, GeoPackage, IFC, or COPC
  adapters. OPX 0.7.0-dev includes foundation-level LAS, XYZ/TXT/CSV, PTS,
  PTX, PLY, optional LASzip-backed LAZ import, optional libE57Format-backed
  E57 Cartesian scan import with public fixture verification, and the
  `opx-converter` Alpha workflow.
- It does not evaluate coordinate transformations or geoid corrections.
- It does not yet evaluate covariance propagation, geodetic adjustment quality,
  or scanner-native observation models.

## Compatibility Expectations

The preview favors safe validation over permissive parsing. Unknown required
features, unknown required block types, unsupported flags, and unsupported
payload versions fail validation. Unknown optional blocks are preserved by the
Dataset rewrite path so future-compatible data is not silently discarded.

The project version is `0.1.0`, while the current container and payload binary
versions are documented separately in `docs/file_format_versioning.md`.

## Feedback Requested

- Is the block model expressive enough for point clouds, imagery, vectors,
  survey control, grids, and metadata without forcing unrelated systems into a
  single rigid schema?
- Are the Dataset and PointBatch APIs simple enough for application developers?
- Are the validation failures clear enough for tool authors?
- Does the RootDirectory and unknown optional block preservation model meet
  forward-compatibility expectations?
- Are the cloud layout recommendations useful for range-readable deployments?
- Which external format integrations should be prioritized after the container
  foundation stabilizes?
