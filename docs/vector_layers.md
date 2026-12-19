# OPX Vector Layers

VectorLayer blocks store GIS, BIM, and survey vector features without adding
external GIS dependencies. The first implementation focuses on stable binary
storage and validation, not vector spatial indexing.

## Geometry Types

Supported layer geometry types are:

- `LineString`
- `Polygon`
- `MultiLineString`
- `MultiPolygon`
- `TextLabel`

Coordinates are signed 64-bit integer X, Y, and Z values in the OPX
coordinate model. Dataset CRS is inherited by default. A layer may provide
`crs_override` text when its coordinates intentionally use a different CRS.

VectorLayer blocks do not yet reference separated transformation records.
Future versions should allow vector layers or features to reference shared
local project, plant/facility, engineering, Helmert, grid-based, or transform
chain records while preserving the current CRS override behavior.

## Features

Each feature stores:

- `feature_id`
- geometry parts, each with a point count and `int64[3]` points
- optional text for `TextLabel`
- per-feature attributes using `MetadataValue`
- linked PointTile UUIDs
- linked Image UUIDs

LineString features require at least two points. Polygon rings require at
least four points and must be closed. TextLabel features require non-empty text
and exactly one anchor point.

## Metadata And Attributes

Layer-level metadata and feature attributes use the same JSON-like
`MetadataValue` model as the OPX Metadata block:

- string
- int64
- uint64
- float64
- bool
- null

Keys must be non-empty and unique within the layer metadata list or within a
single feature attribute list.

## Links

Vector features may link to PointTile and Image blocks by UUID. These links are
stable across dataset rewrites because OPX rewrite support preserves block
UUIDs. When the RootDirectory is available, validation checks that linked UUIDs
resolve to existing block descriptors.

## CLI

`opx-create-sample --with-vector` writes a sample LineString layer. When used
with `--with-point-tile` and `--with-image`, the sample feature links to those
blocks by UUID.

`opx-info` prints vector layer count, layer name, geometry type, feature count,
and whether a CRS override is present.

See [transformations.md](transformations.md) for the planned shared transform
model.
