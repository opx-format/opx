# PDAL Integration

OPX `0.2.0` includes an optional PDAL plugin skeleton. It prepares the
repository for future PDAL workflows without making PDAL a required dependency.

## Current Status

The PDAL integration currently has a skeleton, a PDAL-free dimension mapping
layer, and a reader implementation contract:

- `readers.opx` is reserved for a future OPX reader stage.
- `writers.opx` is reserved for a future OPX writer stage.
- The placeholder module targets are built only when `OPX_ENABLE_PDAL=ON`.
- The default OPX configure, build, tests, install, and package flow do not
  require PDAL.
- `OPXDimMapping` maps standard OPX attribute names to intended PDAL
  dimensions without including PDAL headers.
- `plugins/pdal/reader_contract.md` defines the reader lifecycle, options,
  bounds behavior, LOD behavior, and metadata expectations.

The skeleton does not yet register production PDAL stages or perform point
conversion. It intentionally contains TODO anchors rather than partial point
mapping behavior.

## Dimension Mapping Layer

`plugins/pdal/OPXDimMapping.hpp` and `OPXDimMapping.cpp` provide PDAL-free
mapping helpers that are compiled and tested even when `OPX_ENABLE_PDAL=OFF`.
The helpers map OPX standard names to canonical PDAL dimension names:

| OPX name | PDAL dimension |
| --- | --- |
| `x` | `X` |
| `y` | `Y` |
| `z` | `Z` |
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

Unknown custom attributes map to themselves. This preserves names for future
custom-dimension support without pretending that every PDAL type policy is
settled.

## Configure

Default dependency-free build:

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

Explicit PDAL-off build:

```sh
cmake -S . -B build-pdal-off -DOPX_ENABLE_PDAL=OFF
cmake --build build-pdal-off
```

Opt-in PDAL skeleton build:

```sh
cmake -S . -B build-pdal -DOPX_ENABLE_PDAL=ON
cmake --build build-pdal
```

If PDAL development files are not available, configuration fails clearly:

```text
OPX_ENABLE_PDAL=ON requires PDAL development files
```

## Reader Goals

The future `readers.opx` stage should:

- open an OPX dataset through the high-level `opx::Dataset` API
- expose standard and custom dimensions from `AttributeSchema`
- stream/query points through `PointBatch`
- avoid full-file reads when using range-readable layouts
- expose CRS and metadata where PDAL can represent them

Planned phases:

1. Keep the current scaffold compiling behind `OPX_ENABLE_PDAL=ON`.
2. Register a real PDAL reader stage.
3. Advertise dimensions through the mapping layer.
4. Translate `bounds`, `lod_mode`, `lod_level`, and `max_points` into OPX
   `Box3i` and `QueryOptions`.
5. Stream `PointBatch` data into PDAL point views.
6. Add query/range-aware behavior after the basic reader is stable.

## Writer Goals

The future `writers.opx` stage should:

- accept PDAL point views
- map standard PDAL dimensions to OPX standard attributes
- map extra PDAL dimensions to OPX custom attributes
- write datasets through `opx::DatasetBuilder`
- preserve CRS, metadata, and reports where possible

Planned phases:

1. Register a real PDAL writer stage.
2. Convert PDAL dimensions through the mapping layer.
3. Build OPX `AttributeSchema` and point batches.
4. Write through `DatasetBuilder`.

## Non-Goals For The Skeleton

- No new OPX binary format features.
- No required PDAL dependency.
- No production PDAL reader or writer behavior yet.
- No LAZ, COPC, or external compression integration.
