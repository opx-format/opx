# API Overview

OPX exposes a single C++20 library target, `OPX::opx`, and a convenience
umbrella header:

```cpp
#include <opx/opx.hpp>
```

## Dataset

`opx::Dataset` is the high-level reader. It opens an OPX file from a path or
`RangeReader`, reads lightweight discovery blocks, indexes PointTile
descriptors by UUID and byte range, and keeps PointTile payloads lazy until
requested.

Common methods:

- `superblock()`
- `root_directory()`
- `metadata()`
- `crs()`
- `spatial_index()`
- `geodetic_metadata_blocks()`
- `quality_blocks()`
- `sensor_observation_blocks()`
- `point_tile_blocks()`
- `query_tiles(Box3i)`
- `query_points(Box3i, QueryOptions)`
- `count_points(Box3i, QueryOptions)`

## DatasetBuilder

`opx::DatasetBuilder` writes complete OPX files from in-memory point batches
or from complete PointTile payloads staged by an out-of-core importer. It
supports fixed-grid tiling by default and adaptive-octree tiling through
`DatasetBuilderOptions::tiling_mode`.

Input points use integer coordinates through `BuildPoint`, or world
coordinates through `BuildWorldPoint` and the configured `CoordinateModel`.
`make_point_tile_for_points()` creates a bounded PointTile payload from one
batch. `add_staged_point_tile()` transfers a serialized payload to the builder;
the payload is verified, indexed, copied into the final container, and then
removed. Importers can therefore retain only one tile-sized point batch while
reusing the normal directory, SpatialIndex, LOD, metadata, and integrity
assembly path.

## Point Cloud Import

`opx::detect_pointcloud_format`, `opx::import_pointcloud_to_opx`, and
`opx::write_import_report_json` provide a high-level import facade for LAS,
XYZ/TXT/CSV, PTS, PTX, and ASCII/binary PLY. LAZ is optional through
`OPX_ENABLE_LAZ=ON` and LASzip. E57 is optional through `OPX_ENABLE_E57=ON`
and libE57Format.

## Converter

`opx::ConverterOptions`, `opx::ConverterJobReport`, and
`opx::ConverterBatchReport` power the `opx-converter` application. The
converter API wraps the point cloud import facade and DatasetBuilder settings
for single-file conversion, directory batch conversion, inspection, validation,
presets, and deterministic JSON reports:

- `inspect_pointcloud_file(path, options)`
- `convert_pointcloud_file(input, output, options)`
- `convert_pointcloud_directory(input_dir, output_dir, options)`
- `write_converter_report_json(report, path)`

Presets are represented by `ConverterPreset::Archive`,
`ConverterPreset::Viewer`, and `ConverterPreset::Exchange`.

## Interactive Viewer Foundation

The `viewer/` directory contains a separate Vite/TypeScript WebGPU application.
It is not a C++ API target and is not built by default. The viewer consumes OPX
files produced by `opx-converter` or the C++ tools, then parses Superblock,
RootDirectory, Metadata, CRS, SpatialIndex, and PointTile payloads in the
browser. The 0.7.0-dev interactive foundation also includes Playwright browser
checks, diagnostic panels, drag/drop loading, tile scheduling, layer toggles,
point picking, measurements, clipping, camera shortcuts, screenshot export, and
bounding-box visualization.

## PointBatch

`opx::PointBatch` is a decoded point view/value object returned by
`Dataset::query_points`. It stores absolute integer X/Y/Z arrays, tile origin,
schema, and typed accessors for common scalar attributes:

- `attribute_uint8(name)`
- `attribute_uint16(name)`
- `attribute_float64(name)`

## MetadataBlock

`opx::MetadataBlock` stores JSON-like key/value metadata without requiring a
JSON dependency. Supported value types are string, int64, uint64, float64,
bool, and null. Keys use dot-separated namespaces such as `project.name` and
`software.version`.

## ImageBlock

`opx::ImageBlock` stores image metadata and raw encoded bytes. It supports
panorama, perspective, and ortho image summaries, with pose, perspective
intrinsics, ortho georeferencing, and optional PointTile UUID links.

## VectorLayerBlock

`opx::VectorLayerBlock` stores GIS/BIM/survey vector features. Supported
geometry types include LineString, Polygon, MultiLineString, MultiPolygon, and
TextLabel. Feature attributes use `MetadataValue`.

## SurveyBlock

`opx::SurveyBlock` stores survey networks: control points, scan setups, and
observations with residuals and sigma values. Control point, setup, and
observation IDs are stable within the block.

## GridBlock

`opx::GridBlock` stores geoid, horizontal shift, vertical shift, combined
transformation, and scalar grids plus transformation definitions that reference
grid IDs. OPX stores these definitions but does not yet evaluate coordinate
transformations.

## GeodeticMetadataBlock

`opx::GeodeticMetadataBlock` stores vertical datum, geoid model, coordinate
epoch, deflection-of-the-vertical, and geodetic provenance records. Records
can be scoped to the dataset, a station, or a transform id.

## QualityBlock

`opx::QualityBlock` stores scalar, diagonal, 3x3, and 6x6 covariance metadata
for datasets, point tiles, survey records, transforms, and stations. It is a
storage and validation foundation, not an adjustment engine.

## SensorObservationBlock

`opx::SensorObservationBlock` stores optional angle/range and sensor-native
observation streams beside Cartesian PointTiles. Streams use explicit scalar
types, rational scale/offset metadata, and the existing compression descriptor
model.

## Streaming And RangeReader

`opx::RangeReader` is the byte-range abstraction used by Dataset. The default
path overload uses `FileRangeReader`. `CachedRangeReader` can wrap any reader
with an in-memory LRU byte-range cache. `HttpRangeReader` is a public stub
unless OPX is built later with a real HTTP backend.

## Web API Helpers

`opx/web_api.hpp` provides deterministic JSON response builders over Dataset:

- `build_dataset_info_json`
- `build_tiles_json`
- `build_attributes_schema_json`
- `build_images_json`
- `build_vectors_json`
- `build_control_points_json`
- `build_grids_json`
- `build_metadata_json`

These helpers define response bodies only. They do not implement a web server
or HTTP routing.
