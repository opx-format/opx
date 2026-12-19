# Point Cloud Import

OPX `0.7.0-dev` includes a unified point cloud import facade for bringing common
survey and reality-capture point formats into normal OPX DatasetBuilder output.
The goal is interoperability plumbing, not a complete replacement for mature
format libraries.

## API

The public API is declared in `include/opx/pointcloud_import.hpp`:

- `detect_pointcloud_format(path)`
- `import_pointcloud_to_opx(input_path, output_path, options, report)`
- `write_import_report_json(report, path)`

`PointCloudImportOptions` controls format selection, delimiter handling,
columns, CRS EPSG metadata, coordinate storage scale, and builder tiling mode.

`PointCloudImportReport` records source path, detected format, point count,
declared/candidate point count where it can be preflighted, scan/image counts
where applicable, imported/skipped attributes, warnings, CRS status, color
status, intensity status, scanner/setup status, optional dependency status,
streaming mode, `point_count_status`, chunk working-memory estimate, and
temporary staging estimate. `point_count_status` is `matched` when
the written PointTile count equals the declared source count, `partial` when
fewer points were written, `declared_only` for preflight/failure reports before
payload writing, and `unknown` when a reliable source count is unavailable.
It also records `tile_strategy`, which describes whether the output was written
by the DatasetBuilder staged-payload path, external spatial-grid staging, or a
sequential chunk fallback. For chunked E57, LAS, and LAZ, reports include
`max_points_per_tile`, `spatial_grid_cells_per_axis`,
`spatial_grid_nominal_cell_count`, `spatial_grid_non_empty_cells`, and
`point_tile_chunk_count` so operators can tell whether a large source was split
into viewer-friendly spatial tiles. Large import reports also expose
`memory_guard_limit_bytes` and `memory_guard_source` so callers can tell whether
an explicit `--max-memory-mb` limit or the automatic available-memory guard was
used.

## CLI

```sh
opx-import-pointcloud input.xyz output.opx --format auto --report import.json
```

For end-user conversion workflows, prefer `opx-converter`, which wraps this
same import facade with presets, validation, folder conversion, inspection, and
converter job reports:

```sh
opx-converter input.xyz output.opx --preset exchange --validate --report report.json
```

Supported `--format` values are `auto`, `las`, `laz`, `e57`, `xyz`, `pts`,
`ptx`, and `ply`.

For generic text files:

```sh
opx-import-pointcloud points.csv points.opx \
  --delimiter comma \
  --has-header \
  --columns x,y,z,intensity,red,green,blue,classification,gps_time
```

The low-level importer also accepts the large-dataset guardrails used by the
converter:

```sh
opx-import-pointcloud scan.laz scan.opx --max-memory-mb 2048 --report import.json
opx-import-pointcloud scan.e57 scan.opx --chunk-size 250000 --temp-dir D:/opx-temp
```

When `--report` is provided, preflight diagnostics are written even if the
later payload import fails. This is useful for automation that wants declared
point counts, memory estimates, backend status, and warnings from failed
large-file attempts.

## Current Scope

- LAS delegates to the existing LAS metadata/attribute importer and uses
  bounded staged PointTile batches for point payloads.
- XYZ/TXT/CSV imports are parsed line by line.
- PTS imports common scan-count blocks.
- PTX imports common registered grid files and preserves transform metadata.
- PLY imports ASCII, binary little-endian, and binary big-endian scalar vertex
  properties.
- LAZ is detected and can import through the optional LASzip backend when
  `OPX_ENABLE_LAZ=ON`; the default dependency-free build fails clearly.
- E57 is detected and can import Cartesian scan data, core attributes,
  row/column indices, scan pose metadata, and scan summaries through the
  optional libE57Format backend when `OPX_ENABLE_E57=ON`; the default
  dependency-free build fails clearly.

Text numeric parsing is locale-independent and accepts ordinary decimal and
scientific notation, including explicit signs. Delimited and whitespace input
uses direct token scanning with reusable, non-owning row views rather than
per-line string streams or owned strings for every field. Tabular preflight
tokenizes only the first non-empty row for header detection and then counts
remaining rows without parsing them. The importer compiles normalized column
and PLY property names into a compact parse plan once per source layout, so
XYZ lookup, attribute dispatch, and report bookkeeping do not repeat string
searches or ordered-set updates for every point. These choices keep large ASCII
and binary PLY sources from spending most of their CPU time and allocations in
tokenization and schema dispatch.

Fixed-width binary PLY vertex records are read in 1 MiB batches and decoded
from the buffered bytes with explicit source endianness. This avoids one stream
read per scalar property; a one-million-point XYZ/RGB/intensity fixture improved
by about 13 percent in local Release A/B testing with byte-identical OPX output.

E57 is the first true chunked large-dataset path. With usable scan bounds, E57
imports use streamed spatial-grid staging: decoded chunks are binned to
temporary cell files and then materialized into PointTiles capped by
`max_points_per_tile`. The grid axis is derived from the declared point count
and tile budget, with a 64-cell-per-axis cap to avoid unbounded temporary file
fan-out. This uses more temporary disk I/O than pure chunking but produces
spatially coherent tiles for viewer and range-loading workflows. If bounds are
unavailable, OPX falls back to sequential chunk tiles and records a warning.

LAS caps resident point records to the smaller of `--chunk-size` and
`--max-points-per-tile`. Multi-cell and adaptive imports stage raw LAS records
in external spatial-grid cells before producing local PointTiles. Uncompressed
LAS copies each validated source record directly into its bounded cell buffer
after decoding only XYZ for cell assignment, avoiding a redundant standard-field
decode/encode pass while retaining Extra Bytes verbatim. The optional
LASzip LAZ path feeds the same stager while decompressing once; no complete
decoded LAZ point vector is retained. A fixed one-cell grid keeps the faster
source-order path. Large PLY, PTS, PTX, XYZ, and CSV inputs
follow the same bounded staged-payload model. Their initial spatial-bounds pass
decodes only XYZ; full standard and custom attributes are decoded once during
staging and remain present in the resulting schema and report. Set
`--max-memory-mb` through
`opx-converter` or `opx-import-pointcloud` to reject a working batch before its
preflighted estimate exceeds the configured ceiling. LAZ preflight reads the
LAS-compatible public header before invoking the optional backend. Reports include
`estimated_import_memory_bytes`, `memory_guard_limit_bytes`, and
`memory_guard_source` so automated workflows can decide when to split input,
raise an explicit memory ceiling, or reduce the chunk size.
The LAS path no longer keeps either a complete raw `LasPoint` vector or a
complete converted `BuildPoint` vector.
Generic text and PLY imports emit converted `BuildPoint` records directly into
a bounded batch. Large viewer/multi-cell imports use a bounds pass followed by
external spatial-grid cell staging in `--temp-dir`; each cell is then
materialized into bounded PointTiles. They do not retain the complete source
parser buffer or every prepared stream buffer. A fixed one-cell import keeps
the faster source-order staging path. Small inputs retain DatasetBuilder's
spatial partitioning behavior.
Malformed-row detail retention is capped while the complete malformed-row
count remains in `import.malformed_row_warnings`, preventing corrupt text files
from growing an unbounded diagnostics vector.
Chunked formats may also report
`estimated_temp_storage_bytes`, which estimates temporary staging files before
the final OPX container is written, and `available_temp_storage_bytes`, which
records the observed free bytes for the actual staging directory when known.
Spatial-grid staging removes raw cell files after PointTile materialization and
removes staged PointTile payloads after final copy, so the estimate remains
conservative for capacity planning.
Missing `--temp-dir` directories are created automatically when the parent
filesystem is writable.

All successful imports write standard OPX files with CRS, Metadata,
SpatialIndex, and PointTile blocks.
