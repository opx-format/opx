# OPX Binary Layout

All integer fields are stored little-endian on disk. Fixed binary structures
are 8-byte aligned. The Superblock is located at byte offset 0 and currently
has a serialized size of 136 bytes.

The public C++ structs are not written with raw memory IO. OPX writes fields
one by one so the file layout remains stable across compilers and platforms.

This document describes the current binary layout only. Geodetic metadata,
quality/covariance metadata, transform records, sensor observation streams,
and integrity checks are optional top-level blocks. Segmented scan storage and
future point representation tags should continue to arrive as optional blocks
or versioned payload extensions so existing layouts remain readable.

## Superblock

| Offset | Size | Field | Type | Description |
| ---: | ---: | --- | --- | --- |
| 0 | 4 | `magic` | `char[4]` | Must be `OPX\0`. |
| 4 | 2 | `major_version` | `uint16` | Supported value: `1`. |
| 6 | 2 | `minor_version` | `uint16` | Supported value: `0`. |
| 8 | 4 | `header_size` | `uint32` | Must be `136`. |
| 12 | 4 | alignment padding | `uint32` | Must be zero. Aligns following `uint64` fields. |
| 16 | 8 | `file_size` | `uint64` | Total file size in bytes. |
| 24 | 8 | `root_directory_offset` | `uint64` | Zero when absent; otherwise 8-byte aligned and less than `file_size`. |
| 32 | 8 | `spatial_index_offset` | `uint64` | Zero when absent; otherwise 8-byte aligned and less than `file_size`. |
| 40 | 8 | `metadata_offset` | `uint64` | Zero when absent; otherwise 8-byte aligned and less than `file_size`. |
| 48 | 8 | `feature_flags` | `uint64` | Bit 0 requires Metadata; bit 1 requires CRS; bit 2 requires SpatialIndex; other unknown bits fail validation. |
| 56 | 16 | `uuid` | `uint8[16]` | File identifier bytes. |
| 72 | 64 | `reserved` | `uint8[64]` | Must be zero. Reserved for future compatible use. |

## Validation Rules

- The magic number must be `OPX\0`.
- The supported version is currently 1.0.
- `header_size` must equal 136.
- `file_size` must be at least `header_size`.
- When an actual file length is known, `file_size` must match it exactly.
- Offsets may be zero to indicate absence.
- Nonzero offsets must be 8-byte aligned, greater than or equal to
  `header_size`, and less than `file_size`.
- `feature_flags` may use bit 0 to require a Metadata block.
- `feature_flags` may use bit 1 to require a CRS block.
- `feature_flags` may use bit 2 to require a SpatialIndex block.
- Unknown `feature_flags` bits fail validation.
- Alignment padding and reserved bytes must be zero.

## Draft C++ Shape

```cpp
struct OpxSuperblock {
    char magic[4];              // "OPX\0"
    uint16_t major_version;
    uint16_t minor_version;
    uint32_t header_size;
    uint64_t file_size;
    uint64_t root_directory_offset;
    uint64_t spatial_index_offset;
    uint64_t metadata_offset;
    uint64_t feature_flags;
    uint8_t uuid[16];
    uint8_t reserved[64];
};
```

The on-disk alignment padding after `header_size` is explicit in the binary
layout table, not represented as a public API field.

## RootDirectory

The Superblock `root_directory_offset` field points to the RootDirectory. The
RootDirectory begins with a 16-byte header followed by zero or more
BlockDescriptor entries. The 4-byte padding field keeps the first descriptor
8-byte aligned.

| Offset | Size | Field | Type | Description |
| ---: | ---: | --- | --- | --- |
| 0 | 4 | `magic` | `char[4]` | Must be `OPXD`. |
| 4 | 2 | `version_major` | `uint16` | Supported value: `1`. |
| 6 | 2 | `version_minor` | `uint16` | Supported value: `0`. |
| 8 | 4 | `descriptor_count` | `uint32` | Number of following descriptors. |
| 12 | 4 | alignment padding | `uint32` | Must be zero. |

Serialized RootDirectory size is:

```text
16 + descriptor_count * 48
```

## BlockDescriptor

Each descriptor is serialized field-by-field and has a fixed size of 48 bytes.
The ordered descriptor list is preserved by readers and writers.

| Offset | Size | Field | Type | Description |
| ---: | ---: | --- | --- | --- |
| 0 | 4 | `block_type` | `uint32` | Numeric BlockType value. Unknown optional values are allowed. |
| 4 | 2 | `version_major` | `uint16` | Block-local major version. |
| 6 | 2 | `version_minor` | `uint16` | Block-local minor version. |
| 8 | 8 | `payload_offset` | `uint64` | 8-byte aligned payload offset. |
| 16 | 8 | `payload_size` | `uint64` | Payload size in bytes. |
| 24 | 8 | `flags` | `uint64` | Descriptor flags. |
| 32 | 16 | `uuid` | `uint8[16]` | Block identifier bytes. |

### Block Types

| Value | Name |
| ---: | --- |
| `0x0001` | `Superblock` |
| `0x0002` | `Crs` |
| `0x0003` | `SceneGraph` |
| `0x0004` | `SpatialIndex` |
| `0x0005` | `PointTile` |
| `0x0006` | `Image` |
| `0x0007` | `VectorLayer` |
| `0x0008` | `ControlPoints` |
| `0x0009` | `Grid` |
| `0x000A` | `Metadata` |
| `0x000B` | `LodSummary` |
| `0x000C` | `Transform` |
| `0x000D` | `Integrity` |
| `0x000E` | `GeodeticMetadata` |
| `0x000F` | `Quality` |
| `0x0010` | `SensorObservation` |
| `0x00FF` | `Extension` |

### Descriptor Flags

| Bit | Meaning | Validation |
| ---: | --- | --- |
| 0 | Required | Unknown required block types fail validation. |
| 1 | Compressed payload marker | Preserved but not decompressed in this draft. |
| 2 | Encrypted or reserved | Fails validation in this draft. |
| 3 | External reference marker | Preserved in this draft. |

Unknown descriptor flag bits fail validation.

Unknown optional block payloads have no OPX-defined layout in this reader.
Their byte ranges are still validated through normal descriptor range checks
and may be exposed as RawBlock payload bytes for preservation.

### Directory Validation Rules

- The RootDirectory offset must be nonzero, 8-byte aligned, beyond the
  Superblock, and inside `file_size`.
- The RootDirectory range must not exceed `file_size`.
- Each descriptor location must be 8-byte aligned.
- Non-empty payload ranges must begin at an 8-byte aligned offset beyond the
  Superblock.
- Payload ranges must not exceed `file_size`.
- Payload ranges must not overlap the Superblock, RootDirectory, or each other.
- Unknown optional block types are allowed.
- Unknown required block types fail validation.
- If Superblock feature flag bit 0 is set, a Metadata block must be present.
- If Superblock feature flag bit 1 is set, a CRS block must be present.
- If Superblock feature flag bit 2 is set, a SpatialIndex block must be
  present.

## Metadata Block Payload

The Metadata block payload is referenced by a `Metadata` BlockDescriptor. Its
payload offset must be 8-byte aligned through normal block validation. The
payload starts with a 24-byte header:

| Offset | Size | Field | Type | Description |
| ---: | ---: | --- | --- | --- |
| 0 | 4 | `magic` | `char[4]` | Must be `OPXM`. |
| 4 | 2 | `version_major` | `uint16` | Supported value: `1`. |
| 6 | 2 | `version_minor` | `uint16` | Supported value: `0`. |
| 8 | 8 | `flags` | `uint64` | Must be zero in this draft. |
| 16 | 8 | `entry_count` | `uint64` | Number of following metadata entries. |

Each entry is serialized as:

```text
key string
uint8 value_type
7 zero padding bytes
value payload
```

Strings use the common OPX string encoding:

```text
uint64 byte_length
byte_length UTF-8 bytes
zero padding to the next 8-byte boundary
```

Supported MetadataValueType values:

| Value | Name | Payload |
| ---: | --- | --- |
| 0 | `Null` | No additional payload. |
| 1 | `String` | OPX padded UTF-8 string. |
| 2 | `Int64` | `int64`. |
| 3 | `UInt64` | `uint64`. |
| 4 | `Float64` | IEEE 754 `float64`. |
| 5 | `Bool` | `uint8` value `0` or `1`, then 7 zero padding bytes. |

Metadata validation rules:

- Metadata payload magic must be `OPXM`.
- Metadata payload version must be 1.0.
- Unknown Metadata payload flags fail validation.
- Keys must be non-empty and unique.
- Unknown value types fail validation.
- String padding and value-type padding must be zero.
- Payload reads are bounded by descriptor `payload_size`; truncated payloads
  fail validation.

## Image Block Payload

The Image block payload is referenced by an `Image` BlockDescriptor. Its
payload offset must be 8-byte aligned through normal block validation. The
payload starts with a 56-byte header:

| Offset | Size | Field | Type | Description |
| ---: | ---: | --- | --- | --- |
| 0 | 4 | `magic` | `char[4]` | Must be `OPXG`. |
| 4 | 2 | `version_major` | `uint16` | Supported value: `1`. |
| 6 | 2 | `version_minor` | `uint16` | Supported value: `0`. |
| 8 | 8 | `flags` | `uint64` | Must be zero in this draft. |
| 16 | 4 | `image_type` | `uint32` | `1` Panorama, `2` Perspective, `3` Ortho. |
| 20 | 4 | `encoding` | `uint32` | `0` Unknown, `1` JPEG, `2` PNG, `3` WEBP, `4` AVIF, `5` TIFF. |
| 24 | 8 | `width` | `uint64` | Pixel width, must be positive. |
| 32 | 8 | `height` | `uint64` | Pixel height, must be positive. |
| 40 | 1 | `pose_present` | `uint8` | `0` or `1`. |
| 41 | 1 | `intrinsics_present` | `uint8` | `0` or `1`. |
| 42 | 1 | `georef_present` | `uint8` | `0` or `1`. |
| 43 | 5 | reserved | `uint8[5]` | Must be zero. |
| 48 | 8 | `linked_tile_count` | `uint64` | Number of linked PointTile UUIDs. |

The header is followed by:

```text
linked_tile_uuid[linked_tile_count] as uint8[16]
if pose_present:
  position int64[3]
  orientation_quaternion float64[4]
if intrinsics_present:
  width uint64
  height uint64
  focal_x float64
  focal_y float64
  principal_x float64
  principal_y float64
  distortion_model string
  distortion_parameter_count uint64
  distortion_parameters float64[distortion_parameter_count]
if georef_present:
  crs_reference string
  origin int64[3]
  pixel_size_x int64[2]
  pixel_size_y int64[2]
  rotation float64
encoded_image_byte_length uint64
encoded_image_bytes uint8[encoded_image_byte_length]
zero padding to the next 8-byte boundary
```

Image validation rules:

- Image payload magic must be `OPXG`.
- Image payload version must be 1.0.
- Unknown Image payload flags fail validation.
- Width and height must be positive.
- Perspective images must include camera intrinsics and pose.
- Panorama images must include pose.
- Ortho images must include georeferencing.
- Intrinsics dimensions must match Image dimensions.
- Georeferencing pixel sizes must have positive rational numerator and
  denominator.
- Linked PointTile UUIDs must resolve to PointTile descriptors when a
  RootDirectory is available.
- Payload reads are bounded by descriptor `payload_size`; truncated encoded
  image bytes fail validation.

## VectorLayer Block Payload

The VectorLayer block payload is referenced by a `VectorLayer`
BlockDescriptor. Its payload offset must be 8-byte aligned through normal
block validation. The payload starts with a 32-byte header:

| Offset | Size | Field | Type | Description |
| ---: | ---: | --- | --- | --- |
| 0 | 4 | `magic` | `char[4]` | Must be `OPXV`. |
| 4 | 2 | `version_major` | `uint16` | Supported value: `1`. |
| 6 | 2 | `version_minor` | `uint16` | Supported value: `0`. |
| 8 | 8 | `flags` | `uint64` | Must be zero in this draft. |
| 16 | 4 | `geometry_type` | `uint32` | `1` LineString, `2` Polygon, `3` MultiLineString, `4` MultiPolygon, `5` TextLabel. |
| 20 | 1 | `crs_override_present` | `uint8` | `0` or `1`. |
| 21 | 3 | reserved | `uint8[3]` | Must be zero. |
| 24 | 8 | `feature_count` | `uint64` | Number of following features. |

The header is followed by:

```text
layer_name string
if crs_override_present:
  crs_override string
layer_metadata_entry_count uint64
layer_metadata_entry[layer_metadata_entry_count]
feature[feature_count]
```

Layer metadata entries and feature attribute entries use the Metadata entry
encoding:

```text
key string
uint8 value_type
7 zero padding bytes
value payload
```

Each feature is serialized as:

```text
feature_id uint64
part_count uint64
attribute_count uint64
linked_point_tile_count uint64
linked_image_count uint64
for each part:
  point_count uint64
  point int64[3] repeated point_count times
if geometry_type == TextLabel:
  text string
attribute[attribute_count]
linked_point_tile_uuid uint8[16] repeated linked_point_tile_count times
linked_image_uuid uint8[16] repeated linked_image_count times
```

VectorLayer validation rules:

- VectorLayer payload magic must be `OPXV`.
- VectorLayer payload version must be 1.0.
- Unknown VectorLayer payload flags fail validation.
- `layer_name` must be non-empty.
- Feature IDs must be unique inside one layer.
- LineString features require exactly one part with at least two points.
- Polygon rings require at least four points and must be closed.
- MultiLineString parts each require at least two points.
- MultiPolygon parts are currently stored as closed rings; each ring requires
  at least four points and must be closed.
- TextLabel features require non-empty text and exactly one anchor point.
- Linked PointTile and Image UUIDs must resolve to matching descriptors when
  a RootDirectory is available.
- Payload reads are bounded by descriptor `payload_size`; truncated vector
  payloads fail validation.

## Survey Block Payload

The Survey block payload is referenced by a `ControlPoints` BlockDescriptor.
The payload starts with a 40-byte header:

| Offset | Size | Field | Type | Description |
| ---: | ---: | --- | --- | --- |
| 0 | 4 | `magic` | `char[4]` | Must be `OPXS`. |
| 4 | 2 | `version_major` | `uint16` | Supported value: `1`. |
| 6 | 2 | `version_minor` | `uint16` | Supported value: `0`. |
| 8 | 8 | `flags` | `uint64` | Must be zero in this draft. |
| 16 | 8 | `control_point_count` | `uint64` | Number of following ControlPoint records. |
| 24 | 8 | `scan_setup_count` | `uint64` | Number of following ScanSetup records. |
| 32 | 8 | `observation_count` | `uint64` | Number of following SurveyObservation records. |

Records are serialized in this order:

```text
control_point[control_point_count]
scan_setup[scan_setup_count]
observation[observation_count]
```

Each ControlPoint is serialized as:

```text
id uint64
position int64[3]
accuracy_x float64
accuracy_y float64
accuracy_z float64
point_type uint32
reserved uint32 = 0
name string
attribute_count uint64
attribute[attribute_count]
```

Supported ControlPointType values:

| Value | Name |
| ---: | --- |
| 0 | `Unknown` |
| 1 | `Control` |
| 2 | `Check` |
| 3 | `Tie` |
| 4 | `Temporary` |

Each ScanSetup is serialized as:

```text
id uint64
position int64[3]
orientation_quaternion float64[4]
name string
timestamp string
instrument_name string
serial_number string
attribute_count uint64
attribute[attribute_count]
```

Each SurveyObservation is serialized as:

```text
id uint64
setup_id uint64
target_control_point_id uint64
observed_position int64[3]
residual_x float64
residual_y float64
residual_z float64
sigma_x float64
sigma_y float64
sigma_z float64
attribute_count uint64
attribute[attribute_count]
```

Survey attributes use the Metadata entry encoding:

```text
key string
uint8 value_type
7 zero padding bytes
value payload
```

Survey validation rules:

- Survey payload magic must be `OPXS`.
- Survey payload version must be 1.0.
- Unknown Survey payload flags fail validation.
- Control point names must be non-empty.
- Control point ids, scan setup ids, and observation ids must be unique within
  their respective lists.
- Observations must reference existing scan setup and control point ids.
- Accuracy and sigma values must be finite and non-negative.
- Residual and quaternion values must be finite.
- Attribute keys must be non-empty and unique within each record.
- Payload reads are bounded by descriptor `payload_size`; truncated Survey
  payloads fail validation.

## Grid Block Payload

The Grid block payload is referenced by a `Grid` BlockDescriptor. The payload
starts with a 32-byte header:

| Offset | Size | Field | Type | Description |
| ---: | ---: | --- | --- | --- |
| 0 | 4 | `magic` | `char[4]` | Must be `OPXH`. |
| 4 | 2 | `version_major` | `uint16` | Supported value: `1`. |
| 6 | 2 | `version_minor` | `uint16` | Supported value: `0`. |
| 8 | 8 | `flags` | `uint64` | Must be zero in this draft. |
| 16 | 8 | `grid_count` | `uint64` | Number of following GridDefinition records. |
| 24 | 8 | `transformation_count` | `uint64` | Number of following TransformationDefinition records. |

Records are serialized in this order:

```text
grid[grid_count]
transformation[transformation_count]
```

Each GridDefinition begins with a 96-byte fixed section:

| Offset | Size | Field | Type | Description |
| ---: | ---: | --- | --- | --- |
| 0 | 8 | `grid_id` | `uint64` | Stable grid identifier inside the block. |
| 8 | 4 | `grid_type` | `uint32` | GridType value. |
| 12 | 2 | `component_count` | `uint16` | Values per grid cell. Must be positive. |
| 14 | 1 | `no_data_present` | `uint8` | `0` or `1`. |
| 15 | 1 | reserved | `uint8` | Must be zero. |
| 16 | 24 | `origin` | `int64[3]` | Integer X, Y, Z grid origin. |
| 40 | 16 | `spacing_x` | `int64[2]` | Rational numerator and denominator. |
| 56 | 16 | `spacing_y` | `int64[2]` | Rational numerator and denominator. |
| 72 | 8 | `width` | `uint64` | Grid column count. Must be positive. |
| 80 | 8 | `height` | `uint64` | Grid row count. Must be positive. |
| 88 | 8 | `no_data_value` | `float64` | Declared no-data value when present. |

The fixed section is followed by:

```text
name string
source_crs string
target_crs string
unit_name string
metadata_entry_count uint64
metadata_entry[metadata_entry_count]
values float64[width * height * component_count]
```

Values are row-major and component-interleaved. For a two-component grid, cell
`(x, y)` stores component 0, component 1, then the next cell.

Supported GridType values:

| Value | Name |
| ---: | --- |
| 1 | `GeoidHeightGrid` |
| 2 | `HorizontalShiftGrid` |
| 3 | `VerticalShiftGrid` |
| 4 | `CombinedTransformationGrid` |
| 5 | `GenericScalarGrid` |

Each TransformationDefinition is serialized as:

```text
id uint64
grid_id_count uint64
name string
source_crs string
target_crs string
method string
grid_id uint64[grid_id_count]
parameter_entry_count uint64
parameter_entry[parameter_entry_count]
```

Grid and transformation metadata entries use the Metadata entry encoding:

```text
key string
uint8 value_type
7 zero padding bytes
value payload
```

Grid validation rules:

- Grid payload magic must be `OPXH`.
- Grid payload version must be 1.0.
- Unknown Grid payload flags fail validation.
- Grid names must be non-empty.
- Grid ids must be unique within the block.
- Transformation ids must be unique within the block.
- Grid types must be known.
- Spacing denominators must be nonzero.
- Width and height must be positive.
- Component count must be positive.
- Value count must equal `width * height * component_count`.
- Values must be finite unless they exactly match the declared no-data value.
- Transformations must reference existing grid ids.
- Metadata keys must be non-empty and unique within each metadata list.
- Payload reads are bounded by descriptor `payload_size`; truncated Grid
  payloads fail validation.

## GeodeticMetadata Block Payload

The GeodeticMetadata block payload is referenced by a `GeodeticMetadata`
BlockDescriptor. It starts with a 24-byte header:

| Offset | Size | Field | Type | Description |
| ---: | ---: | --- | --- | --- |
| 0 | 4 | `magic` | `char[4]` | Must be `OPXQ`. |
| 4 | 2 | `version_major` | `uint16` | Supported value: `1`. |
| 6 | 2 | `version_minor` | `uint16` | Supported value: `0`. |
| 8 | 8 | `flags` | `uint64` | Must be zero in this draft. |
| 16 | 8 | `record_count` | `uint64` | Number of following records. |

Each record begins with a 56-byte fixed section:

| Field | Type |
| --- | --- |
| `record_id` | `uint64` |
| `scope` | `uint32` |
| `coordinate_epoch_present` | `uint8` |
| `vertical_deflection_present` | `uint8` |
| reserved | `uint16`, zero |
| `target_id` | `uint64` |
| `coordinate_epoch` | `float64`, zero when absent |
| `deflection_xi_arcsec` | `float64` |
| `deflection_eta_arcsec` | `float64` |
| reserved | `uint64`, zero |

The fixed section is followed by padded OPX strings for record name, vertical
datum name/authority/code, geoid model name/version/authority/URI, and a
MetadataValue entry list.

Validation requires magic `OPXQ`, version 1.0, zero flags, unique nonzero
record ids, known scopes, non-empty names, finite epoch/deflection values, and
valid metadata entries.

## Quality Block Payload

The Quality block payload is referenced by a `Quality` BlockDescriptor. It
starts with a 24-byte header:

| Offset | Size | Field | Type | Description |
| ---: | ---: | --- | --- | --- |
| 0 | 4 | `magic` | `char[4]` | Must be `OPXU`. |
| 4 | 2 | `version_major` | `uint16` | Supported value: `1`. |
| 6 | 2 | `version_minor` | `uint16` | Supported value: `0`. |
| 8 | 8 | `flags` | `uint64` | Must be zero in this draft. |
| 16 | 8 | `record_count` | `uint64` | Number of following records. |

Each QualityRecord fixed section is 56 bytes:

| Field | Type |
| --- | --- |
| `target_kind` | `uint32` |
| `covariance_type` | `uint32` |
| `confidence_present` | `uint8` |
| reserved | `uint8[7]`, zero |
| `target_id` | `uint64` |
| `target_uuid` | `uint8[16]` |
| `confidence_level` | `float64`, zero when absent |
| `value_count` | `uint64` |

The fixed section is followed by `float64[value_count]`, a unit string, and a
MetadataValue entry list. Supported covariance encodings are `None`, `Scalar`,
`Diagonal3`, `Matrix3x3`, and `Matrix6x6`.

Validation requires supported target/covariance types, matching value counts,
finite values, non-negative scalar and diagonal entries, valid PointTile UUID
references when available, and valid metadata entries.

## SensorObservation Block Payload

The SensorObservation block payload is referenced by a `SensorObservation`
BlockDescriptor. It starts with an 80-byte header:

| Offset | Size | Field | Type | Description |
| ---: | ---: | --- | --- | --- |
| 0 | 4 | `magic` | `char[4]` | Must be `OPXR`. |
| 4 | 2 | `version_major` | `uint16` | Supported value: `1`. |
| 6 | 2 | `version_minor` | `uint16` | Supported value: `0`. |
| 8 | 8 | `flags` | `uint64` | Must be zero in this draft. |
| 16 | 8 | `sensor_id` | `uint64` | Nonzero sensor identifier. |
| 24 | 4 | `representation` | `uint32` | `1` Spherical, `2` SensorNative. |
| 28 | 1 | `station_present` | `uint8` | `0` or `1`. |
| 29 | 1 | `linked_point_tile_present` | `uint8` | `0` or `1`. |
| 30 | 10 | reserved | `uint16`, `uint32`, `uint32` | Must be zero. Aligns following `uint64` fields. |
| 40 | 8 | `station_id` | `uint64` | Zero when absent. |
| 48 | 16 | `linked_point_tile_uuid` | `uint8[16]` | Zero when absent. |
| 64 | 8 | `observation_count` | `uint64` | Values per stream. |
| 72 | 8 | `stream_count` | `uint64` | Number of following streams. |

Each stream has a 64-byte header followed by compressed payload bytes padded
to the next 8-byte boundary:

| Field | Type |
| --- | --- |
| `kind` | `uint32` |
| `type` | `uint32` |
| `compression_codec` | `uint32` |
| reserved | `uint32`, zero |
| `scale` | `int64[2]` |
| `offset` | `float64` |
| `uncompressed_size` | `uint64` |
| `compressed_size` | `uint64` |
| `compression_flags` | `uint64` |

Validation checks supported representation, stream kind/type, nonzero scale
denominators, finite offsets, supported compression descriptors, exact stream
byte counts, linked PointTile UUIDs, and required spherical angle/range stream
presence.

## CRS Block Payload

The CRS block payload is referenced by a `Crs` BlockDescriptor. Its payload
offset must be 8-byte aligned through normal block validation. The payload is
serialized field-by-field and starts with a fixed 104-byte header followed by
five padded UTF-8 strings.

| Offset | Size | Field | Type | Description |
| ---: | ---: | --- | --- | --- |
| 0 | 4 | `magic` | `char[4]` | Must be `OPXC`. |
| 4 | 2 | `version_major` | `uint16` | Supported value: `1`. |
| 6 | 2 | `version_minor` | `uint16` | Supported value: `0`. |
| 8 | 8 | `flags` | `uint64` | Must be zero in this draft. |
| 16 | 4 | `epsg_code` | `uint32` | EPSG code, or zero when absent. |
| 20 | 1 | `coordinate_epoch_present` | `uint8` | `1` when `coordinate_epoch` is meaningful. |
| 21 | 3 | reserved | `uint8[3]` | Must be zero. |
| 24 | 8 | `coordinate_epoch` | `float64` | Optional coordinate epoch value. |
| 32 | 24 | `crs_origin` | `int64[3]` | X, Y, Z CRS origin integer coordinates. |
| 56 | 16 | `scale_x` | `int64[2]` | Rational numerator and denominator. |
| 72 | 16 | `scale_y` | `int64[2]` | Rational numerator and denominator. |
| 88 | 16 | `scale_z` | `int64[2]` | Rational numerator and denominator. |

After the fixed fields, the CRS payload stores these strings in order:

- `wkt2`
- `projjson`
- `vertical_crs`
- `local_engineering_crs_name`
- `unit_name`

Each string is encoded as:

```text
uint64 byte_length
byte_length UTF-8 bytes
zero padding to the next 8-byte boundary
```

CRS validation rules:

- CRS payload magic must be `OPXC`.
- CRS payload version must be 1.0.
- Unknown CRS flags fail validation.
- CRS payload must not be truncated.
- String padding and reserved bytes must be zero.
- Coordinate epoch must be finite.
- Scale numerators and denominators must be positive.

## Coordinate Formula

For each axis:

```text
real_coordinate = crs_origin + tile_origin + integer_delta * numerator / denominator
```

The sample file uses metre units with scale `1 / 1000000`, allowing
micrometer-level integer deltas for UTM-style coordinates without changing the
binary representation.

## SpatialIndex Block Payload

The SpatialIndex block payload is referenced by a `SpatialIndex`
BlockDescriptor. Its payload offset must be 8-byte aligned through normal block
validation. The payload starts with a 72-byte header:

| Offset | Size | Field | Type | Description |
| ---: | ---: | --- | --- | --- |
| 0 | 4 | `magic` | `char[4]` | Must be `OPXI`. |
| 4 | 2 | `version_major` | `uint16` | Supported value: `1`. |
| 6 | 2 | `version_minor` | `uint16` | Supported value: `0`. |
| 8 | 8 | `flags` | `uint64` | Must be zero in this draft. |
| 16 | 8 | `node_count` | `uint64` | Number of following node descriptors. |
| 24 | 24 | `root_bbox_min` | `int64[3]` | Integer root bounds minimum. |
| 48 | 24 | `root_bbox_max` | `int64[3]` | Integer root bounds maximum. |

Each SpatialNodeDescriptor is 120 bytes:

| Offset | Size | Field | Type | Description |
| ---: | ---: | --- | --- | --- |
| 0 | 8 | `node_id` | `uint64` | Stable node identifier. |
| 8 | 8 | `parent_node_id` | `uint64` | Parent node id, or zero for root nodes. |
| 16 | 4 | `lod_level` | `uint32` | Node LOD/depth value. Fixed-grid leaves write 0; adaptive-octree leaves write leaf depth. |
| 20 | 4 | `child_mask` | `uint32` | Child occupancy mask for future hierarchy use. |
| 24 | 24 | `bbox_min` | `int64[3]` | Node integer bounds minimum. |
| 48 | 24 | `bbox_max` | `int64[3]` | Node integer bounds maximum. |
| 72 | 8 | `point_count` | `uint64` | Number of points covered by the node. |
| 80 | 16 | `point_tile_block_uuid` | `uint8[16]` | Referenced PointTile block UUID. |
| 96 | 8 | `point_tile_payload_offset` | `uint64` | Referenced PointTile payload offset. |
| 104 | 8 | `point_tile_payload_size` | `uint64` | Referenced PointTile payload size. |
| 112 | 8 | `flags` | `uint64` | Must be zero in this draft. |

SpatialIndex validation rules:

- SpatialIndex payload magic must be `OPXI`.
- SpatialIndex payload version must be 1.0.
- Unknown SpatialIndex or node flags fail validation.
- Root and node bounding boxes must have min values less than or equal to max
  values.
- `node_count` must match the serialized node descriptor count.
- Node ids must be nonzero and unique.
- SpatialNodeDescriptor PointTile references must point inside the file when
  file size is known.
- When the RootDirectory is available, node references must resolve to an
  existing `PointTile` block by UUID or by payload offset and size.
- Payload reads are bounded by descriptor `payload_size`; truncated payloads
  fail validation.

## LodSummary Block Payload

The LodSummary block payload is referenced by a `LodSummary` BlockDescriptor.
Its payload offset must be 8-byte aligned through normal block validation. The
payload starts with a 24-byte header:

| Offset | Size | Field | Type | Description |
| ---: | ---: | --- | --- | --- |
| 0 | 4 | `magic` | `char[4]` | Must be `OPXL`. |
| 4 | 2 | `version_major` | `uint16` | Supported value: `1`. |
| 6 | 2 | `version_minor` | `uint16` | Supported value: `0`. |
| 8 | 8 | `flags` | `uint64` | Must be zero in this draft. |
| 16 | 8 | `summary_count` | `uint64` | Number of following LodSummary records. |

Each LodSummary record begins with a 40-byte fixed section:

| Offset | Size | Field | Type | Description |
| ---: | ---: | --- | --- | --- |
| 0 | 16 | `point_tile_uuid` | `uint8[16]` | Referenced PointTile block UUID. |
| 16 | 4 | `lod_level` | `uint32` | LOD level greater than zero. LOD 0 is full resolution. |
| 20 | 4 | reserved | `uint32` | Must be zero. |
| 24 | 8 | `represented_point_count` | `uint64` | Full-resolution point count represented by this summary. |
| 32 | 8 | `sample_point_count` | `uint64` | Number of following sample indices. |

The fixed section is followed by:

```text
sample_index uint32[sample_point_count]
zero padding to the next 8-byte boundary
```

Writer guidance: OPX writers should avoid dense LodSummary index lists for
large PointTiles. The reference builder caps generated sample lists to 1,024
indices per tile/level and increases the deterministic stride as needed. This
is not a reader limit; older or external files may contain larger valid sample
lists up to the implementation validation cap.

LodSummary validation rules:

- LodSummary payload magic must be `OPXL`.
- LodSummary payload version must be 1.0.
- Unknown LodSummary payload flags fail validation.
- LOD level 0 must not be stored; the PointTile payload is full resolution.
- PointTile UUID references must resolve when a RootDirectory is available.
- LOD levels must be unique per referenced PointTile UUID.
- `sample_point_count` must match the number of serialized indices.
- Sample indices must be sorted, unique, and less than the referenced
  PointTile `point_count` when that count is available.
- Payload reads are bounded by descriptor `payload_size`; truncated LOD
  payloads fail validation.

## AttributeSchema Payload

Point tiles embed an AttributeSchema payload. It is serialized explicitly and
starts with a 24-byte header:

| Offset | Size | Field | Type | Description |
| ---: | ---: | --- | --- | --- |
| 0 | 4 | `magic` | `char[4]` | Must be `OPXA`. |
| 4 | 2 | `version_major` | `uint16` | Supported value: `1`. |
| 6 | 2 | `version_minor` | `uint16` | Supported value: `0`. |
| 8 | 4 | `schema_id` | `uint32` | Tile-local schema identifier. |
| 12 | 4 | `attribute_count` | `uint32` | Number of descriptors. |
| 16 | 8 | reserved | `uint64` | Must be zero. |

Each AttributeDescriptor has a 64-byte fixed section followed by padded UTF-8
strings for `name` and `unit`.

| Offset | Size | Field | Type | Description |
| ---: | ---: | --- | --- | --- |
| 0 | 4 | `type` | `uint32` | AttributeType value. |
| 4 | 2 | `component_count` | `uint16` | Must be greater than zero. |
| 6 | 1 | `no_data_present` | `uint8` | `0` or `1`. |
| 7 | 1 | reserved | `uint8` | Must be zero. |
| 8 | 8 | `flags` | `uint64` | Must be zero in this draft. |
| 16 | 16 | `scale` | `int64[2]` | Rational numerator and denominator. |
| 32 | 8 | `offset` | `int64` | Integer offset for scaled values. |
| 40 | 8 | `no_data_i64` | `int64` | Integer no-data storage. |
| 48 | 8 | `no_data_u64` | `uint64` | Unsigned no-data storage. |
| 56 | 8 | `no_data_f64` | `float64` | Floating no-data storage. |

Strings use the common OPX string encoding:

```text
uint64 byte_length
byte_length UTF-8 bytes
zero padding to the next 8-byte boundary
```

Supported AttributeType values:

| Value | Name | Size |
| ---: | --- | ---: |
| 1 | `Int8` | 1 |
| 2 | `UInt8` | 1 |
| 3 | `Int16` | 2 |
| 4 | `UInt16` | 2 |
| 5 | `Int32` | 4 |
| 6 | `UInt32` | 4 |
| 7 | `Int64` | 8 |
| 8 | `UInt64` | 8 |
| 9 | `Float32` | 4 |
| 10 | `Float64` | 8 |

AttributeSchema validation requires supported version, known attribute types,
non-empty unique names, positive component counts, nonzero scale denominators,
zero reserved bytes, zero padding bytes, and no unknown flags.

## PointTile Payload

PointTile payloads are referenced by a `PointTile` BlockDescriptor. The payload
offset must be 8-byte aligned through normal block validation. The payload
starts with a 112-byte header. Version 1.0 used the same header followed
directly by raw streams. Version 1.1 inserts CompressionDescriptor records
between the embedded AttributeSchema and stream payloads.

| Offset | Size | Field | Type | Description |
| ---: | ---: | --- | --- | --- |
| 0 | 4 | `magic` | `char[4]` | Must be `OPXT`. |
| 4 | 2 | `version_major` | `uint16` | Supported value: `1`. |
| 6 | 2 | `version_minor` | `uint16` | Supported values: `0` and `1`. |
| 8 | 8 | `flags` | `uint64` | Must be zero in this draft. |
| 16 | 8 | `point_count` | `uint64` | Number of points in each stream. |
| 24 | 4 | `schema_id` | `uint32` | Must match the embedded schema. |
| 28 | 4 | `position_delta_type` | `uint32` | `1` = Int32, `2` = Int64. |
| 32 | 4 | `stream_count` | `uint32` | `3 + sum(component_count)`. |
| 36 | 4 | reserved | `uint32` | Must be zero. |
| 40 | 24 | `tile_origin` | `int64[3]` | X, Y, Z tile origin. |
| 64 | 24 | `tile_bbox_min_delta` | `int64[3]` | Tile-local minimum deltas. |
| 88 | 24 | `tile_bbox_max_delta` | `int64[3]` | Tile-local maximum deltas. |

For PointTile 1.1, the header is followed by:

```text
embedded AttributeSchema
CompressionDescriptor[stream_count]
padding to 8-byte boundary
x_delta payload
padding to 8-byte boundary
y_delta payload
padding to 8-byte boundary
z_delta payload
for each attribute in schema order:
  for each component:
    padding to 8-byte boundary
    attribute_component payload
final zero padding to 8-byte boundary
```

Each CompressionDescriptor is 32 bytes:

| Offset | Size | Field | Type | Description |
| ---: | ---: | --- | --- | --- |
| 0 | 4 | `codec` | `uint32` | `0` None, `1` RleUInt8, `2` Zstd. |
| 4 | 4 | reserved | `uint32` | Must be zero. |
| 8 | 8 | `uncompressed_size` | `uint64` | Stream byte count after decompression. |
| 16 | 8 | `compressed_size` | `uint64` | Stored stream payload byte count. |
| 24 | 8 | `flags` | `uint64` | Must be zero in this draft. |

For PointTile 1.0, CompressionDescriptor records are absent and all streams
are interpreted as `None` codec payloads with raw typed stream bytes.

`RleUInt8` payloads are serialized as repeated pairs:

```text
count uint8
value uint8
```

Runs longer than 255 are split into multiple pairs. A zero count is invalid.
`RleUInt8` is currently valid only for one-byte attribute streams.

`Zstd` payloads are standard Zstandard frames and are valid only when OPX is
built with optional ZSTD support. Builds without ZSTD support still recognize
codec id `2` in descriptors, but validation and point loading fail because the
payload cannot be decompressed. The current sample and synthetic writers apply
ZSTD to attribute streams only; coordinate streams are not compressed in this
draft.

PointTile validation requires `OPXT` magic, supported version, zero flags,
supported position delta type, matching `stream_count`, matching `schema_id`,
valid embedded AttributeSchema, supported compression codecs, zero compression
descriptor flags, descriptor sizes that match payload and decompressed stream
sizes, stream value counts equal to `point_count`, and zero alignment padding.
Payload reads are bounded by the descriptor `payload_size`; truncated or
malformed compressed streams fail validation.

## Builder-Created Files

The first `DatasetBuilder` does not define a new payload type. With
`LayoutProfile::LocalOptimized`, it creates a complete OPX file by composing
existing payloads in this order:

```text
Superblock
RootDirectory
Crs payload
SpatialIndex payload
Metadata payload
optional LodSummary payload
PointTile payload #0
PointTile payload #1
...
```

All payload offsets are 8-byte aligned. The Superblock marks Metadata, CRS, and
SpatialIndex as required. The RootDirectory contains one `PointTile`
BlockDescriptor for each generated fixed-grid cell or adaptive-octree leaf.
SpatialNodeDescriptor records reference those PointTile blocks by UUID and by
payload offset/size.

The builder uses signed 64-bit point deltas for the first implementation so a
single path handles both small synthetic inputs and survey-scale integer
coordinate ranges. It writes PointTile 1.1 stream descriptors with `None`
compression by default. When LOD generation is enabled, it writes one
LodSummary block before the PointTile payloads. Current generated summaries
store LOD 1 and LOD 2 sample indices for each tile.

Adaptive-octree files store only leaf SpatialNodeDescriptor records in this
draft. Leaf node ids encode the implicit path with
`child = parent * 8 + child_index + 1`; `lod_level` stores leaf depth and
`child_mask` remains zero.

With `LayoutProfile::CloudOptimized`, the builder writes startup blocks before
heavy payloads:

```text
Superblock
RootDirectory
Crs payload
Metadata payload
SpatialIndex payload
optional LodSummary payload
PointTile payload #0
PointTile payload #1
...
```

The Superblock remains at byte offset 0. The RootDirectory immediately follows
the Superblock. PointTile payloads remain independent 8-byte-aligned ranges so
a RangeReader can fetch only tiles selected by the SpatialIndex.

## Range-Readable Layout Checks

The first cloud layout checker reports whether a file satisfies these
recommendations:

- Superblock at byte offset 0.
- RootDirectory immediately after the Superblock and near the beginning.
- CRS, Metadata, SpatialIndex, and LodSummary before heavy payload blocks when
  present.
- SpatialIndex before PointTile, Image, VectorLayer, and Grid payloads.
- Every block payload offset is 8-byte aligned.
- Every block payload range is inside the declared file size.
- PointTile payloads have non-empty individually range-readable payloads.

## Rewrite-Created Files

`rewrite_dataset_preserving_unknown_blocks` creates a new compact layout using
the existing binary structures:

```text
Superblock
RootDirectory
payloads in RootDirectory order, each 8-byte aligned
```

The rewrite function updates `file_size`, `root_directory_offset`,
`spatial_index_offset`, `metadata_offset`, and each BlockDescriptor
`payload_offset` and `payload_size`. Block type, descriptor version, flags, and
UUID are preserved. Supported known payloads are serialized through their
field-by-field writers, including Metadata. Unknown optional payloads are
copied exactly from the input payload byte range. Image, VectorLayer, Survey,
and Grid blocks are parsed and reserialized as known payloads; linked UUIDs,
survey ids, grid ids, and transformation ids are preserved.

If a SpatialIndex references PointTile payload offsets, those offsets and sizes
are patched to the rewritten PointTile descriptors. UUID references are kept
unchanged. LodSummary blocks are parsed and reserialized as known payloads.
Unknown required block types fail validation and are not rewritten by this
implementation.

## Validation And Future Layout Notes

`opx-validate` validates the current layout by combining Superblock,
RootDirectory, known payload, stream compression, cross-reference, file-range,
and truncation checks. `opx_release_check` runs the validation path as part of
the release smoke suite.

OPX keeps TransformBlock, IntegrityBlock, GeodeticMetadataBlock, QualityBlock,
and SensorObservationBlock as optional top-level blocks rather than changing
existing fixed fields. The current PointTile layout still has no non-Cartesian
point representation tag; those items should be added as new optional blocks,
descriptor-referenced payloads, or minor-version payload extensions.

## TransformBlock Payload

`Transform` block payloads begin with `OPXF`, version `1.0`, `uint64` flags,
and `uint64 transform_count`. Flags must be zero in this draft.

Each transform record is serialized explicitly:

| Field | Type |
| --- | --- |
| `transform_id` | `uint64` |
| `uuid` | `uint8[16]` |
| `type` | `uint32` |
| `parent_present` | `uint8` |
| reserved | `uint8[3]`, zero |
| `parent_transform_id` | `uint64`, zero when absent |
| `name` | padded OPX string |
| `source_crs` | padded OPX string |
| `target_crs` | padded OPX string |
| type parameters | explicit little-endian numeric fields |
| metadata entries | MetadataValue entry list |

Supported types are Matrix4x4, QuaternionTranslation, Helmert7Parameter,
LocalEngineeringTransform, StationPose, and SensorPose.

## IntegrityBlock Payload

`Integrity` block payloads begin with `OPXZ`, version `1.0`, `uint64` flags,
and `uint64 entry_count`. Flags must be zero in this draft.

Each integrity entry is 48 bytes:

| Field | Type |
| --- | --- |
| `algorithm` | `uint32` |
| `checksum` | `uint32` |
| `block_uuid` | `uint8[16]` |
| `payload_offset` | `uint64` |
| `payload_size` | `uint64` |
| `flags` | `uint64` |

CRC32 entries checksum block payload bytes, not descriptor bytes. Generated
IntegrityBlocks omit IntegrityBlock payloads themselves to avoid circular
self-checks.
