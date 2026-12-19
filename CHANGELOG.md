# Changelog

All notable OPX project changes are tracked here.

## 0.8.0-dev - Project interoperability

- Define a versioned Extension profile for scan caches, BIM and Surface
  assets, linked IFC data and recoverable workspace state.
- Add the C++ project reader, `opx-project-info`, Python packer and verifier,
  and generated interoperability tests.
- Display project scenes and inspect component properties in the viewer.
- Retain the OPX 1.0 header and existing PointTile layout.

## 0.7.0-dev - Interactive Viewer Foundation

### Added

- Started the interactive WebGPU viewer milestone with tile scheduling,
  point inspection, measurement, clipping, layer controls, navigation
  shortcuts, screenshot export, and richer metadata/attribute panels.
- Added viewer-side tests and documentation for local large-dataset testing
  workflows without adding new OPX import formats or changing the binary
  container layout.
- Packed resident viewer colors as RGBA8 and upload resident positions directly,
  reducing CPU memory and transient WebGPU upload copies for large point sets.
- Limited progressive-preview tile compaction to actual preview intervals so
  large full-visible loads no longer rescan the sparse request array per tile.
- Reused validated PointTile bounds for resident-cloud framing instead of
  recomputing the same extrema with six comparisons per decoded point.
- Reused decoded PointTiles across camera-driven visibility refreshes with a
  stride-aware bounded LRU cache and live hit/miss/eviction diagnostics.
- Skipped resident point-array reconstruction and WebGPU buffer replacement
  when a camera refresh resolves to the unchanged decoded Tile selection.
- Added interaction-time GPU point sampling so orbit, pan, zoom, and fly
  navigation stay responsive on integrated graphics before automatically
  returning to full resident density after motion stops.
- Replaced per-point Canvas 2D commands in the software fallback with a
  buffered raster pass and a smaller interaction budget, improving orbit,
  pan, and zoom responsiveness when WebGPU acceleration is unavailable.
- Cached resident-cloud height and attribute ranges so repeated render-mode
  changes do not rescan every loaded point before updating GPU colors.
- Added packed height-ramp lookup colors and reduced repeated grayscale packing;
  the large-file smoke now reports per-mode recolor timings for regression work.
- Capped the Canvas software fallback at 1x device resolution to avoid
  quadratic framebuffer costs on high-DPI integrated-graphics systems.
- Made software point clipping and projection allocation-free inside the hot
  render loop, reducing CPU and garbage-collection overhead during navigation.
- Added a desktop smoke command that opens a real generated OPX fixture through
  the native range reader and verifies loaded point-cloud status.
- Made large-dataset Overview selection camera-aware: half of the bounded Tile
  budget preserves project-wide coverage while the remaining half refreshes
  from visible nearby Tiles after navigation settles.
- Added a Linux viewer CI job that generates an OPX fixture and runs TypeScript,
  production build, parser smoke, and Playwright checks on every change.
- Batched fixed-width binary PLY vertex reads into 1 MiB chunks instead of
  issuing one stream read per property, reducing import overhead on dense PLY
  datasets while preserving explicit endian conversion.
- Removed defensive copies of every browser-side binary stream read. PointTile
  parsing now uses checked, read-only views over each range buffer before
  decoding, reducing transient memory traffic during large local-file loads.
- Reused aligned uncompressed PointTile streams as typed views for full-detail
  loads, and limited color-range scans to the active render mode. Packed RGB
  and classification lookup paths reduce CPU work during initial upload and
  render-mode changes.
- Added bounded per-tile sampling headroom to the decoded viewer cache so a
  spatial overview at the point-budget boundary is reused without range rereads.
- Recognize the COPC profile VLR in the LAS/LAZ metadata layer and report a
  precise unsupported-COPC diagnostic for point formats 6-10.
- Reduce high-DPI canvas resolution to 1x while the camera is moving, then
  restore up to 2x after input settles for smoother integrated-GPU navigation.

### Changed

- Hardened converter preset verification with end-to-end Archive, Exchange,
  and Viewer policy checks over generated OPX files.
- Aligned converter and layout-checker overview diagnostics with the Viewer's
  128 MiB first-paint payload budget, including selected payload byte counts.
- Removed a redundant copy for uncompressed PointTile streams and added a
  checked native little-endian fast path for decoded integer positions.
- Hardened converter publication so OPX output is written and optionally
  validated as a same-directory staged file before atomically replacing the
  requested destination. Failed conversions preserve existing output files.
- Added a validated staged-PointTile input path to DatasetBuilder so
  out-of-core importers can assemble OPX directories, indexes, and LOD without
  retaining the full source point set in memory.
- Changed uncompressed LAS import to bounded staged PointTile batches. Memory
  now scales with the configured chunk/tile budget instead of the total LAS
  point count, while preserving existing LAS metadata and attribute mapping.
- Changed DatasetBuilder IntegrityBlock generation to hash staged PointTiles
  incrementally while copying them. Archive builds no longer retain every tile
  payload in memory, and CRC32 uses a lookup-table implementation.
- Migrated streamed E57 output assembly to the shared staged DatasetBuilder.
  E57 Archive conversions can now emit IntegrityBlocks with bounded memory
  instead of disabling integrity generation.
- Changed the LASzip LAZ adapter to serialize bounded point batches directly
  into staged PointTiles. LAZ import memory now scales with `--chunk-size`
  instead of the source point count.
- Changed large XYZ/CSV, PTS, PTX, and ASCII/binary PLY imports to parse into
  bounded source-order PointTile batches. Their resident point memory now
  scales with the configured chunk/tile budget instead of total input size.
- Replaced stream-based text tokenization with allocation-aware scanning and
  locale-independent numeric conversion. A one-million-point release benchmark
  more than doubled generic CSV conversion throughput on the development host.
- Coalesced generic spatial-staging point fields into one explicit
  little-endian record write and two bounded reads. A one-million-point
  attributed CSV regression improved by about 10% with byte-identical OPX
  output.
- Reused non-owning token views across XYZ/CSV, PTS, PTX, and ASCII PLY rows
  and limited tabular preflight tokenization to header detection. The same
  one-million-point end-to-end CSV benchmark fell from about 12.9 to 4.1
  seconds while preserving point counts and output bytes.
- Added a shared temporary-storage capacity guard for E57, LAS, LAZ, and large
  generic imports so insufficient staging disks fail before payload decoding.
- Added bounded external spatial-grid staging for large XYZ/CSV, PTS, PTX, and
  PLY viewer/multi-cell imports. Distant source-order records now produce
  independently queryable local PointTiles while the one-cell fast path remains
  available.
- Limited the generic spatial bounds pass to position decoding and deferred
  attribute decoding/reporting to the staging pass. A release A/B benchmark of
  the one-million-point viewer preset improved median conversion time from
  about 2.13 to 1.82 seconds with byte-identical output size.
- Extended the bounded external spatial-grid staging path to LAS and
  LASzip-backed LAZ imports. The shared raw-record stager preserves supported
  standard fields and Extra Bytes without retaining the complete decoded cloud.
- Made uncompressed LAS spatial staging copy validated source records into
  bounded cell buffers without decoding and re-encoding every standard field.
  A one-million-point LAS Format 3 regression improved from about 0.90 to
  0.64 seconds with byte-identical OPX output and unchanged bounded memory.
- Replaced ordered per-point bucket lookups in LAS and E57 spatial staging with
  pre-sized hash buckets while retaining ordered final cell materialization.
- Added cooperative cancellation across generic, LAS, LAZ, E57, staged tile
  assembly, and the Windows converter GUI. Cancelled jobs discard partial
  output without replacing an existing destination.
- Rejected converter input/output and input/staged-output path collisions before
  touching the staging file, preserving source datasets when paths are entered
  incorrectly.
- Saturated converter chunk-memory and batch point-count diagnostics at the
  `uint64` limit instead of allowing extreme option values to wrap.
- Added bounded batch progress updates for spatial text/PLY, LAS, and LAZ
  imports so long conversions remain observable without per-point report I/O.
- Reduced large E57 spatial-staging overhead with a bounded 64-handle LRU file
  cache and 64 KiB per-cell stream buffers.
- Replaced per-field E57 spatial staging stream calls and repeated per-point
  schema searches with one explicit little-endian fixed-record write/read.
- Batched E57 fixed records into contiguous per-bucket writes and per-tile
  reads.
- Select lossless Int32 tile-local position deltas in DatasetBuilder and E57
  output whenever complete tile bounds fit, with automatic Int64 fallback.
- Report Int32/Int64 tile counts, raw position-stream bytes, and savings against
  an all-Int64 baseline in `opx-benchmark` for storage-width regression checks.
- Transpose staged E57 spatial records directly into PointTile SOA streams,
  removing the intermediate `BuildPoint` reconstruction.
- Compile tabular and PLY property layouts once instead of searching column
  names and updating report sets for every point, and pass success-only numeric
  diagnostics as non-owning views. A one-million-point CSV release A/B
  benchmark improved median end-to-end conversion from about 1.70 to 1.34
  seconds with byte-identical OPX output and comparable peak memory.
- Removed redundant E57 PointTile pre-serialization; staged tiles are now
  prepared once while writing instead of once for sizing and again for output.
- Added bounded 64 KiB stream buffers to spatial-cell staging reads and writes
  for E57, LAS/LAZ, and generic point-cloud imports.
- Added a release-check stress workflow that generates and converts 100,000
  attributed CSV points through forced spatial staging, LOD generation,
  validation, and deterministic report assertions.
- Added converter phase timings for source import/write, output analysis,
  validation, and atomic commit so large-dataset bottlenecks can be diagnosed
  from CLI and JSON reports.
- Rate-limited incremental JSON report rewrites while preserving every
  in-process progress callback, avoiding excessive diagnostic I/O with small
  chunks on very large imports.
- Made the PDAL-disabled nested configure smoke test inherit the active CMake
  generator, compiler, and build tool after cleaning its scratch directory.

## 0.6.0-dev - Large Dataset Streaming Foundation

### Added

- Added converter progress callbacks for preflight, scan discovery, chunk
  import, tile staging, layout writing, validation, and completion phases.
- Added `--max-memory-mb`, `--temp-dir`, and documented `--resume-report`
  diagnostics for large conversion jobs.
- Added incremental converter report writing so failed large imports preserve
  detected format, chunk size, memory estimates, and current progress.
- Added a viewer-compatible `viewer` preset policy that uses cloud layout,
  adaptive octree tiling, LOD, and uncompressed PointTile attribute streams by
  default.
- Added `opx-check-layout --profile viewer` for viewer-ready layout checks.
- Added `opx-benchmark` for open/query/tile-stream timing diagnostics.
- Added browser-side OPX range reading and lazy PointTile payload loading in
  the WebGPU viewer.
- Added viewer cache budget and LOD mode controls plus resident/evicted tile
  diagnostics.
- Added release smoke coverage for viewer preset conversion, viewer-ready
  layout checks, and benchmark JSON output.
- Added large-container architecture and compression strategy documentation,
  plus benchmark/layout diagnostics for large block payloads, PointTile payload
  totals, viewer memory estimates, and viewer compression compatibility.

### Notes

- Use `opx-converter --preset viewer` before opening large datasets in the
  viewer.
- Browser ZSTD decoding is still not included; request viewer ZSTD only with
  explicit `--viewer-compression zstd` for future-compatible experiments.
- E57 and LAZ conversion remain optional dependency-backed paths.
- Full out-of-core conversion, partial rewrite, multi-part datasets, and
  external payload references remain planned non-breaking work.

## 0.5.0-dev - Converter Alpha

### Added

- Added `opx-converter`, the first end-user OPX application for converting
  real-world point cloud datasets into OPX.
- Added single-file conversion, directory batch conversion, optional recursive
  traversal, validation, JSON job reports, and batch summary reports.
- Added converter presets for `archive`, `viewer`, and `exchange` workflows.
- Added converter options for point-tile compression, fixed-grid or adaptive
  octree tiling, octree limits, LOD generation, and local/cloud layout.
- Added inspect mode for point cloud inputs without writing OPX output.
- Added release smoke coverage for LAS conversion, PTS conversion, batch
  conversion, inspect mode, and optional E57 fixture conversion.

### Notes

- The converter is now the recommended workflow before viewer development.
- Viewer-oriented ZSTD compression still requires `OPX_ENABLE_ZSTD=ON`.
- E57 and LAZ conversion remain optional dependency-backed paths.

## 0.4.1 - E57 Import Hardening

### Added

- Added real fixture verification support for libE57Format-backed E57 imports,
  including `opx-info` and report JSON checks.
- Added optional `OPX_E57_EXPECTED_POINTS` and `OPX_E57_EXPECTED_SCANS` CTest
  assertions for dependency-backed E57 fixture validation.
- Expanded E57 import reports with scan count, imported scan count, image
  count, per-scan declared point counts, pose count, coordinate source, and
  skipped E57 field summaries.
- Imported E57 row and column indices as OPX custom `row_index` and
  `column_index` attributes when present.

### Fixed

- Forced binary CRT file mode before libE57Format reads on Windows so valid
  compressed vector pages containing Ctrl-Z bytes are not treated as text EOF.
- Made spherical-only E57 scans fail gracefully with a warning and metadata
  preservation instead of reporting them as malformed Cartesian scans.

### Not Yet Included

- E57 image payload extraction.
- Spherical-to-Cartesian E57 point conversion.
- Full E57 grouping, line, and sensor-native record semantics.

## 0.4.0 - Import Interoperability Milestone

### Added

- Added a unified point cloud import framework with format detection,
  deterministic JSON import reports, and the `opx-import-pointcloud` CLI.
- Added dependency-free text point cloud imports for XYZ/TXT/CSV style files
  with whitespace, comma, semicolon, and tab delimiters, optional headers,
  configurable columns, RGB, intensity, classification, GPS time, and malformed
  row warnings.
- Added PTS import for common scan-count blocks, including XYZ-only, XYZ/I,
  XYZ/I/RGB, and multiple scan blocks with scan count metadata.
- Added PTX import foundation for registered scanner position, axes, transform
  metadata, grid dimensions, and invalid zero-point skipping.
- Added PLY vertex import foundation for ASCII, binary little-endian, and
  binary big-endian files with XYZ, RGB, intensity, normals, and
  classification properties.
- Added optional libE57Format-backed E57 import behind `OPX_ENABLE_E57=OFF`.
  The importer reads Cartesian scan points, colors, intensity, timestamps,
  scanner pose metadata, and scan summaries when libE57Format development files
  are available.
- Added optional LAZ import backend integration behind `OPX_ENABLE_LAZ=OFF`.
  CMake probes laz-perf first and LASzip second; the current compiled adapter
  uses the LASzip C API when LASzip development files are available.
- Documented the LAZ backend verification workflow and added optional
  `OPX_LAZ_TEST_FILE` and `OPX_E57_TEST_FILE` CTest hooks.
- Verified the LASzip-backed LAZ path with a small real fixture during the
  0.4.0 finalization pass.
- Added COPC strategy documentation for mapping future COPC ingestion onto OPX
  SpatialIndex and cloud-layout structures.
- Added release smoke coverage for XYZ, CSV, PTS, PTX, ASCII PLY, binary PLY,
  E57 detection/error handling, LAZ unsupported detection, and optional
  dependency-backed fixture imports.

### Not Yet Included

- LAZ compression/export and laz-perf-backed decoding.
- Full E57 image extraction and advanced E57 record coverage.
- COPC import.
- Production-scale import benchmarks and broad real-world fixture coverage.

## 0.3.0-dev - Internal Development

### Added

- Added optional `GeodeticMetadata` top-level blocks for vertical datum, geoid
  model, coordinate epoch, deflection-of-the-vertical, and geodetic provenance
  records.
- Added optional `Quality` blocks for dataset, point tile, survey, transform,
  and station quality metadata using scalar, diagonal, 3x3, and 6x6 covariance
  encodings.
- Added optional `SensorObservation` blocks for spherical angle/range and
  sensor-native observation streams with explicit per-stream compression
  descriptors.
- Added Dataset parsing and rewrite support for GeodeticMetadata, Quality, and
  SensorObservation blocks.
- Added CLI sample generation, `opx-info` summaries, and `opx-validate`
  payload checks for the new 0.3.0 block families.
- Added CTest coverage for the new block roundtrips, validation failures,
  truncation behavior, public headers, and release smoke sample validation.

### Not Yet Included

- Segmented scan storage.
- 3D Gaussian splatting payloads.
- Full PDAL reader/writer implementation.
- LAZ compression.
- Full transformation graph evaluation.
- Domain-specific geodetic adjustment or covariance propagation.

## 0.2.0 - Internal Milestone

### Added

- Began LAS interoperability with a dependency-free LAS 1.2 reader and writer.
- Added support for uncompressed LAS point formats 0, 1, 2, and 3 on read.
- Added LAS 1.2 writing for point formats 0 and 3.
- Added `opx-import-las` and `opx-export-las` CLI tools.
- Added LAS validation helpers for signature, version, point format, record
  length, point-data offset, LAZ/compressed point-data rejection, and
  truncation.
- Added LAS 1.2 VLR read/write support with preservation of unknown VLR
  payloads through the LAS API.
- Added minimal LAS GeoTIFF CRS metadata parsing for projected, geographic, and
  vertical EPSG keys plus citation strings.
- Added OPX CRS mapping on LAS import and minimal GeoTIFF CRS VLR writing on
  LAS export when an OPX CRS EPSG code is available.
- Added LAS WKT CRS VLR record `2112` read/write support with raw WKT
  preservation in the OPX CRS block and minimal EPSG authority-code detection.
- Added richer LAS public-header metadata preservation in OPX MetadataBlock and
  reuse of preserved LAS system/generating software fields on export.
- Added `opx-import-las --prefer-wkt-crs` and
  `opx-export-las --write-wkt-vlr` CLI flags.
- Added practical LAS Extra Bytes VLR parsing for common numeric scalar and
  2/3 component descriptors.
- Added import of supported LAS Extra Bytes as OPX custom point attributes,
  with descriptor summaries, scale/offset/no-data slots, and warnings stored
  in MetadataBlock.
- Added optional LAS Extra Bytes export for supported custom OPX attributes
  through `opx-export-las --write-extra-bytes`.
- Added deterministic JSON conversion reports for `opx-import-las` and
  `opx-export-las` through `--report`.
- Added stricter LAS roundtrip fidelity coverage for point formats 0, 1, 2,
  and 3, Extra Bytes, WKT VLRs, and GeoTIFF EPSG CRS metadata.
- Improved LAS CLI diagnostics for point counts, point format selection, CRS
  detection/export mode, skipped attributes, and warnings.
- Added negative coverage for malformed point-data offsets, point counts that
  exceed available bytes, unsupported point formats, and corrupted VLR lengths.
- Added interoperability status and LAS roundtrip guarantee documentation for
  the 0.2.0 internal milestone.
- Added release smoke coverage for LAS import, OPX validation, LAS export,
  LAS re-read, and report JSON generation.
- Added optional Zstandard PointTile stream compression behind
  `OPX_ENABLE_ZSTD=ON`, with clear unsupported behavior when disabled.
- Added `opx-create-sample --compress-zstd` and
  `opx-build-synthetic --compress-zstd` for attribute-stream compression in
  ZSTD-enabled builds.
- Added LAS 1.4 extended public-header parsing for point-count and EVLR offset
  metadata.
- Added LAS 1.4 EVLR read/write support through the LAS API, including WKT
  EVLR CRS import/export for legacy point formats.
- Added `opx-export-las --las-version 1.2|1.4` to opt into LAS 1.4 header
  output while keeping LAS 1.2 as the default.
- Added clear unsupported handling for LAS 1.4 point formats 6-10.
- Added roadmap documentation for validator expansion, geodetic metadata,
  separated transformations, sensor-native point storage, segmented scan
  storage, and issue-like technical TODOs.
- Expanded OPX naming to Open Project Exchange to better reflect the broader
  project scope.
- Added TransformBlock foundation for matrix, quaternion-translation, Helmert
  7-parameter, local-engineering, station-pose, and sensor-pose records.
- Added optional IntegrityBlock with built-in CRC32 payload checksums and
  rewrite regeneration.
- Added validation severities so warnings and info do not fail otherwise valid
  OPX files.
- Finalized package naming for the internal `0.2.0` milestone.

### Not Yet Included

- LAZ compression.
- LAS 1.4 point formats 6-10.
- LAS 1.4 waveform payload parsing.
- Full GeoTIFF, WKT, or PROJ-backed CRS interpretation.
- Complete LAS Extra Bytes edge-case coverage.
- Production PDAL or libLAS integration.
- Geodetic validation profiles, full transformation graph evaluation,
  sensor-native point payloads, segmented scan blocks, and production checksum
  policy profiles.

## 0.1.0 - Developer Preview

### Added

- C++20 static library with public headers under `include/opx`.
- Superblock, RootDirectory, BlockDescriptor, and explicit little-endian binary IO.
- Validation for magic values, versions, offsets, feature flags, block ranges, alignment, and truncation.
- CRS block with survey-grade integer coordinate model and rational scales.
- Typed Metadata block with JSON-like key/value entries.
- PointTile payloads with tile-local SOA streams and AttributeSchema support.
- SpatialIndex tile index with integer bounding-box queries.
- Fixed-grid and adaptive-octree DatasetBuilder modes.
- Dataset reader, PointBatch query API, LOD query options, and point counting.
- Image, VectorLayer, Survey, Grid, LodSummary, and RawBlock preservation support.
- Compression framework with `None` and built-in `RleUInt8` codecs.
- RangeReader, FileRangeReader, RangeCache, CachedRangeReader, CloudOptimized layout checks, and HTTP reader stub.
- Dependency-free Web API JSON export helpers.
- CLI tools for creation, validation, inspection, querying, point dumps, rewriting, range reads, layout checks, and Web API export.
- CMake install/export support for `find_package(OPX CONFIG REQUIRED)`.
- CPack ZIP/TGZ archive generation.
- C++ examples and developer documentation.
- CTest unit, package-consumer, CLI, and release smoke coverage.

### Known Limitations

- Zstd and production compression codecs were not implemented in 0.1.0.
- HTTP range reading has an interface and disabled-by-default stub, but no production backend.
- No Python, C#, Rust, or JavaScript bindings are included.
- No PDAL, LAS, LAZ, E57, GeoTIFF, GeoPackage, or other external import/export adapters are included.
- Coordinate transformation evaluation is stored as metadata only.
- Image bytes are stored but not decoded or encoded.
- Vector layers do not yet have their own spatial index.
- Performance has not been benchmarked at production-scale point-cloud sizes.
