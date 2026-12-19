# OPX Roadmap

## 0.8.0-dev baseline

The [optional project profile](docsys_project.md) stores two recoverable state
slots and a ZIP64 asset archive in OPX Extension blocks. Python packs and
verifies the profile. C++ reads it and the standalone viewer displays cached
points, meshes and linked component properties. Existing native PointTile
files keep their layout. The following targets describe planned work.

## Next milestones

1. **Interoperability and safe updates.** Add a native writer and cross-check
   Python and C++ round trips with synthetic mixed scenes. Require recovery
   after interrupted state updates, preservation of unknown fields and a
   clear error for broken element references or mismatched IFC digests.
2. **Large mixed scenes.** Stream tiles and mesh levels of detail under a
   shared memory budget. Verify bounded reads, cancellation and stable
   component selection while switching detail levels on local and HTTP sources.
3. **Coordinate fidelity.** Associate scans, surfaces and BIM models with
   explicit units, CRS, transformation direction and provenance. Test shared
   control points across import, rendering and export at large coordinates.
4. **Portable exchange.** Specify vendor-independent identifiers for components,
   typed property values, views and annotations. Publish conformance cases
   using generated data, including absent links and duplicate local IDs.

Keep new payloads optional and independently versioned. Test older readers
against each addition before proposing it for the base container.

## Completed Foundation

- Repository scaffold, CMake build, install/export packaging, CPack archives,
  and GitHub-ready project metadata.
- Public C++20 API with self-contained headers.
- Endian-safe, field-by-field little-endian binary IO.
- Superblock, RootDirectory, BlockDescriptor, feature flags, and unknown
  optional block preservation.
- CRS block and survey-grade Cartesian integer coordinate model.
- Metadata, Image, VectorLayer, Survey, Grid, SpatialIndex, LodSummary,
  AttributeSchema, and PointTile payloads.
- GeodeticMetadata, Quality, and SensorObservation block foundations for
  vertical datum/geoid provenance, covariance metadata, and raw observation
  stream preservation.
- Fixed-grid and adaptive-octree DatasetBuilder modes.
- Dataset reader, PointBatch query API, range reader, range cache, and
  CloudOptimized layout checks.
- Compression framework with `None`, `RleUInt8`, and optional `Zstd`.
- LAS 1.2 interoperability plus LAS 1.4 header/EVLR foundation.
- Unified point cloud import for LAS, XYZ/TXT/CSV, PTS, PTX, and ASCII/binary PLY,
  optional LASzip-backed LAZ import, and optional libE57Format-backed Cartesian
  E57 scan import with richer reports and fixture count assertions.
- `opx-converter` Alpha for single-file conversion, batch conversion,
  recursive folder conversion, inspect mode, presets, validation, and JSON
  job reports.
- WebGPU Interactive Viewer foundation for local OPX file inspection, native
  point cloud rendering, tile scheduling, diagnostics, screenshots,
  bounding-box visualization, picking, measurements, clipping, layer controls,
  and camera shortcuts.
- Optional PDAL plugin skeleton and dimension mapping layer.
- `opx-info`, `opx-validate`, `opx_release_check`, and release smoke tests.

## High Priority

- Harden `opx-converter` on larger mixed-format project folders, resumable
  reports, richer cancel behavior, and larger viewer-ready outputs.
- Add true resumable conversion with persisted job state, completed tile
  manifests, retryable chunk stages, and safe cleanup of partial outputs.
- Define a multi-part OPX dataset model for projects that exceed comfortable
  single-file size or need independent delivery of heavy payload groups.
- Define external payload references for optional blocks while preserving the
  current self-contained single-file profile.
- Add append-only metadata updates and partial rewrite so large OPX files do
  not require full-copy rewrites for small metadata changes.
- Harden the Interactive Viewer with precise frustum culling, screen-space LOD
  selection, background range loading, browser ZSTD support, GPU picking, and
  larger OPX datasets.
- Expand validator coverage beyond structural checks into optional validation
  profiles for geodetic, survey, and cloud-streaming workflows.
- Harden GeodeticMetadataBlock, QualityBlock, and SensorObservationBlock into
  optional validation profiles for vertical datum, geoid model name/version,
  interpolation method, vertical CRS, coordinate epoch, covariance, and
  coordinate quality workflows.
- Add separated transformation records that can be referenced by PointTiles,
  Images, VectorLayers, scan setups, sensor observations, and future scene
  graph or mesh blocks.
- Define 7-parameter Helmert transformation metadata with units, conventions,
  epoch, direction, and optional covariance.
- Add explicit transformation references while keeping current GridBlock
  `TransformationDefinition` records valid.
- Design a checksum strategy for block payloads, point streams, manifests, and
  unknown optional block rewrite behavior.
- Add tile-level checksums for PointTiles and future mesh tiles, preferably
  with independently verifiable compressed chunks.

## Medium Priority

- Design non-breaking point representation tags for `cartesian`, `spherical`,
  and `sensor_native` storage.
- Add conventions for station covariance, point covariance, observation
  uncertainty, residual statistics, and adjustment metadata.
- Add vertical deflection metadata and grid conventions.
- Enrich survey and CRS consistency checks while keeping generic metadata
  optional.
- Continue LAS interoperability toward LAS 1.4 point formats 6-10, LAZ export,
  laz-perf-backed decoding, COPC, and richer CRS metadata once dependency
  choices are clear.
- Expand E57 coverage beyond Cartesian scan import into images, spherical or
  sensor-native records, grouping metadata, and broader real-world fixture
  coverage.
- Harden generic text, PTS, PTX, and ASCII/binary PLY import on larger real-world
  files.
- Define mesh tile compression, mesh LOD, and out-of-core mesh import/export
  before adding production mesh viewer workflows.
- Design COPC import against OPX SpatialIndex, RangeReader, and CloudOptimized
  layout conventions.
- Replace the disabled-by-default PDAL skeleton with production
  `readers.opx` and `writers.opx` in a PDAL development environment.

## Strategic Research

- Prototype optional 3D Gaussian Splatting tiles with spatial bounds, units,
  covariance, opacity and appearance coefficients. Compare range access and
  level-of-detail transitions with a reference renderer. Keep measured points
  distinguishable from reconstructed appearance.
- Explore exchange of georeferenced GIS features and BIM identifiers while
  retaining original coordinate and attribute provenance.
- Projection-based segmented scan storage for scanner-native rows, columns,
  range images, scanlines, and camera projection footprints.
- Concurrent read/write and partial update models for large scan production.
- Viewer partial loading based on SpatialIndex, range reads, LOD summaries,
  and projection segments.
- Advanced photo-to-point-cloud and photo-to-mesh projection workflows.
- Production HTTP range client, retry policy, authentication, and hosted Web
  API examples.
- Extension registry and governance model.

## Deferred Or Out Of Scope For The Preview

- Stable 1.0 binary compatibility promise.
- Full coordinate transformation evaluation.
- Production-scale performance benchmarks.
- Required-by-default external dependencies.
- Encryption and access-control semantics.

See also:

- [validator.md](validator.md)
- [geodetic_metadata.md](geodetic_metadata.md)
- [uncertainty.md](uncertainty.md)
- [transformations.md](transformations.md)
- [sensor_native_storage.md](sensor_native_storage.md)
- [segmented_scan_storage.md](segmented_scan_storage.md)
- [planned_issues.md](planned_issues.md)
