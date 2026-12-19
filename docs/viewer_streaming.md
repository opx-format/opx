# Viewer Streaming

The OPX 0.7.0-dev Interactive Viewer uses the browser File API as a local
range reader. The viewer opens a file in two phases:

1. Read Superblock, RootDirectory, Metadata, CRS, and SpatialIndex with
   `File.slice()`.
2. Read PointTile payload ranges only when they are selected for residency.

This avoids copying an entire multi-gigabyte OPX file into browser memory during
dataset open. The current tile scheduler is still intentionally conservative,
but it now includes:

- approximate frustum/front-facing visibility against SpatialIndex node boxes
- distance-based request priority from the active camera
- LOD ordering preferences for `auto`, `full`, and `coarse`
- duplicate request suppression
- resident point and resident tile budgets
- budgeted overview sampling that selects a spatially distributed subset of
  tiles for first paint instead of reading every tile in very large files
- a default first-paint budget of 500,000 rendered points from up to 64
  representative tiles
- LRU cache helper coverage for the next persistent browser cache step
- visible, queued, loading, resident, and evicted tile diagnostics
- debounced camera-driven tile refresh when the current resident set leaves
  visible tiles queued
- stale tile-load suppression so a slow background load cannot overwrite a
  newer view or settings change

The Performance panel reports FPS, frame time, visible tiles, resident tiles,
queued tiles, loading tiles, evicted tiles, rendered points, GPU buffer count,
GPU memory estimate, selected overview tiles, selected source points, and total
source point count, effective point draw mode, and the browser-reported
storage-buffer limit.

The WebGPU renderer has two point paths. `Large points` expands each point to a
screen-space quad, which is useful for inspection but expensive. `Fast 1px`
uses native point-list rendering. `Auto` keeps small datasets in the large-point
path and switches large resident point sets to the fast path, which is safer on
onboard graphics.

Resident point GPU buffers are intentionally compact for integrated GPUs and
large local files: positions are uploaded as tightly packed `x/y/z` `Float32`
triples and colors as packed RGBA8 values. This keeps the main point cloud GPU
footprint near 16 bytes per resident point, excluding debug line buffers. The
CPU resident color array uses the same packed RGBA8 representation and position
uploads use the normalized `Float32` array directly, avoiding a second full
position/color packing allocation during each cache refresh.

Decoded PointTiles remain in a bounded LRU cache across camera-driven
visibility refreshes. Entries are keyed by tile UUID and overview sample stride,
so sampled and full-resolution data cannot be mixed. The cache follows the
current resident tile and point budgets; the Performance panel reports cache
hits, misses, evictions, resident tiles, and resident points.
When a camera refresh resolves to the same decoded tile objects, the Viewer
updates visibility/cache diagnostics without rebuilding normalized point arrays
or replacing WebGPU buffers.

During active orbit, pan, zoom, or fly navigation, the renderer draws an evenly
distributed subset capped near 200,000 resident points. The sampling happens in
the vertex shader through an index stride; it does not copy or mutate point
buffers. After 140 ms without camera input, the next frame returns to full
resident density. The Performance panel exposes the current interaction stride.

The renderer clears the viewport even before point buffers are available, so
background and bounding-box toggles remain visibly responsive during loading or
after failed loads. If WebGPU is unavailable, the viewer automatically falls
back to the software canvas renderer instead of leaving a black viewport.

Large-file regression checks should use `npm run smoke:opx-range -- file.opx`
instead of `npm run smoke:opx -- file.opx`. The normal parser smoke reads the
whole file into Node memory; the range smoke exercises the viewer range-reader
path and loads only a bounded tile/point budget. Override the local smoke budget
with `OPX_VIEWER_SMOKE_MAX_TILES` and `OPX_VIEWER_SMOKE_MAX_POINTS`. Set
`OPX_VIEWER_SMOKE_LOD_MODE=auto` to exercise the budgeted overview-sampling
path against large local OPX files.

Future streaming work will add precise frustum planes, screen-space error LOD
selection, asynchronous background loading, persistent browser cache state,
network-backed HTTP range readers, and browser ZSTD decoding.
