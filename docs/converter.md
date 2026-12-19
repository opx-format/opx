# OPX Converter Alpha

`opx-converter` is the first end-user OPX application. It is not the viewer.
It is the production-oriented conversion entry point for turning real-world
point cloud and scan datasets into OPX files before those files are inspected,
validated, queried, served, or opened by future viewer tooling.

The converter reuses the existing OPX import framework and DatasetBuilder. It
does not duplicate the LAS, LAZ, E57, XYZ/TXT/CSV, PTS, PTX, or PLY parsers.
That keeps command-line behavior, import reports, tiling, compression, layout,
LOD generation, and validation consistent with the lower-level tools.

## Basic Usage

Single file conversion:

```sh
opx-converter input.e57 output.opx --validate --report report.json
```

Folder conversion:

```sh
opx-converter input_folder output_folder --recursive --preset archive
```

Inspection without writing OPX:

```sh
opx-converter --inspect scan.las --summary
```

LAS inspection uses a header/VLR metadata path and does not load point records
into memory. That makes `--inspect` suitable as a quick preflight for large
LAS files before running a full conversion.

LAZ inspection reads the LAS-compatible public header to report the declared
point count without decompressing point records. Full LAZ conversion still
requires an OPX build with `OPX_ENABLE_LAZ=ON` and an available backend.

E57 inspection uses libE57Format metadata preflight when OPX is built with
`OPX_ENABLE_E57=ON`. It opens the E57 root, reads scan/image counts,
per-scan declared point counts, advertised point fields, CRS metadata, scan
pose availability, the configured chunk size, and the estimated chunk memory
footprint without decoding the point payload. That makes `--inspect` the
preferred first step for very large terrestrial scans.

For non-streamed formats, inspection reports also include an estimated import
memory footprint for the current in-memory builder path. If `--max-memory-mb`
is set and the estimate exceeds that limit, inspection records the same early
warning that conversion would use as a guardrail. E57 reports chunk memory
instead because conversion uses the streamed/chunked import path.

For directory conversion, supported input files are mirrored into the output
folder with `.opx` extensions. If `--report` is not provided, the converter
writes `conversion_summary.json` into the output directory.

## Supported Inputs

The converter currently routes through the unified point cloud import layer:

- LAS
- LAZ when OPX is built with `OPX_ENABLE_LAZ=ON`
- E57 when OPX is built with `OPX_ENABLE_E57=ON`
- XYZ/TXT/CSV style text files
- PTS
- PTX
- ASCII PLY
- Binary little-endian and big-endian PLY

The default build remains dependency-free. Optional LAZ and E57 backends fail
with clear messages when the user requests a conversion but OPX was built
without the corresponding backend.

## Conversion Options

Common workflow options:

- `--validate` validates each output OPX file after conversion.
- `--report report.json` writes a deterministic JSON job or batch report.
- `--summary` prints a compact conversion or inspection summary.
- `--recursive` enables recursive directory traversal.
- `--format auto|las|laz|e57|xyz|pts|ptx|ply` overrides auto detection.
- `--preset archive|viewer|exchange` applies a named conversion policy.
- `--compression none|rle|zstd` controls point-tile attribute stream
  compression.
- `--tiling fixed-grid|octree` selects the DatasetBuilder tiler.
- `--max-points-per-tile N` and `--max-octree-depth N` tune octree tiling.
- `--with-lod` generates deterministic per-tile LOD summaries.
- `--layout local|cloud` selects LocalOptimized or CloudOptimized block order.
- `--chunk-size N` controls E57 chunk decoding and the maximum LAS PointTile
  staging batch. The default is 250,000 points; the LAS working batch is also
  capped by `--max-points-per-tile`. Use a smaller value on memory-constrained
  machines.
- `--max-memory-mb N` adds an explicit memory guard. For E57 and LAS it
  applies to the estimated bounded chunk/tile working set; for current
  non-streamed formats it applies to the estimated in-memory import path.
  Without an explicit limit, OPX also
  applies a conservative available-RAM guard to avoid late `std::bad_alloc`
  failures on very large non-streamed imports. Reports include
  `memory_guard_limit_bytes` and `memory_guard_source` so GUI and scripted
  workflows can distinguish explicit user limits from the automatic guard.
  Reports also include process peak resident memory when the platform exposes
  it, giving large conversion runs a simple before/after memory diagnostic.
- `--temp-dir PATH` stores staged chunk payloads outside the output directory.
- `--viewer-compression none|zstd` controls viewer-preset compression. The
  default is `none` because the browser viewer does not decode ZSTD yet.
- `--resume-report PATH` is accepted as a documented placeholder for future
  resumable conversion; current builds record the option but start from the
  beginning.

Text input options are forwarded to the point cloud import facade:

- `--delimiter auto|space|comma|semicolon|tab`
- `--has-header`
- `--columns x,y,z,intensity,red,green,blue,classification,gps_time`
- `--crs EPSG:xxxx`
- `--scale 0.001`

## Validation

`--validate` performs a post-conversion OPX validation pass and records the
result in the job report. A validation failure makes the conversion job fail
cleanly and leaves the error in the report JSON.

The converter writes a same-directory `<output>.partial` file and publishes it
to the requested output path only after writing and optional validation have
completed. Publishing uses an atomic replacement operation on supported local
filesystems. A failed conversion removes its staged file and does not replace
an existing output. A stale `.partial` file left by a process or machine crash
is removed when the same conversion is retried. Reports expose this lifecycle
through `output_commit_status` (`writing staged output`, `staged`, `committed`,
or `discarded after failure`). The output filesystem must have enough free
space for the complete new file; atomic publication does not make conversion
resumable and does not avoid temporarily retaining an older output file.
The library rejects an output path that resolves to the input file, as well as
an input path that collides with the internal `<output>.partial` staging path.
This check applies to CLI, GUI, and direct `convert_pointcloud_file` callers so
a path typo cannot replace or remove the source dataset.

The Windows GUI Cancel button uses cooperative cancellation. Import readers
poll at bounded point/chunk intervals, and final OPX assembly polls while
copying staged payloads. A cancelled job reports `cancelled: true`, removes the
`.partial` output, and leaves any existing destination file unchanged. Library
callers can provide `PointCloudImportOptions::cancellation_requested`; returning
`true` raises `ImportCancelledError` at the next safe checkpoint.

Large LAS, LAZ, text, and PLY imports publish progress at staging batch
boundaries rather than for every point. The default 250,000-point chunk keeps
GUI/report updates useful while avoiding progress logging as a conversion
hotspot. Library LAS callers can use `LasImportOptions::progress_callback`.

For broad release smoke coverage, the `opx_release_check` target includes LAS
conversion, PTS conversion, batch conversion, inspect mode, and optional E57
fixture conversion when `OPX_ENABLE_E57=ON` and `OPX_E57_TEST_FILE` are set.
The optional `opx-converter` E57 fixture uses `--preset viewer` and asserts
that the report is viewer-ready with a compact LodSummary, so large-regression
testing exercises the recommended Converter-to-Viewer workflow rather than
only a valid OPX container.

For E57 imports, reports include preflight diagnostics before point payloads are
fully decoded: detected format, scan count, image count, per-scan declared point
counts, chunk size, and an estimated chunk memory footprint. If an E57 import
runs out of memory or fails during payload decoding, the converter still writes
those diagnostics to the report where possible.

Reports are written incrementally during long-running conversions when
`--report` is provided. The JSON includes `progress_phase`,
`progress_percent`, `max_memory_mb`, `temp_dir`, `chunk_size`, and
`estimated_chunk_memory_bytes`, `estimated_temp_storage_bytes`,
`available_temp_storage_bytes`, `memory_guard_limit_bytes`, and
`memory_guard_source`. On supported platforms the report also includes
`process_peak_resident_memory_bytes` and
`process_peak_resident_memory_source`. This is a process-wide peak memory
measurement, not an exact per-stage allocation total, but it is useful for
comparing repeated large E57/LAZ/LAS conversion runs on the same machine.
Completed jobs also report `input_file_size` and `input_mib_per_second`; the
latter uses the measured import/write phase and helps distinguish source read
or decode limits from output analysis, validation, and final commit costs.
`output_commit_status` records whether the staged OPX was published or
discarded.
Preflight diagnostics such as detected format, declared point count, memory
estimate, and backend warnings are preserved in the report even if the later
payload import fails.

For viewer-preset conversions, the summary and GUI distinguish the full
converted point count from the browser viewer's initial resident overview. A
large OPX file may contain every source point while the viewer initially
decodes only a spatially distributed point/tile budget for responsiveness. In
that case the converter prints `viewer_display_note` and the report warning
explains that `viewer_estimated_overview_points` is not a conversion loss. Use
`opx-validate`, `opx-info --summary`, or `opx-benchmark` to verify the full
PointTile count and payload sizes.

## Relationship To Other Tools

`opx-import-pointcloud` remains the low-level import CLI and is useful for
testing parser behavior directly. `opx-converter` is the recommended workflow
for users because it combines import, presets, validation, reports, batch
processing, and future viewer-oriented conversion policy in one command.

