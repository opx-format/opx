# Known Limitations

OPX `0.8.0-dev` defines a broad foundation, point cloud import expansion, LAS
interoperability, E57 import hardening, the first Converter Alpha workflow, and
initial geodetic/sensor-native metadata foundations, but several production
pieces are intentionally deferred.

- The project profile uses a read-only native API and a Python writer.
  The WebGL 2 viewer loads geometry in memory. It does not derive geometry
  from raw IFC or RVT files or refine Surface detail adaptively.
- ZSTD compression is optional and disabled by default. Builds without
  `OPX_ENABLE_ZSTD=ON` can identify ZSTD stream descriptors but cannot validate
  or load ZSTD-compressed point data. The browser viewer does not decode ZSTD
  in 0.7.0-dev; use `opx-converter --preset viewer` without explicit viewer
  ZSTD compression.
- No real HTTP backend yet. `HttpRangeReader` exists as an optional stub and
  throws clearly when HTTP support is disabled.
- No Python, C#, Rust, JavaScript, or other language bindings yet.
- LAS support covers uncompressed LAS 1.2 plus a LAS 1.4 header/EVLR
  foundation for legacy point formats. LAZ import is optional and uses the
  LASzip adapter when built with `OPX_ENABLE_LAZ=ON`; the 0.4.0 finalization
  pass verified that path with a small real fixture. The LAZ compatibility path
  decodes directly into bounded staged PointTiles. LAZ export, laz-perf-backed
  decoding, LAS 1.4
  point formats 6-10, waveform data, and full CRS interpretation are not
  implemented yet.
- PDAL integration is a disabled-by-default skeleton only; production
  `readers.opx` and `writers.opx` behavior is not implemented yet.
- E57 import is optional through libE57Format and disabled by default. The
  backend imports Cartesian scans, core point attributes, row/column indices,
  scan pose, and scan metadata, and has public fixture verification hooks.
  Image extraction, spherical-to-Cartesian conversion, advanced grouping
  semantics, and broad real-world fixture coverage are not complete yet.
- XYZ/TXT/CSV, PTS, PTX, and ASCII/binary PLY imports are foundations, not mature
  replacements for dedicated conversion libraries. Large viewer/multi-cell
  imports now use bounded external spatial-grid staging, but this is not yet a
  full external Morton sort or adaptive octree construction pass.
- `opx-converter` is an Alpha application. It is the recommended conversion
  workflow before viewer use. Large E57 import supports chunking, but
  mixed-format production folders and
  resumable conversion still need broader hardening.
- No COPC, GeoTIFF raster, GeoPackage, IFC, or other production external
  adapters yet.
- Generated LAS and CSV tests cover local conversions. Throughput and memory
  use depend on the input, storage and hardware.
- Very large container support uses 64-bit offsets and sizes, but some
  workflows are still not fully out-of-core. Small DatasetBuilder jobs group
  source points in memory, large point-cloud adapters supply staged PointTiles,
  and `opx-rewrite` writes a full replacement file. E57, LAS, LASzip-backed
  LAZ, and large generic point-cloud imports use staged PointTiles, and
  DatasetBuilder hashes those payloads with bounded memory when integrity is
  requested.
- Multi-part OPX datasets, external heavy payload references, append-only
  metadata updates, partial rewrite, and resumable conversion are planned but
  not implemented yet.
- No full coordinate transformation graph evaluation yet. Grid transformation
  metadata and TransformBlock records are stored and structurally validated.
- TransformBlock is a foundation for matrix, Helmert, local-engineering,
  station-pose, and sensor-pose records; project-wide transform application is
  not implemented yet.
- GeodeticMetadataBlock, QualityBlock, and SensorObservationBlock are present,
  but domain-specific adjustment, covariance propagation, geodetic profile
  rules, and scanner-native point-tile replacement are not implemented yet.
- `opx-validate` currently performs structural and known-payload validation.
  It does not yet evaluate CRS transformations, geoid applicability, survey
  network adjustment quality, or domain-specific metadata profiles.
- PointTile coordinates are currently Cartesian integer X/Y/Z deltas.
  SensorObservationBlock can preserve raw observables beside tiles, but future
  `spherical` and `sensor_native` PointTile representations are still planned
  as non-breaking additions.
- No projection-based segmented scan storage yet. Large scanner-native
  row/column, scanline, range-image, and photo-projection segment models are
  strategic roadmap items.
- IntegrityBlock provides CRC32 payload checksums, but stronger cryptographic
  integrity profiles are not defined yet.
- No vector spatial index yet.
- No image decoding, transcoding, or thumbnail generation.
- No authentication, authorization, or web server runtime.
- No extension registry or governance model beyond unknown optional block
  preservation.
- The binary format is versioned, but compatibility policy may tighten before
  a stable 1.0 release.
