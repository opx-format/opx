# OPX Interactive Viewer

The [project profile](../docs/docsys_project.md) adds a WebGL 2 scene for
RGB caches, saved views, review points and meshes. Click Revit geometry to
inspect instance, type and linked IFC properties.

OPX Interactive Viewer is a static, browser-based WebGPU viewer for local
`.opx` files. It is intentionally separate from `opx-converter`: the viewer
loads OPX files only and does not import LAS, LAZ, E57, PLY, PTS, PTX, XYZ,
CSV, or other source formats.

Use `opx-converter` first to create an OPX file, then open that OPX file in the
viewer.

## Requirements

- A browser with WebGPU enabled.
- Node.js for local development.
- OPX files with uncompressed PointTile streams. RLE UInt8 attribute streams
  are supported. ZSTD-compressed streams are reported as unsupported in this
  browser build.

## Development

```bash
npm install
npm run dev
npm run typecheck
npm run build
npm run desktop:dev
npm run desktop:pack
npm run smoke:opx -- ../build/viewer-test-data/synthetic.opx
npm run smoke:opx-range -- ../build/viewer-test-data/synthetic-100k.opx
npm run test
```

The development server is static-hostable through Vite. No backend or native
dependency is required.

## Desktop App

The viewer can also be built as a standalone Windows desktop application using
Electron. This package opens a native app window; users do not need to start or
open a browser.

```bash
cd viewer
npm install
npm run desktop:pack
npm run desktop:smoke
npm run desktop:smoke:opx
```

The portable executable is written under `viewer/release/`. The desktop stage
is assembled directly from the installed Electron runtime, avoiding a Windows
archive-rename race seen with `electron-builder --dir`. `desktop:smoke` starts
the staged application invisibly and verifies that its renderer reaches a ready
state. `desktop:smoke:opx` additionally opens the generated synthetic fixture
through the native desktop range reader and waits for loaded point status. It
requires `../build/viewer-test-data/synthetic.opx`. For local testing without
packaging, run:

```bash
npm run desktop:dev
```

Use `File > Open OPX...`, drag/drop, or a startup argument to load an `.opx`
file:

```bash
npm run desktop:dev -- --open C:/path/to/dataset.opx
```

Packaged builds also accept `--open dataset.opx` and register `.opx` as an OPX
Dataset file association on Windows. The desktop app
uses a native range reader over the selected file path, so large OPX datasets
are still read lazily instead of being copied into memory at open time.
The desktop app starts in WebGPU mode by default and automatically falls back
to the software canvas renderer if WebGPU is unavailable. Use `View > Use
Software Renderer` only for debugging or older graphics drivers.

Desktop limitations match the browser viewer unless noted otherwise: OPX input
only, no conversion, no ZSTD stream decoding in the current viewer build, and
no image/vector/survey rendering yet.

## Current Features

- Local `.opx` file loading through the browser File API and drag/drop.
- Standalone desktop shell with native `File > Open OPX...` support.
- Range-based Superblock, RootDirectory, Metadata, CRS, and SpatialIndex
  parsing through `File.slice()`.
- Lazy PointTile payload reads with visible-tile scheduling, distance priority,
  resident tile budget, and resident point budget.
- Controlled parallel PointTile reads. The viewer decodes a small number of
  selected tile payloads concurrently so local SSD and desktop range-reader
  workflows are faster without creating an unbounded memory spike.
- Large-dataset overview sampling: when total point count exceeds the resident
  point budget, Auto/Coarse LOD modes load a spatially distributed subset of
  SpatialIndex tiles, bounded by the resident tile budget. The default first
  paint budget is 500,000 rendered points from up to 64 representative
  tiles and at most 128 MiB of selected PointTile payloads, so multi-GB files
  do not need to read every PointTile before display.
- Explicit Viewing scope notices: the Dataset and Performance panels distinguish
  between a budgeted overview, a view-dependent detail cache, and fully loaded
  selected detail so a partial display is not mistaken for a failed conversion.
- Progressive preview during tile loading: after the first resident tiles are
  decoded, the Viewer renders a partial overview while remaining tiles continue
  loading.
- Point cloud rendering with native WebGPU. The default `Overview` and `Detail`
  presets use visible large-point splats first, which is safer on integrated
  graphics and avoids a black first frame caused by fragile one-pixel point
  rendering. `Fast 1px` remains available for maximum throughput once the file
  is framed and visible. Resident point GPU buffers are compact: positions use
  three `Float32` values and colors are uploaded as packed RGBA8, for roughly
  16 bytes per point before debug/bounding-box buffers. The CPU resident color
  array is packed identically, and GPU uploads reuse the normalized position
  array without another full point-buffer copy.
- A bounded, sample-stride-aware decoded-tile LRU reuses PointTiles across
  camera refreshes. The Performance panel shows cache hits, misses, evictions,
  resident tiles, and resident points.
- Full-detail, uncompressed Int32 position and numeric attribute streams use
  aligned typed views over the checked tile range instead of duplicate decode
  arrays. Sampled overviews and Int64 streams keep explicit conversion paths.
- Camera refreshes that retain the same decoded Tile set do not rebuild CPU
  point arrays or replace GPU buffers.
- Render modes for RGB, intensity grayscale, classification colors, height, and
  simple scalar attributes.
- Orbit camera, basic fly keyboard controls, fit/reset/top/front/side commands,
  point size control, background toggle, and bounding-box toggle.
- Interaction-driven rendering: the Viewer redraws while the camera or render
  settings change and leaves the GPU idle when the image is stationary. Orbit
  drags do not trigger the resident-point CPU picker when the mouse is released,
  and stale camera-driven tile loads stop scheduling additional range reads.
  Camera motion temporarily draws an evenly distributed GPU-side subset capped
  near 200,000 points, then returns to full resident density after motion stops.
- Resident-point CPU picking with point coordinate and attribute inspection.
- Distance and polyline measurement using picked points.
- Axis-aligned clipping box with invert mode and shader-side clipping in the
  WebGPU renderer.
- Layer model with visibility toggles, currently grouped by `scan_id` when
  available and otherwise by a fallback all-points layer.
- PNG screenshot export for the current viewport.
- Live performance panel for presented FPS, presented frame time,
  loaded/visible/resident/evicted
  tiles, queued tiles, loading tiles, rendered points, GPU buffer count, and
  estimated GPU memory. Large overview loads also report selected overview
  tiles, sampling stride, selected source points, total source point count,
  effective point draw mode, adapter/canvas diagnostics, presented frame count,
  last render error, and the browser-reported storage-buffer limit.
- Debug panel for tile count, LOD levels, loaded/visible nodes, renderer origin,
  coordinate range, overview sampling state, and tile bounds.
- Streaming presets, cache budget, resident tile budget, and LOD mode controls
  for large-dataset debugging. `Overview` is the fast startup path, `Detail`
  loads full-resolution points for a larger resident tile cache, and `Full
  visible` disables the point budget while still allowing the user to stop
  before loading an impractically large dataset.
- Overview I/O budget control limits selected PointTile payload traffic before
  in-tile sampling. At least one tile is retained even when a single tile is
  larger than the budget.
- Clear errors for unsupported OPX versions, missing point tiles, truncated
  payloads, unsupported compression, and unavailable WebGPU.

## Large Dataset Viewing Scope

For very large OPX files, the Viewer intentionally avoids loading every tile
before first display. If the Dataset panel says **Budgeted overview**, the
display is a spatially distributed preview sampled from selected source tiles.
If it says **View-dependent detail cache**, only the currently prioritized
resident tiles are loaded. Both modes are normal and do not mean the converter
lost data.

The large-dataset Overview is hybrid and camera-aware. It keeps half of the
resident Tile budget distributed across the full project and uses the other
half for visible nearby Tiles. After orbit, pan, or zoom settles, that nearby
half refreshes automatically while the project-wide context remains visible.

To inspect more detail, use **Fit dataset** to frame the full SpatialIndex
extent, move the camera, choose the **Detail** or **Full visible** streaming
preset, or manually switch **LOD mode** to `Full` and raise **Resident tiles**.
In `Full` mode the point budget no longer down-samples selected tiles; the
resident tile budget remains the main safety limit. The
Performance panel reports selected source points, total source points, overview
tile coverage, and sampling stride so the current scope is auditable.

On integrated graphics, keep **Streaming preset** on `Overview` first. The
default **Point renderer** is `Large points` so the first frame is easy to see.
After confirming the dataset is framed, switch to `Fast 1px` for higher
throughput on dense scans. If the viewport goes black, switch back to
`Large points`, click **Fit**, and check the Performance panel's Adapter,
Canvas, Presented frames, and Last render error rows.

During orbit, pan, zoom, and fly movement the viewer temporarily caps point
density at about 200,000 drawn points and the render pixel ratio at 1x. After
140 ms without camera input it restores the full resident density and up to 2x
display resolution. The Performance panel exposes both temporary settings so
integrated-GPU behavior can be diagnosed without guessing.

Height and scalar color changes use packed lookup paths rather than allocating
per-point color objects. The large-file range smoke prints separate RGB,
intensity, classification, and height recolor times so slow color paths are
visible in performance checks.

When WebGPU is unavailable, the Canvas software fallback rasterizes points in
one buffered image update. It draws at most about 120,000 representative points
while idle and 40,000 during camera movement, then restores the idle detail
after input settles. Software output is capped at 1x device resolution to avoid
quadratic pixel and framebuffer costs on scaled Windows displays. Its clipping
and projection loop is allocation-free to avoid garbage-collection stalls while
orbiting or zooming. The fallback remains a compatibility path; native WebGPU
is recommended for dense interactive work.

## Generating Viewer Test Files

From the repository root, generate OPX files that are intentionally compatible
with the current viewer by using uncompressed or RLE streams:

```bash
cmake -S . -B build
cmake --build build

mkdir -p build/viewer-test-data
build/opx-build-synthetic --output build/viewer-test-data/synthetic.opx --points 1000 --tiles-per-axis 2 --with-rgb --with-intensity --with-classification --with-lod
build/opx-build-synthetic --output build/viewer-test-data/synthetic-10k.opx --points 10000 --tiles-per-axis 4 --with-rgb --with-intensity --with-classification --with-lod
build/opx-build-synthetic --output build/viewer-test-data/synthetic-100k.opx --points 100000 --tiles-per-axis 6 --with-rgb --with-intensity --with-classification --with-lod
build/opx-validate build/viewer-test-data/synthetic.opx
build/opx-info build/viewer-test-data/synthetic.opx
```

For a converter-generated CSV smoke file:

```bash
build/opx-converter build/viewer-test-data/viewer_points.csv build/viewer-test-data/csv_converted.opx --format xyz --delimiter comma --has-header --columns x,y,z,red,green,blue,intensity,classification --compression none --tiling fixed-grid --tiles-per-axis 1 --validate --summary --report build/viewer-test-data/csv_report.json
build/opx-validate build/viewer-test-data/csv_converted.opx
build/opx-info build/viewer-test-data/csv_converted.opx
```

The `build/viewer-test-data/` directory is ignored through the repository
`build/` ignore rule.

## Smoke And Browser Tests

Run the parser smoke from `viewer/`:

```bash
npm run smoke:opx -- ../build/viewer-test-data/synthetic.opx ../build/viewer-test-data/csv_converted.opx
```

For large local OPX files, use the range smoke so Node does not read the whole
file into memory. It opens the file with a Node range reader, parses startup
blocks, loads a bounded tile/point budget, builds CPU render buffers, and
recolors through all render modes:

```bash
npm run smoke:opx-range -- /path/to/large-viewer-ready.opx
OPX_VIEWER_SMOKE_MAX_TILES=64 OPX_VIEWER_SMOKE_MAX_POINTS=500000 npm run smoke:opx-range -- /path/to/large.opx
OPX_VIEWER_SMOKE_MAX_PAYLOAD_MB=128 npm run smoke:opx-range -- /path/to/large.opx
OPX_VIEWER_SMOKE_LOD_MODE=full OPX_VIEWER_SMOKE_MAX_TILES=8 npm run smoke:opx-range -- /path/to/detail-check.opx
OPX_VIEWER_SMOKE_EXPECT_PARALLEL=1 npm run smoke:opx-range -- /path/to/large.opx
```

The range smoke prints dataset-open, tile I/O/decode, decoded-cache replay,
resident cloud construction, recoloring, and total timings. It also reports
range bytes, peak concurrent reads, selected source points, and sample stride,
making it suitable for repeatable before/after checks on large local files.

By default, the range smoke mirrors the large-dataset startup path used by the
viewer: Auto LOD, up to 64 representative tiles, a 500,000 rendered point
budget, and a 128 MiB PointTile payload budget. The output includes range read
count, bytes read, and peak concurrent
reads. Set `OPX_VIEWER_SMOKE_EXPECT_PARALLEL=1` to make the smoke fail if a
multi-tile load silently regresses to serial payload reads.

Run Playwright with the default synthetic fixture:

```bash
npm run test
```

Playwright uses `?renderer=software` so screenshots can be produced in
headless browsers that cannot create a WebGPU device. Normal viewer sessions
use native WebGPU by default. A separate conditional WebGPU startup test runs
without the software override and fails on WGSL shader or render-pipeline
validation errors whenever the test browser exposes a WebGPU adapter.

Run against a specific OPX file:

```bash
OPX_VIEWER_TEST_FILE=../build/viewer-test-data/synthetic-100k.opx npm run test
```

Screenshots are written to `viewer/test-output/`. Optional relaxed screenshot
comparison can be enabled after creating/update baselines:

```bash
OPX_VIEWER_COMPARE_SCREENSHOTS=1 npm run test -- --update-snapshots
OPX_VIEWER_COMPARE_SCREENSHOTS=1 npm run test
```

## Manual Viewer Checklist

1. Start the viewer with `npm run dev`.
2. Open `build/viewer-test-data/synthetic.opx`.
3. Confirm dataset info, point count, tile count, CRS, metadata, and spatial
   index summaries are shown.
4. Confirm points render in the canvas.
5. Switch render modes: RGB, intensity, classification, height.
6. Move the point size slider and confirm rendered points resize.
7. Toggle the background and confirm the clear color changes.
8. Toggle bounding boxes and confirm dataset/tile boxes appear.
9. Check the Performance and Debug panels while orbiting the camera.
10. Click a point and confirm the Point Inspector updates.
11. Enable measurement mode, click two points, and confirm a distance appears.
12. Enable clipping and adjust the X/Y/Z bounds.
13. Use Fit/Reset/Top/Front/Side navigation buttons and keyboard shortcuts.
14. Export a PNG screenshot.
15. Drag an `.opx` file onto the viewport and confirm it loads.

The Playwright interaction check also verifies that orbit and wheel input alter
the rendered frame, idle scenes stop submitting redundant frames, and releasing
an orbit drag does not launch the CPU point picker.

## Known Limitations

- Interactive viewer target is small to medium local datasets and viewer-ready
  large datasets with conservative tile budgets.
- Overview sampling still reads selected PointTile payloads to extract
  representative points. It no longer reads every tile by default, but future
  OPX viewer work should add independently stored tile previews for even faster
  first paint on multi-GB files.
- No conversion inside the viewer.
- No ZSTD/WASM ZSTD support yet.
- No image, vector, survey, grid, or 3DGS rendering yet.
- No server-backed cloud streaming yet.
- Picking is approximate CPU picking against resident points, not a GPU object
  ID pass.
- Measurements use stored coordinate units; coordinate transformation evaluation
  is not performed in the browser.
