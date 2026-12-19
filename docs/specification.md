# OPX Specification Draft

OPX (Open Project Exchange) is an open, spatially indexed, multi-resolution
geospatial and reality capture project container. It is intended to hold point
clouds, imagery, vector data, GIS attributes, control points, grids,
transformations, metadata, streaming structures, and future extension data in
one coherent binary container.

This draft defines only the foundation:

- A fixed Superblock at byte offset 0
- A root block directory referenced by the Superblock
- Typed top-level block descriptors
- CRS storage and a rational integer coordinate model
- A typed Metadata block for JSON-like key/value metadata
- A first Image block for encoded panorama, perspective, and ortho images
- A first VectorLayer block for GIS/BIM/survey vector features
- A first Survey block for control points, scan setups, and observations
- A first Grid block for geoid, shift, and transformation grid metadata
- A first TransformBlock for reusable transform and pose records
- A first IntegrityBlock for optional CRC32 payload checksums
- A first GeodeticMetadataBlock for vertical datum, geoid model, coordinate
  epoch, and deflection-of-the-vertical provenance
- A first QualityBlock for scalar, diagonal, 3x3, and 6x6 covariance metadata
- A first SensorObservationBlock for angle/range and sensor-native observation
  streams
- A first SpatialIndex block that locates point tiles by integer bbox
- Attribute schemas for typed per-point fields
- A first point tile payload using tile-local SOA streams
- A first stream compression framework with `None`, test RLE UInt8, and
  optional ZSTD codecs
- A first optional LodSummary block for deterministic per-tile samples
- A first fixed-grid dataset builder that composes complete OPX files
- A byte-range reader abstraction, range cache, and first cloud layout profile
- A first dependency-free Web API JSON response skeleton
- A first high-level Dataset reader and query API
- A high-level PointBatch decoded point view
- RawBlock preservation for unknown optional top-level blocks
- A first LAS 1.2 interoperability layer with VLR preservation and minimal
  GeoTIFF EPSG CRS metadata mapping
- A first unified point cloud import API for LAS, XYZ/TXT/CSV, PTS, PTX, and
  ASCII/binary PLY conversion into OPX DatasetBuilder output
- A first OPX Converter Alpha application that wraps import, DatasetBuilder
  policy, validation, inspection, presets, and JSON reports without adding a
  new binary payload type
- Little-endian integer encoding
- 8-byte alignment for fixed binary structures
- Explicit validation for versioning, file length, offsets, and feature flags

The current line is OPX 0.8.0-dev after the internal 0.3.0 milestone, tagged
v0.1.0 developer preview, 0.4.0 import interoperability milestone, 0.4.1 E57
import hardening pass, Converter Alpha start, and Interactive Viewer
foundation. It is still a pre-1.0 implementation, but it now includes the
first end-user conversion and viewer workflows.
The [experimental project profile](docsys_project.md) uses three optional
Extension descriptors. It leaves the superblock version and core block
layouts unchanged.

The implementation uses C++20 and has no external runtime dependencies by
default.

The following areas are intentionally not defined yet:

- Required-by-default production compression dependencies
- Stored internal octree or voxel hierarchy nodes
- Adaptive LOD hierarchy construction beyond per-tile summaries
- Production HTTP range transport, retry policy, and authentication
- Real web server routing and authentication
- Vector spatial indexing
- Coordinate transformation graph evaluation
- Segmented scan storage and 3D Gaussian splatting payloads
- Production PointTile replacement for spherical or sensor-native coordinates
- Projection-based segmented scan storage
- Payload checksum manifests
- LAZ export and broader LAZ backend coverage beyond the optional LASzip import
  path
- Full E57 image extraction, spherical/sensor-native point records, and broad
  real-world E57 fixture coverage beyond current public Cartesian fixture
  checks
- Image decoding or re-encoding
- Extension registry

## Versioning

The initial supported version is OPX 1.0. Readers in this repository reject
unknown major versions and minor versions newer than 1.0 until compatibility
rules are finalized.

## Root Directory

The Superblock field `root_directory_offset` points to a RootDirectory. The
RootDirectory contains an ordered list of typed block descriptors. Each
descriptor stores a block type, block-local version, payload offset, payload
size, flags, and UUID.

Readers preserve unknown optional block types by keeping their raw numeric
`block_type` values. Unknown block types marked required fail validation because
the reader cannot guarantee that the file can be interpreted safely.

Dataset readers expose unknown optional blocks as RawBlock values containing
the original BlockDescriptor and exact payload bytes. Tools that rewrite a file
must preserve those RawBlock payload bytes and UUIDs unless the user explicitly
requests a destructive operation.

## Coordinate Model

OPX stores survey-grade coordinates as integer deltas plus rational scales. The
world coordinate formula for each axis is:

```text
real_coordinate = crs_origin + tile_origin + integer_delta * scale
scale = numerator / denominator
```

`crs_origin` and `tile_origin` are signed 64-bit integer triplets. Point tiles
may use signed 32-bit or 64-bit integer deltas. CRS units define the
meaning of the resulting real coordinate.

The coordinate model requires positive scale numerators and denominators.
Micrometer precision for UTM-like coordinates is represented as `1 / 1000000`
in metre-based CRSs. A 1000 km corridor at micrometer precision requires a
delta range of `1000000000000`, which fits in signed 64-bit storage.

Current PointTile payloads are Cartesian integer-coordinate payloads. Future
payload versions may add non-breaking representation tags such as
`cartesian`, `spherical`, and `sensor_native` for workflows that need raw
scanner angles, ranges, EDM observations, scanline coordinates, or projection
coordinates. Existing SpatialIndex bounds remain Cartesian integer bounds so
current query behavior stays stable.

## CRS Block

The CRS block stores CRS definitions without depending on PROJ at this layer.
It may contain an EPSG code, WKT2 text, PROJJSON text, vertical CRS text, a
local engineering CRS name, an optional coordinate epoch, and the
CoordinateModel.

The CRS block type is `Crs` (`0x0002`). The CRS payload starts with `OPXC` and
version 1.0. Unknown CRS payload flags fail validation.

## Metadata Block

The metadata block type is `Metadata` (`0x000A`). The current payload starts
with `OPXM` and version 1.0. It stores an ordered list of key/value entries
using explicit little-endian fields and padded UTF-8 strings. No external JSON
library or textual JSON parser is required at this layer.

Supported value types are string, signed 64-bit integer, unsigned 64-bit
integer, float64, bool, and null. Nested namespaces are represented by key
naming convention, for example `project.name`, `survey.date`,
`software.name`, and `software.version`.

Metadata validation requires supported version, zero payload flags, non-empty
unique keys, known value types, zero padding bytes, and bounded payload reads.
Duplicate keys are rejected so tools can round-trip metadata without ambiguous
merge semantics.

## Image Block

The image block type is `Image` (`0x0006`). The current payload starts with
`OPXG` and version 1.0. It stores image metadata, optional pose, optional
camera intrinsics, optional orthophoto georeferencing, optional PointTile UUID
links, and raw encoded image bytes.

Supported image types are `Panorama`, `Perspective`, and `Ortho`. Supported
encoding labels are `JPEG`, `PNG`, `WEBP`, `AVIF`, `TIFF`, and `Unknown`.
These labels are metadata only; OPX does not decode, validate, transcode, or
inspect the encoded image bytes in this layer.

Panorama and perspective images require pose. Pose stores integer position in
the OPX coordinate model and a float64 orientation quaternion. Perspective
images also require camera intrinsics: dimensions, focal lengths, principal
point, distortion model text, and float64 distortion parameters. Ortho images
require georeferencing: CRS reference text, integer origin, rational pixel
sizes, and rotation.

Image blocks may link to PointTile blocks by UUID. When a RootDirectory is
available, validation checks that linked PointTile UUIDs exist.

## Vector Layer Block

The vector layer block type is `VectorLayer` (`0x0007`). The current payload
starts with `OPXV` and version 1.0. It stores one logical vector layer with a
layer name, optional CRS override text, layer-level metadata entries, and an
ordered feature list.

Supported geometry types are `LineString`, `Polygon`, `MultiLineString`,
`MultiPolygon`, and `TextLabel`. Coordinates are stored as signed 64-bit
integer X, Y, and Z values in the OPX survey-grade coordinate model. Dataset
CRS is inherited by default; `crs_override` may store layer-specific CRS text
when a layer intentionally differs.

Feature attributes use the same `MetadataValue` value types as the Metadata
block: string, int64, uint64, float64, bool, and null. Layer-level metadata is
stored as Metadata entries inside the VectorLayer payload.

Vector features may link to PointTile and Image blocks by UUID. When a
RootDirectory is available, validation checks that those UUID references exist.
LineString features require at least two points. Polygon and MultiPolygon
rings require at least four points and must be closed. TextLabel features
require non-empty text and exactly one anchor point. This first VectorLayer
draft does not define a vector spatial index.

## Survey Block

The survey block uses the `ControlPoints` block type (`0x0008`). The current
payload starts with `OPXS` and version 1.0. It stores one SurveyNetwork made of
control points, scan setups, and observations.

Control points store a stable id, non-empty name, integer position, per-axis
accuracy values, a point type, and MetadataValue attributes. Supported point
types are `Unknown`, `Control`, `Check`, `Tie`, and `Temporary`.

Scan setups store a stable id, name, integer position, float64 orientation
quaternion, timestamp text, instrument name, serial number, and MetadataValue
attributes. Observations store a stable id, referenced setup id, referenced
target control point id, observed integer position, residual values, sigma
values, and MetadataValue attributes.

Survey validation requires unique control point, scan setup, and observation
ids. Observations must reference existing scan setup and control point ids.
Accuracy and sigma values must be finite and non-negative; residual and
quaternion values must be finite. This draft stores survey networks and
related grid/transformation metadata, but does not evaluate coordinate
transformations.

Survey and geodetic metadata conventions are intentionally still lightweight.
Future validation profiles should define stable keys for control point
quality, observation uncertainty, station covariance, covariance matrices,
adjustment method, residual statistics, and adjustment provenance without
making those fields mandatory for generic readers.

## Geodetic Metadata Block

The geodetic metadata block type is `GeodeticMetadata` (`0x000E`). The current
payload starts with `OPXQ` and version 1.0. It stores optional project-level,
station-level, or transform-level geodetic context such as vertical datum name,
authority/code, geoid model name/version/authority/URI, optional coordinate
epoch, and optional deflection-of-the-vertical values.

This block is descriptive. It complements the CRS and Grid blocks but does not
perform grid interpolation or transform evaluation. Validation checks unique
nonzero record ids, known scopes, non-empty names, finite epoch/deflection
values, zero flags, and valid metadata entries.

## Quality Block

The quality block type is `Quality` (`0x000F`). The current payload starts
with `OPXU` and version 1.0. It stores uncertainty records that can target a
dataset, point tile, control point, scan setup, survey observation, or
transform.

Supported covariance encodings are `None`, `Scalar`, `Diagonal3`, `Matrix3x3`,
and `Matrix6x6`. Records may include a unit string, optional confidence level,
target id or PointTile UUID, and MetadataValue entries. Validation checks
covariance value counts, finite values, non-negative scalar/diagonal entries,
confidence level sanity, and PointTile UUID references when a RootDirectory is
available.

## Sensor Observation Block

The sensor observation block type is `SensorObservation` (`0x0010`). The
current payload starts with `OPXR` and version 1.0. It preserves raw or
corrected observation streams beside Cartesian PointTiles.

Supported representations are `Spherical` and `SensorNative`. Supported stream
kinds include horizontal angle, vertical angle, slope/corrected/raw distance,
intensity, timestamp, row, column, return number, atmospheric correction, EDM
scale correction, and EDM zero-point correction. Stream values are typed as
Float64, UInt8, UInt16, UInt32, or Int32 and use the existing OPX compression
descriptor model.

Spherical blocks require horizontal angle, vertical angle, and slope or
corrected distance streams. This block does not yet define segmented scan
storage or replace Cartesian PointTile coordinates.

## Grid And Transformation Block

The grid block uses the `Grid` block type (`0x0009`). The current payload
starts with `OPXH` and version 1.0. It stores one or more GridDefinition
records followed by zero or more TransformationDefinition records.

Supported grid types are `GeoidHeightGrid`, `HorizontalShiftGrid`,
`VerticalShiftGrid`, `CombinedTransformationGrid`, and `GenericScalarGrid`.
Grid coordinates are anchored by integer origin X, Y, and Z values and
rational X/Y spacing. Grid values are stored as uncompressed float64 values in
row-major, component-interleaved order.

Each grid stores a stable `grid_id`, non-empty name, source CRS text, target
CRS text, unit name, width, height, component count, optional float64 no-data
value, and MetadataValue entries. Transformations store a stable id, non-empty
name, source CRS text, target CRS text, method text, referenced grid ids, and
MetadataValue parameters.

Validation requires supported version, zero Grid payload flags, unique grid
ids, unique transformation ids, non-empty grid names, nonzero spacing
denominators, positive width and height, positive component count, exact value
counts, finite values except for the declared no-data value, and
transformations that reference existing grid ids. This draft stores
transformation definitions only; it does not evaluate geoid, shift, or
combined transformation grids.

Grid metadata is the current place to preserve vertical datum, geoid model
name/version, vertical deflection model notes, interpolation method, source
authority, applicability bounds, and quality metadata. A future separated
transformation block or graph should let PointTiles, Images, VectorLayers,
scan setups, sensor observations, and future scene graph nodes reference
shared 4x4, quaternion-plus-translation, station pose, sensor pose, local
engineering, plant/facility, Helmert, grid-based, and chained transforms.

## Spatial Index

The spatial index block type is `SpatialIndex` (`0x0004`). The first
SpatialIndex payload starts with `OPXI` and version 1.0. It stores a root
integer bounding box and an ordered list of SpatialNodeDescriptor records.

Each node stores a node id, parent id, LOD level, child mask, integer bounding
box, point count, PointTile block UUID, PointTile payload offset, PointTile
payload size, and node flags. This layer stores tile leaves only; it does not
yet serialize internal octree or voxel hierarchy nodes.

The query API performs integer bounding-box intersection over the node list:

```cpp
opx::SpatialIndex index;
auto hits = index.query_box(min_xyz, max_xyz);
```

Validation requires supported version, zero SpatialIndex and node flags, valid
bounding boxes, unique nonzero node ids, and PointTile references that resolve
to existing PointTile block descriptors when the RootDirectory is available.

## LOD Summary Block

The LOD summary block type is `LodSummary` (`0x000B`). The current payload
starts with `OPXL` and version 1.0. It stores optional per-PointTile sample
indices for approximate lower-density reads. Full resolution is always the
PointTile payload itself, so LOD level 0 is not stored in the block.

Each LodSummary record references one PointTile UUID, stores the requested
LOD level, the represented full-resolution point count, and sorted unique
`uint32` sample indices into the referenced PointTile. The first deterministic
builder uses:

- LOD 1: every second point
- LOD 2: every fourth point
- at least one sample for every non-empty tile

Validation requires supported version, zero LodSummary payload flags, existing
PointTile UUID references when a RootDirectory is available, unique LOD levels
per tile, sample indices smaller than the referenced PointTile point count,
and sorted unique sample indices. Truncated LOD payloads fail validation.

## Attribute Schema

Point attributes are described by an embedded AttributeSchema. The schema
stores a `schema_id`, version, and an ordered list of AttributeDescriptor
records. Each descriptor has a non-empty unique name, scalar type,
component_count, unit text, rational scale, integer offset, optional no-data
values, and flags.

Supported attribute scalar types are `Int8`, `UInt8`, `Int16`, `UInt16`,
`Int32`, `UInt32`, `Int64`, `UInt64`, `Float32`, and `Float64`.

Standard attribute names include `intensity`, `classification`,
`return_number`, `number_of_returns`, `gps_time`, `red`, `green`, `blue`,
`normal_x`, `normal_y`, `normal_z`, `scan_id`, `source_id`, `confidence`, and
`semantic_instance_id`.

## Point Tile

The point tile block type is `PointTile` (`0x0005`). The current payload starts
with `OPXT` and version 1.1. Version 1.0 remains readable as the original
raw-stream layout. It embeds one AttributeSchema and stores point data
as struct-of-arrays streams:

- X, Y, and Z position delta streams
- One stream for each attribute component in schema order

Position deltas may be signed 32-bit or signed 64-bit integers. Attribute
streams use the scalar type declared by the schema. Each stream begins on an
8-byte boundary.

PointTile 1.1 writes one CompressionDescriptor per stream before the stream
payloads. Supported codecs are `None`, `RleUInt8`, and optional `Zstd` when OPX
is built with `OPX_ENABLE_ZSTD=ON`. `RleUInt8` is a simple count/value byte run
format and is currently allowed only for one-byte attribute streams such as
`classification`. The current sample and synthetic writers apply ZSTD only to
attribute streams. Coordinate streams remain uncompressed. This draft does not
define encryption, external point streams, validity masks, or LOD generation.

## Compression

The compression framework is intentionally minimal. `CompressionCodec::None`
stores bytes unchanged. `CompressionCodec::RleUInt8` stores byte streams as
`uint8 count` and `uint8 value` pairs, splitting runs longer than 255.
`CompressionCodec::Zstd` stores Zstandard-compressed bytes when optional ZSTD
support is built. Without ZSTD support, the codec id is known but unsupported;
validation and point loading fail clearly for ZSTD-compressed streams.

CompressionDescriptor records store codec, uncompressed size, compressed size,
and flags. Descriptor flags must be zero. Readers validate descriptor sizes and
decompress stream payloads before decoding typed PointTile values.

## Dataset Builder

The first in-memory builder accepts unordered `BuildPoint` batches with
integer coordinates and optional standard attributes: classification,
intensity, red, green, and blue. It also accepts `BuildWorldPoint` inputs and
uses the supplied `CoordinateModel` to convert world coordinates to integer
coordinates.

The default tiler is deterministic and uses a fixed grid:

- Compute the global integer point bounding box.
- Split the bounding box into `tiles_per_axis^3` cells.
- Emit one PointTile block for each non-empty cell.
- Use the cell minimum as the PointTile `tile_origin`.
- Store point positions as tile-local signed 64-bit deltas.
- Build one SpatialNodeDescriptor per PointTile block.
- Use `lod_level = 0`, `parent_node_id = 0`, and `child_mask = 0`.

The adaptive octree tiler recursively splits the root integer bounding box into
eight children until the node point count is within `max_points_per_tile`, the
node reaches `max_octree_depth`, or the bounds cannot be split further. Child
ordering is stable from 0 to 7, with bits selecting high X, high Y, and high Z.
Point ordering inside leaves follows input order through that stable traversal.

Adaptive-octree node ids are deterministic:

```text
root = 1
child = parent * 8 + child_index + 1
```

This first implementation serializes leaf nodes only. For adaptive octree
leaves, `lod_level` is the leaf depth and `child_mask` is zero. A leaf may
exceed `max_points_per_tile` only when maximum depth or unsplittable integer
bounds stop recursion first.

Builder-created files contain a Superblock, RootDirectory, CRS block,
SpatialIndex block, Metadata block, optional LodSummary block, and one or more
PointTile blocks. The builder writes the same field-by-field little-endian
blocks defined elsewhere in this specification. PointTile streams default to
`None` compression.

`LayoutProfile::LocalOptimized` preserves the original builder order:

```text
Superblock
RootDirectory
Crs
SpatialIndex
Metadata
optional LodSummary
PointTiles
```

`LayoutProfile::CloudOptimized` is intended for range-read startup and writes:

```text
Superblock
RootDirectory
Crs
Metadata
SpatialIndex
optional LodSummary
PointTiles
```

Both layouts keep PointTile payloads as independent 8-byte-aligned byte ranges.

## Streaming And Cloud Layout

`RangeReader` is the minimal byte-range abstraction used by the high-level
Dataset reader:

```cpp
virtual std::vector<uint8_t> read_range(uint64_t offset, uint64_t size) = 0;
virtual uint64_t size() const = 0;
```

`FileRangeReader` implements the interface for local files and rejects reads
outside EOF.

`RangeCache` stores exact byte ranges by offset and size using a byte budget
and least-recently-used eviction. `CachedRangeReader` wraps any `RangeReader`
and exposes hit, miss, cached-byte, and entry counts. The cache is a transport
helper; it does not change OPX binary layout or validation semantics.

`HttpRangeReader` is an optional public placeholder. `OPX_ENABLE_HTTP` is off
by default, and the default build has no network dependency. Without a compiled
HTTP backend, constructing `HttpRangeReader` fails with a clear runtime error.

`open_dataset(path)` uses `FileRangeReader` internally. `open_dataset(reader)`
reads the Superblock at offset 0, the RootDirectory range, and known
metadata/index blocks through bounded ranges. The current browser Viewer only
requires CRS, Metadata, and SpatialIndex before PointTile payloads. Optional
LodSummary payloads remain range-readable near the front for LOD-aware clients
but are not part of the browser first-paint startup path. PointTile payloads
remain lazy and are read only by `read_point_tile`, `query_points`, or
`count_points`.

The CloudOptimized layout checker reports file size, RootDirectory offset,
SpatialIndex offset, block order, and whether the file satisfies current
recommendations: RootDirectory near the beginning, SpatialIndex before heavy
payloads, 8-byte-aligned payloads, valid block ranges, and non-empty PointTile
payload ranges.

Future projection-based segmented scan storage should build on the same
range-readable layout model. Projection segments are expected to describe
scanner rows/columns, scanlines, range images, camera projection extents, or
time windows while linking back to PointTile, Image, Survey, Grid, and future
Transformation records. This is strategic roadmap work and is not part of the
current binary layout.

## Web API JSON Contract

The first Web API layer is a deterministic JSON response generator over
`Dataset`. It does not define HTTP routes, a server, authentication, or
network behavior. It exists so future services and browser clients can align on
response shapes before transport choices are made.

The public builders are:

- `build_dataset_info_json`
- `build_tiles_json`
- `build_attributes_schema_json`
- `build_images_json`
- `build_vectors_json`
- `build_control_points_json`
- `build_grids_json`
- `build_metadata_json`

`WebApiOptions` controls pretty printing, UUID fields, and payload offset/size
fields. UUIDs and offsets are included by default so tile responses can act as
future HTTP range-read manifests. `tiles.json` may be filtered by integer
bounding box; other responses are whole-dataset summaries. Metadata entries are
sorted by key where practical, while block-backed arrays preserve file order.

## Dataset Reader

The high-level Dataset reader opens an existing OPX file and keeps the common
top-level structures available through one object:

- Superblock
- RootDirectory
- optional CRS block
- optional Metadata block
- zero or more Image blocks
- zero or more VectorLayer blocks
- zero or more Survey blocks
- zero or more Grid blocks
- zero or more GeodeticMetadata blocks
- zero or more Quality blocks
- zero or more SensorObservation blocks
- zero or more LodSummary blocks
- optional SpatialIndex block
- PointTile block descriptors indexed by UUID and payload range
- unknown optional blocks as RawBlock payloads

`Dataset::query_tiles(Box3i)` runs an integer bounding-box query against the
loaded SpatialIndex and returns matching SpatialNodeDescriptor records. If a
dataset has no SpatialIndex block, query operations fail with `DatasetError`.

`Dataset::read_point_tile(node)` resolves a SpatialNodeDescriptor to a
PointTile block by UUID or by payload offset and size. `read_point_tile_by_uuid`
loads a PointTile directly from the RootDirectory UUID index.

`Dataset::query_points(Box3i)` loads matching PointTile payloads and returns
decoded PointBatch objects containing only points whose absolute integer
coordinates are inside the requested box. `Dataset::count_points(Box3i)` uses
the same exact point filtering and returns the actual matching point count, not
the summed tile or node point count.

`Dataset::query_points(Box3i, QueryOptions)` and `count_points(Box3i,
QueryOptions)` can request lower-density LOD summaries. `FullResolution`
preserves the exact behavior above. `Coarse` uses the requested LOD level, or
LOD 1 by default. `Adaptive` uses `max_points` to choose the coarsest available
summary that stays under the requested budget when possible. `exact_filter`
controls whether sampled points are still filtered against the exact query
bounds.

`Dataset::unknown_optional_blocks()` returns RawBlock values in RootDirectory
order for top-level block descriptors whose numeric block type is not known to
this reader and which are not marked required.

`Dataset::metadata()` returns the parsed Metadata block when present.
`Dataset::images()` returns parsed Image blocks in RootDirectory order.
`Dataset::vector_layers()` returns parsed VectorLayer blocks in RootDirectory
order.
`Dataset::survey_blocks()` returns parsed Survey blocks in RootDirectory
order.
`Dataset::grid_blocks()` returns parsed Grid blocks in RootDirectory order.
`Dataset::lod_summary_blocks()` returns parsed LodSummary blocks in
RootDirectory order.

## Validation

`opx-validate` is the reference command-line validator. It validates the
Superblock, RootDirectory, known block payloads, stream descriptors, supported
compression codecs, cross-block UUID references, file ranges, alignment, and
unknown optional/required block behavior. The `opx_release_check` CMake target
runs the current CTest release gate, including validation, query, rewrite,
Web API export, and LAS smoke paths.

The validator does not yet evaluate coordinate transformations, geoid model
applicability, survey network adjustment quality, CRS equivalence through
PROJ/GDAL, or domain-specific metadata profiles. Planned validation expansion
is documented in [validator.md](validator.md).

## Dataset Rewrite

`rewrite_dataset_preserving_unknown_blocks(input, output, options)` rebuilds
the Superblock and RootDirectory, reserializes supported known blocks,
including Image, VectorLayer, Survey, Grid, and LodSummary blocks, and copies
unknown optional RawBlock payloads byte-for-byte. The rewrite keeps block UUIDs
unchanged and assigns new 8-byte-aligned payload offsets. SpatialIndex
PointTile references are patched to the rewritten PointTile offsets and sizes
while preserving PointTile UUID references.

Unknown required block types fail before rewrite because a reader cannot safely
interpret the required semantics. Rewrites also preserve raw payloads for known
but not-yet-implemented block categories, such as future scene graph payloads.

## PointBatch

PointBatch is a high-level decoded value object. It stores absolute integer X,
Y, and Z arrays, the source tile origin, and the embedded AttributeSchema. It
supports named scalar attribute access for the first standard application path:

- `attribute_uint8(name)`
- `attribute_uint16(name)`
- `attribute_float64(name)`

Missing attributes and wrong typed accessors fail with `PointBatchError`.
Multi-component attributes remain represented in the lower-level PointTile API
until the high-level batch API grows component-aware accessors.

## Flags

Superblock feature flag bit 0 means a Metadata block is required in the
RootDirectory. Bit 1 means a CRS block is required. Bit 2 means a SpatialIndex
block is required. Unknown Superblock feature flag bits fail validation.

Block descriptor flags:

- Bit 0: required
- Bit 1: compressed payload marker
- Bit 2: encrypted or reserved for future use; validation fails in this draft
- Bit 3: external reference marker

Unknown BlockDescriptor flag bits fail validation.

## Compatibility Principles

- Never serialize C++ structs with raw memory writes.
- Preserve explicit reserved bytes as zero.
- Preserve unknown optional block descriptors and payload bytes when reading
  and rewriting.
- Prefer appending new structures over changing existing fixed fields.
- Treat nonzero unknown feature flags as unsupported.
