# Benchmarking

`opx-benchmark` is a small diagnostic tool for large dataset readiness. It
measures:

- dataset open time
- RootDirectory block count
- SpatialIndex node count
- PointTile count
- largest block payload
- LodSummary block count, total payload bytes, largest payload bytes, and
  compact/large status
- largest PointTile payload and point count
- total PointTile payload bytes
- average PointTile payload bytes
- average PointTile point count
- Int32 and Int64 position-tile counts, actual uncompressed position-stream
  bytes, and bytes saved against an all-Int64 baseline
- PointTile stream compressed and uncompressed byte totals
- PointTile compression ratio, reported as compressed bytes divided by
  uncompressed bytes
- estimated Viewer overview tile budget, sample stride, selected source point
  count, and resident overview point count
- estimated viewer memory for the selected tile budget, split into decoded
  PointTile stream bytes and compact GPU buffer bytes
- full-root bbox query time when a SpatialIndex exists
- time to read and decode the first N PointTiles
- streamed point count
- streamed PointTile payload bytes
- approximate streamed payload throughput in MiB/s
- approximate decoded point throughput in points/s

Example:

```sh
opx-benchmark --stream-tiles 16 --viewer-point-budget 500000 --viewer-tile-budget 64 --json benchmark.json scan.opx
```

The JSON output is deterministic enough for smoke tests and trend tracking, but
it is not a substitute for production-scale performance benchmarking. Always
record machine, storage device, build type, optional compression backends, file
size, tile count, and point count when comparing results.

For viewer planning, `--stream-tiles N` drives the reported
`estimated_viewer_memory_bytes` for detailed tile residency. The estimate is
intentionally conservative: decoded stream bytes plus roughly 16 render-buffer
bytes per selected point. It is a planning signal, not a replacement for
browser memory profiling. The JSON also reports
`estimated_viewer_decoded_stream_bytes` and
`estimated_viewer_gpu_buffer_bytes` so CPU-side decode pressure and GPU
resident buffer pressure can be tracked independently.

The streaming fields `streamed_payload_bytes`,
`stream_payload_mib_per_second`, and `stream_points_per_second` describe the
first `--stream-tiles` PointTile payloads read and decoded by the current build.
They are useful for comparing storage, compression, and tile sizing changes on
the same machine. Treat them as trend diagnostics, not absolute hardware
benchmarks.

The position-width fields make lossless tile locality measurable. A high
`int32_position_tile_count` is expected for normally sized spatial tiles;
`int64_position_tile_count` remains valid for unusually wide tiles. The
`position_stream_bytes_saved_vs_int64` value describes raw position-stream I/O
avoided by narrow local deltas before any optional compression is considered.

`--viewer-point-budget N`, `--viewer-tile-budget N`, and
`--viewer-payload-budget-mb N` mirror the Viewer overview budgets. If a dataset
has more selected source points than the point
budget, the benchmark reports
`selected_viewer_overview_tiles`,
`selected_viewer_overview_source_points`,
`selected_viewer_overview_payload_bytes`,
`estimated_viewer_overview_sample_stride`,
`estimated_viewer_overview_point_count`, and
`estimated_viewer_overview_memory_bytes`. The overview memory total is also
split into `estimated_viewer_overview_decoded_stream_bytes` and
`estimated_viewer_overview_gpu_buffer_bytes`. These fields explain Alpha/Beta
viewer behavior where a spatially distributed tile subset is selected for first
paint and only every Nth source point from that subset is decoded for the first
responsive overview. `selected_viewer_overview_payload_bytes` is the actual
PointTile payload I/O required before in-tile sampling, while decoded/GPU values
describe the smaller resident result.

The default payload budget is 128 MiB. Selection remains spatially distributed
and always keeps at least one tile, even when that tile is larger than the
budget.

`lod_summary_status` is computed only from RootDirectory payload sizes, so it
does not require reading the LOD payload. New viewer-oriented files cap generated
LOD sample lists and should normally report `compact`. A `large` value means an
older or custom file contains a LodSummary payload above the diagnostic
threshold; current viewers can still skip that payload at first paint, but
LOD-aware clients may pay a large range-read cost. Regenerate the file with the
current converter when compact LOD summaries are required.
