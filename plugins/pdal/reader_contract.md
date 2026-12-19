# OPX PDAL Reader Contract

This document defines the intended implementation contract for the future PDAL
stage named `readers.opx`. It is binding guidance for the scaffold, not a claim
that the full reader is implemented today.

## Stage

- PDAL stage name: `readers.opx`
- Current status: scaffold only
- CMake gate: `OPX_ENABLE_PDAL=ON`
- Default behavior: not built, no PDAL headers required

## Options

The reader scaffold reserves these options:

| Option | Type | Required | Mapping |
| --- | --- | --- | --- |
| `filename` | path | yes | OPX dataset path |
| `bounds` | six int64 values | no | OPX `Box3i` with `minx,miny,minz,maxx,maxy,maxz` |
| `lod_mode` | `full`, `coarse`, `adaptive` | no | OPX `QueryOptions::lod_mode` |
| `lod_level` | uint32 | no | OPX `QueryOptions::requested_lod_level` |
| `max_points` | uint64 | no | OPX `QueryOptions::max_points` for adaptive queries |

Bounds are expressed in OPX integer coordinate space, not floating world units.
Future PDAL-facing documentation may add convenience conversion through the OPX
CRS coordinate model, but the first reader should keep the integer contract
explicit.

## Lifecycle

The future PDAL reader implementation should map PDAL lifecycle methods to OPX
operations as follows:

- `initialize()`: read options, validate `filename`, and prepare an
  `opx::Dataset` handle without loading PointTile payloads.
- `addDimensions()`: inspect OPX point tile schemas and register PDAL
  dimensions through `OPXDimMapping`.
- `ready()`: convert optional `bounds` and LOD options to `Box3i` and
  `QueryOptions`.
- `run()`: query matching `PointBatch` instances and write points into PDAL
  point views.
- `done()`: release dataset/range-reader state owned by the reader stage.

The scaffold exposes these TODO sections even before it derives from concrete
PDAL reader base classes.

## Dimension Mapping

The standard mapping is shared with `OPXDimMapping`:

| OPX source | PDAL dimension |
| --- | --- |
| position x | `X` |
| position y | `Y` |
| position z | `Z` |
| `intensity` | `Intensity` |
| `classification` | `Classification` |
| `return_number` | `ReturnNumber` |
| `number_of_returns` | `NumberOfReturns` |
| `gps_time` | `GpsTime` |
| `red` | `Red` |
| `green` | `Green` |
| `blue` | `Blue` |
| `point_source_id` | `PointSourceId` |
| `scan_angle_rank` | `ScanAngleRank` |
| `user_data` | `UserData` |

Unsupported or custom OPX attributes should initially map to PDAL dimensions
with the same name when PDAL can register them safely. If a type or component
layout cannot be represented, the reader should skip it with a clear warning
rather than inventing lossy semantics.

## Metadata

The reader should expose OPX metadata in phases:

1. Preserve core file information in PDAL metadata: OPX version, file size,
   block count, CRS summary, and point tile count.
2. Expose `MetadataBlock` key/value entries where PDAL metadata can represent
   the value type.
3. Expose CRS text/EPSG metadata without performing coordinate transformation.

## LOD And Filtering

If `bounds` is provided, the reader should call OPX exact point filtering, not
only tile-level intersection. If `lod_mode` is omitted, the reader should use
full resolution. `coarse` and `adaptive` should use OPX `QueryOptions` exactly
as the high-level Dataset API defines them.

## Non-Goals

- No implicit coordinate transformation.
- No LAZ/COPC behavior hidden inside the OPX reader.
- No new OPX binary format features.
- No PDAL dependency when `OPX_ENABLE_PDAL=OFF`.
