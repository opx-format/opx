# Large Dataset Workflow

Recommended workflow:

```text
E57 / LAZ / LAS / PTS / PTX / PLY / XYZ / CSV
  -> opx-converter --preset viewer
  -> opx-check-layout --profile viewer
  -> opx-benchmark
  -> OPX Viewer
```

For very large E57 projects, start with:

```sh
opx-converter scan.e57 scan.opx --preset viewer --chunk-size 250000 --max-memory-mb 2048 --validate --summary --report scan.json
```

Useful knobs:

- `--chunk-size N`: number of E57 or LAZ points decoded per chunk and upper
  bound for one staged LAS, XYZ/CSV, PTS, PTX, or PLY PointTile batch. Smaller
  chunks reduce peak memory pressure. Larger chunks are not necessarily faster:
  backend decode, cache behavior, temporary staging, and storage latency all
  matter. Start with the 250,000-point default and compare report
  `input_mib_per_second`, `points_per_second`, and peak resident memory before
  increasing it.
- `--max-memory-mb N`: guardrail for estimated chunk memory on E57, LAS, and
  LASzip-backed LAZ, plus the bounded generic point batch used for PLY, PTS,
  PTX, XYZ, and CSV. If the estimate exceeds the limit, conversion stops before
  reading the full payload into memory. Reports expose
  `memory_guard_source` (`explicit` or `automatic`) and
  `memory_guard_limit_bytes` so long-running automation can explain exactly why
  a large conversion was allowed or rejected.
- `--temp-dir PATH`: directory for staged chunk PointTile payloads.
  OPX compares the estimated staging requirement with available space before
  decoding E57/LAS/LAZ or parsing a large generic payload and fails early when
  the selected filesystem is clearly too small.
- `--preset viewer`: cloud layout, adaptive octree, LOD, uncompressed viewer
  streams.
- `--preset archive`: maximum preservation/integrity orientation.
- `--preset exchange`: balanced default for interchange.

Reports are updated incrementally for long-running conversions. If a conversion
fails, the JSON report should still include detected format, progress phase,
declared points, scan count when known, chunk size, memory estimate, warnings,
and the error.

The final OPX path is transactionally published. Conversion writes a
same-directory `.partial` file, runs optional validation against that staged
file, and only then replaces the requested output. This protects an existing
multi-gigabyte OPX from a failed retry and prevents incomplete output from
appearing under the final filename. Plan storage for both the existing output
and the complete staged replacement when overwriting a large dataset. This is
failure-safe publication, not resumable conversion; a future milestone will
add checkpointed restart support.

Long-running jobs are cooperatively cancellable. Readers poll cancellation at
chunk or 4K-point intervals, while final staged payload copies poll every 64
KiB. Cancellation may wait for the current backend read call to return, but it
does not commit partial output or destroy a previously valid destination.

Current large-data memory behavior:

- E57 uses the chunked path and stages PointTile payloads in a temporary
  directory before writing the final OPX. When scan bounds are available, OPX
  bins decoded chunks into a streamed spatial grid first and then writes
  bounded PointTiles from those cell files. This keeps memory bounded while
  making Viewer/Cloud presets spatially coherent instead of pure scan-order
  chunks. A 64-handle LRU cache keeps active cell streams open across decoded
  chunks, with 64 KiB buffers per handle; this bounds file descriptors and
  avoids repeated open/close overhead on large scans. E57 PointTiles are
  serialized once directly to staging; their actual file sizes are consumed by
  DatasetBuilder, avoiding a duplicate in-memory stream preparation pass.
- LAS reads point records into bounded batches, writes complete PointTile
  payloads to the selected temporary filesystem, and transfers those payloads
  to DatasetBuilder without retaining the full source point set. The working
  batch is capped by the smaller of `--chunk-size` and
  `--max-points-per-tile`. Viewer and multi-cell imports use an external
  spatial grid before PointTile materialization, so useful query locality does
  not depend on LAS record order. A fixed one-cell import keeps the faster
  source-order path.
- Large PLY, PTS, PTX, XYZ, and CSV viewer/multi-cell imports first compute
  integer bounds, then stream a second parse into temporary spatial-grid cell
  files. Variable attribute records are encoded explicitly little-endian and
  written as one bounded record per point; no compiler structs are dumped.
  Cells are materialized into PointTiles capped by `--max-points-per-tile`,
  and DatasetBuilder consumes those payloads without
  retaining the complete point set. The working batch is capped by the smaller
  of `--chunk-size` and `--max-points-per-tile`. Small inputs retain the
  original spatial DatasetBuilder path. A fixed grid with one cell per axis
  retains the faster source-order chunk path when spatial reordering is not
  requested. Preflight scans declared/candidate point counts where practical
  and records `estimated_import_memory_bytes`; spatial generic imports trade an
  additional sequential parse and temporary cell I/O for bounded memory and
  useful range-query locality.
  Malformed text-row details are capped at 100 retained entries while metadata
  preserves the total malformed-row count.
  Text tokenization and floating-point conversion are locale-independent,
  allocation-aware hot paths; always benchmark Release builds because an
  unoptimized CMake build can substantially understate converter throughput.
- Spatial-cell staging for E57, LAS/LAZ, PLY, PTS, PTX, XYZ, and CSV uses
  bounded 64 KiB input/output buffers. The buffer set remains bounded by the
  64-handle LRU limit, reducing small field-level filesystem operations without
  making memory usage depend on source point count.
- LAZ streams LASzip decompression into bounded batches and uses the same
  external spatial-grid staging as LAS for viewer and multi-cell imports. OPX
  preflights the LAS-compatible public header to estimate chunk memory and
  honor `--max-memory-mb`. The materialization batch is capped by the smaller
  of `--chunk-size` and `--max-points-per-tile`; temporary storage scales with
  staged payload size plus compact spatial-cell records.

The `--resume-report` option is accepted as a documented placeholder for future
resumable conversion. Current 0.7.0-dev builds record the intent but still start
conversion from the beginning.

Reports include `tile_strategy`. For current large E57 imports this is usually
`spatial_grid`; if an E57 file does not expose usable bounds, OPX falls back to
`sequential_chunks` and records a warning. LAS, LASzip-backed LAZ, and large
text, PTS, PTX, and PLY viewer/multi-cell imports report
`external_spatial_grid`; a fixed one-cell import reports `sequential_chunks`.
Small generic inputs that fit in one batch report
`dataset_builder_staged_point_tile_payloads` while using the spatial builder.

## Viewer Validation

For local large-dataset viewer checks:

```sh
opx-check-layout output_viewer.opx --profile viewer
opx-benchmark output_viewer.opx --stream-tiles 32 --json benchmark.json
cd viewer
npm run dev
```

`opx-check-layout --profile viewer` prints point and tile diagnostics in
addition to pass/fail messages:

- `viewer_point_count`
- `viewer_tile_count`
- largest viewer startup block payload size
- LodSummary payload bytes, largest LodSummary payload bytes, and compact/large
  status
- largest and average PointTile payload size
- largest and average PointTile point count
- `viewer_overview_tile_budget`
- `viewer_overview_payload_budget_bytes`
- `viewer_selected_overview_tiles`
- `viewer_selected_overview_source_points`
- `viewer_selected_overview_payload_bytes`
- `viewer_overview_sample_stride`
- `viewer_estimated_overview_points`

For very large files this explains why the Viewer may initially show a
budgeted overview instead of every source point. The current default Viewer
first-paint budget is 500,000 rendered overview points from up to 64
representative spatial tiles. The file still contains the full point count, and
detailed/full loading remains controlled by Viewer settings.
The reported viewer startup block size refers to blocks the current browser
Viewer reads before PointTiles: CRS, Metadata, and SpatialIndex. `LodSummary`
blocks are still written near the front for range-readable LOD workflows, but
the current WebGPU Viewer skips dense LOD summary payloads during first paint.
If the checker reports an oversized viewer startup block, reduce dense metadata
or index payloads before distribution. If `viewer_lod_summary_status` is
`large`, the file can still be viewer-ready, but LOD-aware clients may pay a
large range-read cost. Regenerate with the current converter to get capped,
compact LOD summary payloads.

The converter, `opx-check-layout --profile viewer`, the benchmark, and the
Viewer all apply both tile and payload budgets to the same evenly distributed
overview policy. `opx-benchmark` reports the planning fields in JSON via
`viewer_tile_budget`, `selected_viewer_overview_tiles`,
`selected_viewer_overview_source_points`,
`selected_viewer_overview_payload_bytes`,
`estimated_viewer_overview_sample_stride`,
`estimated_viewer_overview_point_count`, and
`estimated_viewer_overview_memory_bytes`. The overview memory total is split
into `estimated_viewer_overview_decoded_stream_bytes` for sampled decoded
PointTile streams and `estimated_viewer_overview_gpu_buffer_bytes` for the
Viewer's compact resident position/color buffers. Detailed tile residency uses
the same split through `estimated_viewer_decoded_stream_bytes`,
`estimated_viewer_gpu_buffer_bytes`, and `estimated_viewer_memory_bytes`.
Its `open_seconds` value follows the lightweight viewer path: Superblock,
RootDirectory, SpatialIndex, and PointTile metadata are inspected without
parsing optional dense LodSummary payloads. `stream_seconds` is therefore the
more useful value for comparing PointTile payload size and storage throughput.
Use `streamed_payload_bytes`, `stream_payload_mib_per_second`, and
`stream_points_per_second` to track whether tile sizing, compression, or storage
changes improve the real PointTile read/decode path.

Open `output_viewer.opx`, lower the resident tile or point budget if the
browser becomes memory constrained, and confirm:

- dataset metadata opens before PointTile payloads are loaded
- the Performance panel reports selected/total overview tiles
- visible/resident/evicted tile counts update
- rendered point count stays under the selected budget
- bounding boxes, clipping, picking, and measurements remain responsive

Current 0.7.0-dev viewer streaming is still local-file based. It is designed to
validate viewer-ready layout decisions before production HTTP range streaming.

## Repeatable Local Workflow Check

Use the PowerShell harness when validating a real large OPX file after converter
or viewer changes:

```powershell
powershell -ExecutionPolicy Bypass -File scripts/run_large_opx_workflow_check.ps1 `
  -OpxFile output_viewer.opx `
  -BuildDir build `
  -ViewerSmoke `
  -ViewerTileBudget 64 `
  -ViewerPointBudget 500000 `
  -ViewerPayloadBudgetMb 128
```

The script runs `opx-validate`, `opx-check-layout --profile viewer`,
`opx-benchmark`, and optionally the browser viewer range smoke test. By
default it fails if the viewer profile does not report `viewer_ready: yes`, and
it asserts that benchmark JSON includes positive point, tile, and PointTile
payload counts. Use `-AllowViewerWarnings` only when collecting diagnostics for
a known non-viewer-ready file. It writes logs, benchmark JSON, and a compact
workflow summary under
`build/large-workflow-check/`. Large real files stay outside the repository,
but their diagnostics become repeatable and easy to attach to issue reports.
`-BuildDir`, `-ViewerDir`, and `-OutputDir` accept either repository-relative
paths or absolute paths, which lets CTest run the same harness from arbitrary
CMake build directories.

## Reproducible viewer check

Build the tools and create a deterministic point cloud without external data.

```sh
opx-build-synthetic --output synthetic.opx --points 100000 --tiles-per-axis 4 --with-rgb --with-intensity --with-classification --with-lod
opx-validate synthetic.opx
opx-info --summary synthetic.opx
```

Check the reported point total against the requested count and open the file in
the viewer. This exercises the container and viewer independently of optional
import backends. For E57 tests, compare the declared and imported counts and
inspect the converter report locally. Share only synthetic fixtures and
reviewed diagnostics.

Older OPX files produced before capped LodSummary generation may still validate
but can contain very large LodSummary payloads. Regenerate those files with the
current converter before using them as Viewer performance baselines.
