# OPX Architecture

OPX (Open Project Exchange) is implemented as a portable C++20 core library
and command-line tool set for inspecting, validating, and generating project
container files. The current implementation is deliberately small even though
the format scope now spans point clouds, imagery, vectors, survey data, grids,
transformations, metadata, and streaming structures.

## Library

The `opx` static library exposes:

- `OpxSuperblock`, the public fixed header struct
- `BlockType`, `BlockDescriptor`, and `RootDirectory`
- `CrsBlock`, `CoordinateModel`, `IntVector3`, and `RationalScale`
- `MetadataBlock`, `MetadataValue`, and typed metadata accessors
- `ImageBlock`, image pose, perspective intrinsics, and ortho georeferencing
- `VectorLayerBlock`, vector features, layer metadata, and UUID links
- `SurveyBlock`, control points, scan setups, and survey observations
- `GridBlock`, grid definitions, transformation definitions, and metadata
- `SpatialIndex` and `SpatialNodeDescriptor`
- `CompressionCodec`, `CompressionDescriptor`, and byte compression helpers
- `LodSummaryBlock`, `LodSummary`, `QueryOptions`, and `LodMode`
- `AttributeSchema`, `AttributeDescriptor`, and `AttributeType`
- `PointTile`, `PointTileHeader`, and SOA point stream helpers
- `PointBatch` decoded point batches
- `DatasetBuilder`, `DatasetBuilderOptions`, `TilingMode`, `BuildPoint`, and
  staged PointTile payload input for bounded-memory importers
- `Dataset`, `DatasetError`, `RawBlock`, and `Box3i`
- `RangeReader`, `FileRangeReader`, `RangeCache`, `CachedRangeReader`,
  `HttpRangeReader`, `LayoutProfile`, and CloudLayoutReport
- `WebApiOptions` and deterministic JSON response builders
- `ConverterOptions`, `ConverterJobReport`, `ConverterBatchReport`, and
  high-level conversion workflow helpers
- Endian-safe binary IO helpers under `opx::io`
- Superblock, RootDirectory, Metadata, Image, VectorLayer, Survey, Grid, CRS,
  SpatialIndex, LodSummary, AttributeSchema, and PointTile read/write helpers
- Validation types and functions

The implementation writes each field explicitly. This avoids compiler packing,
host endianness, and alignment differences from becoming part of the file
format.

## Packaging

OPX installs a conventional CMake package. Downstream projects use
`find_package(OPX CONFIG REQUIRED)` and link `OPX::opx`. Installed package
files live under `lib/cmake/OPX`, public headers under `include/opx`, and CLI
tools under `bin` when `OPX_BUILD_TOOLS` is enabled.

## Examples

The `examples/` directory contains small programs for common developer flows:
creating a synthetic file, reading a Dataset, querying points, exporting Web
API JSON, and rewriting while preserving unknown optional blocks. They build
when `OPX_BUILD_EXAMPLES=ON`.

## Tools

`opx-info` reads and validates the Superblock, then prints the currently known
Superblock, RootDirectory, Metadata, Image, VectorLayer, Survey, Grid, CRS,
SpatialIndex, LodSummary, and PointTile summary fields.

`opx-validate` reads the Superblock, RootDirectory, Metadata block, Image
block, VectorLayer block, Survey block, Grid block, CRS block, SpatialIndex
block, LodSummary block, and PointTile payloads and reports validation errors.
Its current scope and planned geodetic/profile expansion are documented in
[validator.md](validator.md).

`opx-create-sample` writes a minimal OPX file with a Superblock,
RootDirectory, CRS block, and Metadata block for smoke tests and examples.
With `--with-point-tile`, it also writes one SpatialIndex block and one
PointTile block. With `--with-image`, it writes a small fake
encoded perspective Image block, linked to the PointTile when one is present.
With `--with-vector`, it writes a sample LineString VectorLayer linked to the
PointTile and Image when those blocks are present.
With `--with-survey`, it writes a sample Survey block with two control points,
one scan setup, and two observations.
With `--with-grid`, it writes a small GeoidHeightGrid and one transformation
definition that references it.
With `--compress-rle`, it writes the sample PointTile classification stream
with the built-in RLE UInt8 codec.
With `--with-lod`, it writes an optional LodSummary block for the sample
PointTile.

`opx-build-synthetic` uses the in-memory `DatasetBuilder` to create a
deterministic point dataset. It supports fixed-grid tiling and a first
adaptive-octree leaf tiler. Both modes write complete OPX files with CRS,
SpatialIndex, Metadata, optional LodSummary, and one PointTile block for each
generated leaf tile. The default layout is LocalOptimized; `--layout cloud`
places CRS, Metadata, SpatialIndex, and LOD summaries before heavy payloads.

`opx-check-layout` reads a file through the range-reader path and reports
block order plus CloudOptimized layout recommendations.

`opx-query-box` opens a file with the high-level `Dataset` reader, queries the
SpatialIndex by integer box, reports matching tile counts, can request
full/coarse/adaptive LOD modes, and can optionally load matching PointTile
payloads to count actual points. With `--cache-bytes`, it wraps file reads in
the in-memory range cache and prints cache statistics.

`opx-fetch-ranges` reads explicit byte ranges from a local OPX file. It is a
small diagnostic tool for validating range-reader and cache behavior.

`opx-export-webapi` opens a Dataset and writes JSON summaries for future web
service endpoints: dataset info, tiles, attribute schemas, images, vector
layers, control points, grids, and metadata. It is file-export tooling only,
not a web server.

`opx-dump-points` queries exact points through `Dataset::query_points` and
prints CSV-like rows with integer X, Y, Z positions and selected standard
attributes. It supports the same LOD query options as `opx-query-box`.

`opx-rewrite` rebuilds a file through the Dataset rewrite API. It reserializes
known supported blocks, preserves unknown optional block payloads byte-for-byte,
keeps block UUIDs, and validates the rewritten output.

`opx-import-pointcloud` imports LAS, XYZ/TXT/CSV, PTS, PTX, ASCII/binary PLY,
and optional LAZ/E57 sources into normal DatasetBuilder output. It remains the
low-level import CLI for parser and report testing.

`opx-converter` is the first conversion-focused end-user application. It wraps the point cloud
import facade, DatasetBuilder options, presets, validation, batch conversion,
inspection, and JSON reports in one workflow. It is the recommended conversion
path before opening datasets in the Interactive Viewer.
The 0.7.0-dev line builds on progress callbacks, incremental reports, memory/temp
guardrails, and viewer-ready preset policy for large dataset workflows.

The `viewer/` project is a separate static Vite/TypeScript application. It is
not required by the C++ library build. It loads OPX files only through the
browser File API, parses lightweight container summaries, reads PointTile
payload ranges lazily, and renders point clouds through native WebGPU. The
interactive foundation adds Playwright screenshots, drag/drop loading,
tile scheduling, picking, measurement, clipping, bounding-box visualization,
performance diagnostics, cache diagnostics, and spatial-index/LOD debug panels.

## Future Components

Future milestones are expected to add stored internal octree hierarchy nodes,
adaptive multiresolution hierarchy building, richer metadata conventions,
vector spatial indexing, coordinate transformation evaluation, production
compression codecs, richer viewer streaming, and optional feature extensions.
Those structures should follow the same principles used by the existing
blocks: little-endian fields, explicit padding, and validation before use.
