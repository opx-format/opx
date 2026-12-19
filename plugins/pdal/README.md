# OPX PDAL Plugin Skeleton

This directory contains the optional PDAL integration skeleton for OPX.

The plugin is disabled by default and is not part of the normal dependency-free
OPX build. Enable it explicitly with:

```sh
cmake -S . -B build-pdal -DOPX_ENABLE_PDAL=ON
cmake --build build-pdal
```

When `OPX_ENABLE_PDAL=ON`, CMake requires PDAL development files. If PDAL is
not available, configuration fails with:

```text
OPX_ENABLE_PDAL=ON requires PDAL development files
```

Current stage names reserved by the skeleton:

- `readers.opx`
- `writers.opx`

The current code intentionally does not implement a full PDAL `Reader` or
`Writer` stage yet. It creates placeholder module targets and anchors the OPX
types that the future implementation will use. The dimension mapping helper is
plain C++ and does not include PDAL headers, so it is tested in default builds.
The reader implementation contract is documented in `reader_contract.md`.

## Dimension Mapping

| OPX name | PDAL dimension | Notes |
| --- | --- | --- |
| `x` | `X` | OPX position stream, not an AttributeSchema entry |
| `y` | `Y` | OPX position stream, not an AttributeSchema entry |
| `z` | `Z` | OPX position stream, not an AttributeSchema entry |
| `intensity` | `Intensity` | UInt16 |
| `classification` | `Classification` | UInt8 |
| `return_number` | `ReturnNumber` | UInt8 |
| `number_of_returns` | `NumberOfReturns` | UInt8 |
| `gps_time` | `GpsTime` | Float64 |
| `red` | `Red` | UInt16 |
| `green` | `Green` | UInt16 |
| `blue` | `Blue` | UInt16 |
| `point_source_id` | `PointSourceId` | UInt16 |
| `scan_angle_rank` | `ScanAngleRank` | Int8 |
| `user_data` | `UserData` | UInt8 |

Unknown custom OPX attributes and custom PDAL dimensions map to themselves.
This keeps the skeleton conservative until the production plugin defines a
full custom-dimension registration policy.

Planned reader behavior:

- open an OPX dataset
- expose dimensions from OPX `AttributeSchema`
- stream or query `PointBatch` data
- support cloud/range-readable OPX layouts where possible

Planned reader phases:

1. Keep the current `OPXReaderSkeleton` lifecycle scaffold compiling behind
   `OPX_ENABLE_PDAL=ON`.
2. Register a real PDAL reader stage named `readers.opx`.
3. Read OPX Superblock, RootDirectory, CRS, SpatialIndex, and AttributeSchema.
4. Map OPX dimensions to PDAL dimensions using `OPXDimMapping`.
5. Translate `filename`, optional `bounds`, `lod_mode`, `lod_level`, and
   `max_points` options into OPX Dataset queries.
6. Stream `PointBatch` query results into PDAL point views.

Planned writer behavior:

- receive PDAL point views
- map PDAL dimensions to OPX `AttributeSchema`
- write OPX datasets through `DatasetBuilder`
- preserve CRS and metadata where PDAL exposes them

Planned writer phases:

1. Register a real PDAL writer stage named `writers.opx`.
2. Convert PDAL dimensions to OPX standard/custom attributes.
3. Feed point views into `DatasetBuilder`.
4. Preserve PDAL CRS and metadata in OPX CRS and Metadata blocks where
   representable.
