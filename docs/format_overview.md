# Format Overview

OPX (Open Project Exchange) is a block-based geospatial and reality capture
project container. The current implementation is the foundation layer, not the
final complete format.

## High-Level Architecture

Every OPX file starts with a fixed Superblock at byte offset 0. The Superblock
points to a RootDirectory, and the RootDirectory lists typed top-level block
payloads by block type, version, offset, size, flags, and UUID.

Readers use the RootDirectory rather than hardcoded section offsets. Unknown
optional blocks are preserved as raw payloads by the Dataset reader and rewrite
path. Unknown required blocks fail validation.

## Block Model

Implemented top-level block categories include:

- CRS
- Metadata
- SpatialIndex
- PointTile
- LodSummary
- Image
- VectorLayer
- ControlPoints / Survey
- Grid
- Transform
- Integrity
- GeodeticMetadata
- Quality
- SensorObservation
- unknown optional RawBlock preservation

All binary fields are serialized explicitly in little-endian order. OPX never
serializes C++ structs with raw memory dumps.

## Spatial Index

The first SpatialIndex block is a tile index. It stores integer 3D bounding
boxes and references PointTile blocks by UUID and byte range. Queries perform
integer bounding-box intersection over node descriptors.

Adaptive-octree builder mode currently serializes leaf nodes only. Internal
hierarchy nodes and full hybrid spatial organization are deferred.

## Point Tiles

PointTile payloads store tile-local point data in struct-of-arrays streams:

- X, Y, and Z position delta streams
- one stream per attribute component
- optional stream-level compression descriptors

Position deltas may be int32 or int64. Attribute schemas describe scalar type,
component count, unit, scale, offset, and optional no-data metadata.

The current coordinate representation is Cartesian. Future payload versions may
add non-breaking `spherical` and `sensor_native` representations while keeping
Cartesian SpatialIndex bounds available for existing readers.

SensorObservation blocks can already preserve raw or corrected angle/range,
row/column, timestamp, intensity, and instrument correction streams beside
Cartesian PointTiles. They are companion observation payloads, not a
replacement PointTile representation.

## CRS And Precision Model

OPX stores survey-grade coordinates using integer origins, integer deltas, and
rational scales:

```text
real_coordinate = crs_origin + tile_origin + integer_delta * scale
scale = numerator / denominator
```

This lets OPX represent UTM-like coordinates with micrometer precision without
depending on floating-point storage for point positions.

## Compatibility Model

Compatibility rules in this draft are conservative:

- fixed structures remain 8-byte aligned
- unknown Superblock feature flags fail validation
- unsupported payload flags fail validation
- unknown optional top-level blocks are preserved
- unknown required top-level blocks fail validation
- future features should prefer new optional blocks over mutating existing
  fixed layouts

## Cloud And Web Readiness

The CloudOptimized layout profile keeps discovery blocks before heavy payloads
and keeps PointTile payloads independently range-readable. `RangeReader`,
`FileRangeReader`, and `CachedRangeReader` provide the local abstraction layer
for future cloud transports.

The Web API JSON helpers expose deterministic summary responses over the
Dataset model. They are response builders only; HTTP routing and server
behavior are deferred.

## Import And Conversion Model

The import layer converts LAS, XYZ/TXT/CSV, PTS, PTX, and ASCII/binary PLY
sources into normal OPX DatasetBuilder output. LAZ can use the optional LASzip
backend when `OPX_ENABLE_LAZ=ON`; E57 can use the optional libE57Format backend
when `OPX_ENABLE_E57=ON` for Cartesian scan data, scan pose metadata,
row/column indices, and core point attributes. Import reports are deterministic
JSON files that record detected format, point count, scan counts, attributes,
warnings, CRS status, and dependency status.

The 0.6.0-dev Converter Alpha wraps that import layer with single-file
conversion, directory batch conversion, inspection, validation, presets,
compression and tiling policy, LOD generation, local/cloud layout selection,
and JSON job reports. It is tooling around the existing OPX binary model, not
a separate payload format.

## Validation And Roadmap

`opx-validate` is the current structural validator for OPX containers and
known payloads. Future validation profiles should add geodetic metadata,
transformation-reference, checksum, sensor-observation, and survey-quality
checks without making
generic optional metadata mandatory. See [validator.md](validator.md) and
[roadmap.md](roadmap.md).
