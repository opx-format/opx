# Converter Reports

`opx-converter` writes deterministic JSON reports for single-file and batch
conversions. Reports are intentionally small and dependency-free so they can be
used by scripts, CI jobs, and future GUI import workflows.

## Job Report

A single-file report contains:

- `input_file`
- `output_file`
- `output_commit_status`
- `cancelled`
- `detected_format`
- `point_count`
- `declared_point_count`
- `point_count_status`
- `scan_count`
- `image_count`
- `imported_attributes`
- `skipped_attributes`
- `crs_status`
- `external_dependency_status`
- `streaming_status`
- `warnings`
- `conversion_seconds`
- `import_seconds`
- `output_analysis_seconds`
- `validation_seconds`
- `output_commit_seconds`
- `points_per_second`
- `input_file_size`
- `input_mib_per_second`
- `output_mib_per_second`
- `point_tile_payload_mib_per_second`
- `progress_phase`
- `progress_percent`
- `progress_update_count`
- `incremental_report_write_count`
- `chunk_size`
- `max_memory_mb`
- `temp_dir`
- `estimated_chunk_memory_bytes`
- `estimated_import_memory_bytes`
- `estimated_temp_storage_bytes`
- `available_temp_storage_bytes`
- `memory_guard_limit_bytes`
- `memory_guard_source`
- `process_peak_resident_memory_bytes`
- `process_peak_resident_memory_source`
- `tile_strategy`
- `max_points_per_tile`
- `spatial_grid_cells_per_axis`
- `spatial_grid_nominal_cell_count`
- `spatial_grid_non_empty_cells`
- `point_tile_chunk_count`
- `tile_count`
- `total_point_tile_payload_bytes`
- `average_tile_payload_bytes`
- `largest_tile_payload_bytes`
- `largest_tile_point_count`
- `average_tile_point_count`
- `viewer_overview_point_budget`
- `viewer_overview_tile_budget`
- `viewer_overview_payload_budget_bytes`
- `viewer_selected_overview_tiles`
- `viewer_selected_overview_source_points`
- `viewer_selected_overview_payload_bytes`
- `viewer_overview_sample_stride`
- `viewer_estimated_overview_points`
- `viewer_largest_startup_payload_bytes`
- `lod_summary_block_count`
- `lod_summary_payload_bytes`
- `largest_lod_summary_payload_bytes`
- `lod_summary_status`
- `viewer_ready`
- `validation_result`
- `validation_ok`
- `success`
- `error`

Example:

```json
{
  "detected_format": "las",
  "point_count": 120000,
  "scan_count": 0,
  "image_count": 0,
  "crs_status": "EPSG:26917",
  "validation_result": "valid",
  "success": true
}
```

## Batch Report

A directory conversion report contains:

- `input_directory`
- `output_directory`
- `converted_jobs`
- `failed_jobs`
- `total_point_count`
- `process_peak_resident_memory_bytes`
- `process_peak_resident_memory_source`
- `conversion_seconds`
- `points_per_second`
- `jobs`

Each entry in `jobs` is the same structure as a single-file job report.

## Inspection Reports

Inspection mode uses the same job report shape but does not write an OPX file.
The `validation_result` field is `inspect only`. For dependency-backed formats
such as LAZ and E57, full counts and metadata may require actual import when
the backend is enabled.

## Stability

Report JSON field names are intended to be stable for the 0.6.0 development
line. New fields may be added, but existing fields should not be renamed
without a changelog note.

When `--report` is provided, 0.6.0-dev builds update the report incrementally
during long conversions. Failed large imports should preserve detected format,
declared point count when known, progress phase, chunk settings, memory/temp
diagnostics, warnings, and error text whenever the failure happens after
converter startup.

`output_commit_status` describes the transactional output lifecycle. The
converter writes `<output>.partial` beside the requested output, validates that
staged file when requested, and atomically replaces the final path only after
success. A report can therefore distinguish `writing staged output`, `staged`,
`committed`, and `discarded after failure`. Failure does not replace an
existing output file.

The phase timings make large conversion bottlenecks observable without a
profiler. `import_seconds` covers source decoding, spatial staging, PointTile
creation, and initial OPX serialization. `output_analysis_seconds` covers the
post-write directory/layout diagnostics, `validation_seconds` covers optional
full output validation, and `output_commit_seconds` covers the final atomic
replacement of the requested destination. The phase values are additive
diagnostics and may not sum exactly to `conversion_seconds` because report I/O,
progress callbacks, setup, and cleanup are measured only by the total.

Long-running jobs continue to deliver every in-process progress callback, but
incremental JSON report rewrites are rate-limited to at most four per second
plus major phase transitions and the final result. High-frequency
`chunk_import`/`tile_write` transitions remain rate-limited. This prevents very
small chunk sizes from turning diagnostic file I/O into a conversion
bottleneck.

Cancelled conversions retain partial diagnostics with `cancelled` set to true,
`progress_phase` set to `cancelled`, and `output_commit_status` set to
`discarded after cancellation`.

If an import produces fewer points than the source declared during preflight,
the warning list includes an explicit partial-import message. This is intended
to make skipped malformed rows, unsupported E57 records, non-Cartesian scans,
or backend filtering visible in both CLI and GUI workflows.
The `point_count_status` field is the machine-readable version of that check:
`declared_only` means preflight counted source records but conversion has not
finished or failed before payload writing, `matched` means the output PointTile
count equals the declared source count, `partial` means fewer points were
written than declared, `exceeds_declared` is a defensive anomaly state, and
`unknown` means the source did not expose a reliable declared point count.

`estimated_chunk_memory_bytes` records the active bounded decode or point
batch. `estimated_import_memory_bytes` is the estimated active point-batch
working set. For large E57/LAS/LAZ/PLY/PTS/PTX/XYZ/CSV inputs this is bounded
by the configured chunk/tile limit; small generic inputs may use one spatial
builder batch.
`estimated_temp_storage_bytes` estimates temporary staging storage used by
chunked imports, especially E57 spatial-grid staging. It is a planning value,
not an exact final file size: it includes staged point records, staged PointTile
payloads, and padding/header overhead. Large E57 jobs should have at least this
much free space in the selected `temp_dir` or output directory.
`available_temp_storage_bytes` records the free bytes observed for the actual
temporary staging directory once the output path is known. It is `0` for
inspect-only reports or when the platform cannot report filesystem capacity.
If it is lower than the nonzero estimate, dependency-backed and generic
staging paths stop before point decoding and preserve both values in the
failure report.
`memory_guard_limit_bytes` is the effective fail-early memory ceiling when one
is available. `memory_guard_source` is `explicit` for `--max-memory-mb`,
`automatic` for the default available-RAM guard used by bounded and small
in-memory imports, and `none` when no guard was applicable. These fields
make failed large LAS, LAZ, PLY, PTS, PTX, XYZ, and CSV attempts actionable
without interpreting error text.
`external_dependency_status` records whether an optional backend was used or
missing, for example an E57 backend name, LASzip for LAZ, or `none` for
dependency-free formats. `streaming_status` records the active import path,
such as `E57 chunked reader`, `LAS chunked staged PointTiles`,
`LAZ chunked staged PointTiles`, or
`XYZ chunked staged PointTiles`. Small generic inputs may still report
`line-by-line parse with in-memory tile build`. These fields are also shown by
the CLI and GUI so long jobs expose whether they are using the memory-safe
chunked path or a guarded in-memory builder path. `skipped_attributes`
preserves unsupported source
attributes separately from general warnings.
`process_peak_resident_memory_bytes` records the process lifetime peak resident
memory observed by the platform while the report is written. The value is
process-wide, so it is best read as a local diagnostic for the converter run
rather than as an exact per-job allocator total. `process_peak_resident_memory_source`
identifies the platform source, for example `windows_peak_working_set`,
`getrusage_ru_maxrss`, or `unavailable`.
`tile_strategy` is a compact description of the PointTile construction path,
for example `dataset_builder_staged_point_tile_payloads`, `spatial_grid`, or
`sequential_chunks`. LAS, LAZ, and large generic viewer/multi-cell imports
report `external_spatial_grid` and populate the same spatial-grid count fields
used for E57 diagnostics.
`max_points_per_tile` records the requested PointTile point budget used by
viewer/cloud presets. LAS, LAZ, and large generic imports report
`point_tile_chunk_count` for bounded staged tiles. Chunked E57 and spatially
staged generic imports additionally report
`spatial_grid_cells_per_axis`, `spatial_grid_nominal_cell_count`,
`spatial_grid_non_empty_cells`, and `point_tile_chunk_count`. These values make
large E57 jobs easier to diagnose: a viewer-oriented conversion should normally
show spatial-grid staging, a reasonable non-empty cell count, and final
PointTile chunks capped near the configured point budget.

The tile and viewer overview fields explain large-file behavior after
conversion. In Viewer presets, `viewer_overview_sample_stride` and
`viewer_estimated_overview_points` estimate the initial browser overview.
`viewer_overview_tile_budget` and `viewer_overview_payload_budget_bytes` mirror
the current Viewer resident-tile and range-read budgets used for first paint.
`viewer_selected_overview_tiles`, `viewer_selected_overview_source_points`, and
`viewer_selected_overview_payload_bytes` describe the spatially distributed
tile subset used for that estimate; the full source point count remains in
`point_count`.
`viewer_largest_startup_payload_bytes` records the largest front-loaded block
that the current browser Viewer reads before PointTile payloads, usually CRS,
Metadata, or SpatialIndex. `LodSummary` remains range-readable near the front
of viewer-oriented files, but the current WebGPU Viewer does not parse dense
LOD sample lists during first paint. `lod_summary_status` is `none`, `compact`,
or `large`; the large threshold matches `opx-check-layout --profile viewer` and
is currently 64 MiB for the largest LodSummary payload. `viewer_ready` is a
conservative summary of current browser-viewer profile compatibility: it is
false if the output is missing a LodSummary block, has oversized actual startup
blocks, oversized PointTile payloads, or PointTile compression that the viewer
cannot decode.
Files with `viewer_ready=false` may still be valid OPX containers and may still
open, but they should be regenerated with `--preset viewer` or `--with-lod`
before treating the browser view as the preferred large-dataset workflow. A
large source file may therefore validate with the full `point_count` while the
Viewer initially decodes a smaller, spatially representative resident point
set.

When `viewer_estimated_overview_points` is below the full `point_count` or the
selected overview tile count is below `tile_count`, the report warning list
includes an explicit note that the Viewer initial overview is budgeted. This is
diagnostic wording only: it means the generated OPX contains the full source
point count, while the Viewer starts with a fast preview governed by point and
tile budgets.

Throughput fields are derived after each conversion finishes:
`points_per_second` is `point_count / conversion_seconds`,
`input_mib_per_second` is the source file size divided by the measured import
phase duration,
`output_mib_per_second` uses the final OPX file size, and
`point_tile_payload_mib_per_second` uses only PointTile payload bytes. They are
intended for comparing repeated local conversion runs on the same machine and
storage device. Batch reports include aggregate `points_per_second` across all
converted jobs.
