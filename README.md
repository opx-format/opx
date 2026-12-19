# OPX

OPX (Open Project Exchange) is an open, spatially indexed, multi-resolution
reality capture project container for point clouds, imagery, vector data, GIS
attributes, control points, grids, coordinate reference data, transformations,
streaming structures, metadata, and optional BIM and mesh assets.

The project is a C++20 reference implementation and draft container format. It
is designed around explicit binary layouts, little-endian field-by-field IO,
8-byte alignment, validation-first readers, and forward-compatible preservation
of unknown optional blocks.

## Current Status

OPX `0.8.0-dev` adds an experimental [project profile](docs/docsys_project.md)
for exchanging scan caches, surface meshes, Revit element properties, IFC
sources and saved review state. Open a project in the standalone viewer and
click a triangle to inspect the linked component. Use `opx-project-info`
for native inspection and the Python reference tool for packing.

The C++20 library and converter retain the existing PointTile workflow.
The project version advances independently of the OPX 1.0 container header.
The draft does not yet guarantee stable binary compatibility.

Implemented foundation:

- Superblock, RootDirectory, BlockDescriptor, and endian-safe binary IO
- CRS block with survey-grade integer coordinate model
- Metadata, Image, VectorLayer, Survey, Grid, LodSummary, and RawBlock support
- TransformBlock records for matrix, Helmert, local-engineering, station-pose,
  and sensor-pose foundations
- IntegrityBlock records with built-in CRC32 payload checksums
- GeodeticMetadataBlock records for vertical datum, geoid model, coordinate
  epoch, and deflection-of-the-vertical provenance
- QualityBlock records for scalar, diagonal, 3x3, and 6x6 covariance metadata
- SensorObservationBlock streams for angle/range and sensor-native observation
  payload foundations
- AttributeSchema and PointTile payloads using tile-local struct-of-arrays
- SpatialIndex tile index with integer bounding-box queries
- DatasetBuilder with fixed-grid and adaptive-octree tiling
- Dataset and PointBatch high-level read/query APIs
- RangeReader, FileRangeReader, range cache, and cloud-layout checks
- Compression framework with `None`, `RleUInt8`, and optional `Zstd`
- Dependency-free Web API JSON export helpers
- LAS 1.2 interoperability plus LAS 1.4 header/EVLR foundation
- Unified point cloud import foundation for LAS, XYZ/TXT/CSV, PTS, PTX, and
  ASCII/binary PLY, with optional LAZ import through LASzip and optional E57
  import through libE57Format
- `opx-converter` Alpha for single-file conversion, batch conversion, recursive
  folder conversion, inspection, validation, presets, and JSON reports
- WebGPU Interactive Viewer under `viewer/` for local OPX file inspection,
  point cloud rendering, tile scheduling, picking, measurements, clipping,
  Playwright screenshots, and diagnostics
- Optional PDAL plugin skeleton and dimension mapping layer
- CMake install/export support and CPack ZIP/TGZ packaging

Optional integrations are disabled by default:

- `OPX_ENABLE_ZSTD=OFF`
- `OPX_ENABLE_PDAL=OFF`
- `OPX_ENABLE_E57=OFF`
- `OPX_ENABLE_LAZ=OFF`

## Quick Start

Build and test:

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

Create and inspect a synthetic OPX dataset:

```sh
cmake --build build --target opx-build-synthetic
cmake --build build --target opx-validate
cmake --build build --target opx-info

build/opx-build-synthetic --output samples/synthetic.opx --points 1000 --tiles-per-axis 4 --with-classification --with-intensity --with-rgb --with-lod
build/opx-validate samples/synthetic.opx
build/opx-info samples/synthetic.opx
```

Import and export an uncompressed LAS file:

```sh
build/opx-import-las input.las output.opx --chunk-size 250000 --max-memory-mb 2048 --report import.json
build/opx-validate output.opx
build/opx-export-las output.opx roundtrip.las --report export.json
```

Import a generic point cloud file:

```sh
build/opx-import-pointcloud input.xyz output.opx --format auto --report import.json
build/opx-import-pointcloud input.csv output.opx --has-header --delimiter comma --columns x,y,z,intensity,red,green,blue
```

Use the Converter Alpha for the recommended end-user workflow:

```sh
build/opx-converter scan.e57 scan.opx --preset exchange --validate --report scan-report.json
build/opx-converter large-scan.e57 large-scan.opx --preset viewer --chunk-size 250000 --max-memory-mb 2048 --validate --report large-scan.json
build/opx-converter scans/ opx-output/ --recursive --preset archive --validate
build/opx-converter --inspect scan.las --summary
```

E57 conversion uses bounded chunked import when `OPX_ENABLE_E57=ON`. LAS, LAZ,
XYZ/CSV, PTS, PTX, and PLY also use bounded staged PointTile batches for large
inputs. Reduce `--chunk-size` for very large datasets or memory-constrained
machines.
Reports are updated incrementally during long conversions.

Check viewer readiness and benchmark basic range/tile streaming:

```sh
build/opx-check-layout --profile viewer large-scan.opx
build/opx-benchmark --stream-tiles 16 --json benchmark.json large-scan.opx
```

Open converted OPX files in the Interactive Viewer:

```sh
cd viewer
npm install
npm run dev
```

The viewer is OPX-only. It does not import LAS, LAZ, E57, PLY, PTS, PTX, XYZ,
or CSV directly; use `opx-converter` first.

On Windows with a multi-config generator, add `--config Debug` or
`--config Release` to build commands and `-C Debug` or `-C Release` to CTest.

## Build From Source

Requirements:

- CMake 3.20 or newer
- C++20 compiler
- CTest
- Git for development workflows

Default build:

```sh
cmake -S . -B build -DOPX_ENABLE_ZSTD=OFF -DOPX_ENABLE_PDAL=OFF
cmake --build build
ctest --test-dir build --output-on-failure
```

Useful CMake options:

| Option | Default | Notes |
| --- | --- | --- |
| `BUILD_TESTING` | `ON` | Standard CTest switch |
| `OPX_BUILD_TESTS` | `BUILD_TESTING` | Build OPX tests |
| `OPX_BUILD_TOOLS` | `ON` | Build CLI tools |
| `OPX_BUILD_EXAMPLES` | `OFF` | Build C++ examples |
| `OPX_ENABLE_ZSTD` | `OFF` | Optional Zstandard support; requires Zstandard development files |
| `OPX_ENABLE_PDAL` | `OFF` | Optional PDAL plugin skeleton; requires PDAL development files |
| `OPX_ENABLE_HTTP` | `OFF` | Reserved HTTP RangeReader backend switch |
| `OPX_ENABLE_E57` | `OFF` | Optional E57 import backend; requires libE57Format development files |
| `OPX_ENABLE_LAZ` | `OFF` | Optional LAZ import backend; requires laz-perf or LASzip development files, with the current adapter using LASzip when available |
| `OPX_E57_TEST_FILE` | empty | Optional `.e57` fixture path for dependency-backed E57 verification CTests |
| `OPX_E57_EXPECTED_POINTS` | empty | Optional expected point count assertion for `OPX_E57_TEST_FILE` |
| `OPX_E57_EXPECTED_SCANS` | empty | Optional expected scan count assertion for `OPX_E57_TEST_FILE` |
| `OPX_LAZ_TEST_FILE` | empty | Optional `.laz` fixture path for dependency-backed LAZ verification CTests |

Install and consume from another CMake project:

```sh
cmake --install build --prefix install/opx
```

```cmake
find_package(OPX CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE OPX::opx)
```

Create source/binary packages:

```sh
cmake --build build --target package
```

## CLI Tools

| Tool | Purpose |
| --- | --- |
| `opx-create-sample` | Write minimal and feature-rich sample OPX files |
| `opx-build-synthetic` | Build deterministic synthetic point datasets |
| `opx-info` | Print OPX file structure and block summaries |
| `opx-validate` | Validate OPX container and known block payloads |
| `opx-query-box` | Query SpatialIndex tiles by integer bounding box |
| `opx-dump-points` | Dump exact queried points and selected attributes |
| `opx-check-layout` | Check local/cloud layout recommendations |
| `opx-fetch-ranges` | Exercise local byte-range reads and cache behavior |
| `opx-export-webapi` | Export deterministic JSON API response files |
| `opx-rewrite` | Rewrite OPX while preserving unknown optional blocks |
| `opx-import-las` | Import uncompressed LAS into OPX |
| `opx-export-las` | Export OPX point data to uncompressed LAS |
| `opx-import-pointcloud` | Import LAS, XYZ/TXT/CSV, PTS, PTX, ASCII/binary PLY, and optional LAZ/E57 into OPX |
| `opx-converter` | End-user conversion app for single files, folders, inspection, presets, validation, and reports |
| `opx-benchmark` | Dataset open/query/tile streaming timing diagnostics |

LAS export supports `--las-version 1.2|1.4`. LAS 1.2 remains the default.

`opx-converter` is the recommended workflow before opening data in the OPX
Interactive Viewer. It wraps the point cloud import facade and DatasetBuilder so
production-style options such as `--preset viewer`, `--tiling octree`,
`--with-lod`, `--layout cloud`, and `--report` live behind one command. The
current browser viewer does not support ZSTD streams, so use
`--compression none` or `--compression rle` for viewer test files unless
ZSTD support is added to the viewer build later.

## Interactive Viewer

The `viewer/` project is a static Vite/TypeScript WebGPU app. It loads local
`.opx` files through the browser File API, parses container summaries and
PointTile payloads, renders point clouds with RGB, intensity, classification,
height, and scalar attribute color modes, and exposes performance/spatial-index
diagnostics, layer visibility, picking, measurement, clipping, camera
shortcuts, and PNG screenshot export.

```sh
cd viewer
npm install
npm run typecheck
npm run build
npm run test
npm run dev
```

See [docs/viewer_alpha.md](docs/viewer_alpha.md) for browser requirements,
[docs/viewer_interaction.md](docs/viewer_interaction.md) for interaction
features, and [docs/viewer_real_dataset_testing.md](docs/viewer_real_dataset_testing.md)
for the large real-dataset workflow.

## Interoperability

Current interoperability focus:

- LAS 1.2 uncompressed read support for point formats 0, 1, 2, and 3
- LAS 1.2 write support for point formats 0 and 3
- LAS VLR preservation through the LAS API
- Minimal GeoTIFF CRS key parsing/writing without PROJ/GDAL
- WKT CRS VLR and LAS 1.4 WKT EVLR storage
- Practical LAS Extra Bytes subset mapped to OPX custom attributes
- Deterministic JSON import/export reports
- LAS 1.4 extended header and EVLR foundation for legacy point formats
- Unified import CLI for LAS, XYZ/TXT/CSV, PTS, PTX, and ASCII/binary PLY
- Optional LASzip-backed LAZ import, verified with a small dependency-backed
  fixture during the 0.4.0 finalization pass
- Optional libE57Format-backed E57 import for Cartesian scans, colors,
  intensity, timestamps, row/column indices, scan pose application, scan
  metadata, and dependency-backed fixture verification
- Converter Alpha workflows for single-file, batch, recursive, inspect-only,
  and report-generating conversions

Not implemented yet:

- LAZ compression
- LAZ export
- Full E57 image extraction, spherical conversion, and advanced record coverage
- COPC import
- LAS 1.4 point formats 6-10
- LAS waveform payload parsing
- Full CRS evaluation through PROJ/GDAL
- Raster GeoTIFF, GeoPackage, general IFC geometry import, or COPC adapters
- Production PDAL reader/writer implementation
- Full transformation graph evaluation
- Segmented scan storage and production sensor-native point-tile replacement

See [docs/interoperability_status.md](docs/interoperability_status.md) and
[docs/las_interop.md](docs/las_interop.md).

## Roadmap

The [roadmap](docs/roadmap.md) prioritizes interoperable project writing,
bounded streaming of mixed point and mesh data, and explicit coordinate
transforms. Longer-term work covers sensor-native scans, GIS exchange and
an optional 3D Gaussian Splatting representation.

Non-goals for the current preview include a stable 1.0 binary compatibility
promise, production-scale benchmarks, and full coordinate transformation
evaluation.

## Documentation

- [Project profile and reference tools](docs/docsys_project.md)
- [docs/specification.md](docs/specification.md)
- [docs/binary_layout.md](docs/binary_layout.md)
- [docs/format_overview.md](docs/format_overview.md)
- [docs/api_overview.md](docs/api_overview.md)
- [docs/getting_started.md](docs/getting_started.md)
- [docs/validator.md](docs/validator.md)
- [docs/transform_block.md](docs/transform_block.md)
- [docs/integrity.md](docs/integrity.md)
- [docs/geodetic_metadata.md](docs/geodetic_metadata.md)
- [docs/uncertainty.md](docs/uncertainty.md)
- [docs/transformations.md](docs/transformations.md)
- [docs/sensor_native_storage.md](docs/sensor_native_storage.md)
- [docs/segmented_scan_storage.md](docs/segmented_scan_storage.md)
- [docs/pointcloud_import.md](docs/pointcloud_import.md)
- [docs/converter.md](docs/converter.md)
- [docs/converter_presets.md](docs/converter_presets.md)
- [docs/converter_reports.md](docs/converter_reports.md)
- [docs/converter_gui_packaging.md](docs/converter_gui_packaging.md)
- [docs/viewer_alpha.md](docs/viewer_alpha.md)
- [docs/xyz_import.md](docs/xyz_import.md)
- [docs/pts_import.md](docs/pts_import.md)
- [docs/ptx_import.md](docs/ptx_import.md)
- [docs/ply_import.md](docs/ply_import.md)
- [docs/e57_import.md](docs/e57_import.md)
- [docs/laz_interop.md](docs/laz_interop.md)
- [docs/laz_backend_verification.md](docs/laz_backend_verification.md)
- [docs/copc_strategy.md](docs/copc_strategy.md)
- [docs/planned_issues.md](docs/planned_issues.md)
- [docs/known_limitations.md](docs/known_limitations.md)
- [CHANGELOG.md](CHANGELOG.md)

## Contributing

Issues and pull requests are welcome. Please read
[CONTRIBUTING.md](CONTRIBUTING.md), follow the existing C++20 style, keep
public headers self-contained, and add focused CTest coverage for behavior
changes.

For format changes, open a format proposal issue before implementation. OPX
binary layouts should remain explicit, endian-safe, and forward-compatible.

Security-sensitive parser issues should follow [SECURITY.md](SECURITY.md).

## License

OPX is released under the MIT License. See [LICENSE](LICENSE).
