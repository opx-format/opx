# OPX Interactive Viewer Foundation

The OPX viewer is the first end-user visualization application for OPX. It is a
standalone WebGPU TypeScript app under `viewer/` and is not part of the default
C++ build.

The viewer loads OPX files only. Convert source datasets with `opx-converter`
before opening them in the viewer:

```bash
opx-converter scan.e57 scan.opx --preset viewer --compression none --validate
cd viewer
npm install
npm run dev
```

For end users who do not want to open a browser, the same WebGPU viewer can be
packaged as a standalone desktop application:

```bash
cd viewer
npm install
npm run desktop:pack
npm run desktop:smoke
npm run desktop:smoke:opx
```

The packaged executable is generated under `viewer/release/`. The Windows stage
is assembled deterministically from the installed Electron runtime before the
portable executable is compressed; this avoids transient archive rename locks
on Windows. `desktop:smoke` verifies the staged native application without
showing a window. It opens a native application window and supports `File >
Open OPX...`, drag/drop, and the same
viewer panels as the browser build. Native desktop file opening uses a range
reader over the selected file path, so large datasets are not loaded into memory
all at once. The desktop app starts with WebGPU enabled and falls back to the
software renderer if WebGPU is unavailable; `View > Use Software Renderer`
remains available for troubleshooting.

After generating `build/viewer-test-data/synthetic.opx`,
`desktop:smoke:opx` opens that file through the native range reader and verifies
that the renderer reaches a loaded point-cloud state.

For direct desktop startup:

```bash
cd viewer
npm run desktop:dev -- --open C:/path/to/dataset.opx
```

Packaged Windows builds accept the same `--open dataset.opx` argument and
declare an `.opx` file association for double-click workflows.

## Supported Workflow

- Open a local `.opx` file through file picker or drag/drop.
- Inspect Superblock, RootDirectory, Metadata, CRS, SpatialIndex, and PointTile
  summaries.
- Load PointTile payloads.
- Render point clouds through native WebGPU.
- Switch render modes:
  - RGB
  - intensity grayscale
  - classification colors
  - height color
- Discover scalar attributes and render a selected attribute with a color map.
- Use orbit controls, basic fly controls, point size, background settings, and
  bounding-box visualization.
- Rendering is event driven: camera movement and settings changes request a new
  frame, while a stationary scene does not continuously redraw the same point
  buffers. Drag release is separated from point picking so orbiting a dense
  resident set does not trigger an unnecessary full CPU pick pass.
- Use Streaming preset controls:
  - Overview: fast startup preview for integrated GPUs, Auto LOD, 500,000
    rendered points, up to 64 representative tiles, and a 128 MiB selected
    PointTile payload budget.
  - Detail: full-resolution points for a larger resident tile cache, tuned for
    inspection without loading the whole project.
  - Full visible: full-resolution points for every currently selected visible
    tile budget. This can be expensive on integrated graphics.
- Pick resident points, inspect attributes, measure distances/polylines, clip
  by an axis-aligned box, toggle layers, and export PNG screenshots.
- Watch live performance and spatial-index diagnostics.
- Adjust Overview I/O MB independently from the resident point/tile budgets.
  This bounds pre-sampling payload reads while keeping at least one spatial tile.
- For large files, watch the status bar and Performance panel while PointTiles
  are read. Auto/Coarse LOD modes build a quick overview by selecting a
  spatially distributed subset of SpatialIndex tiles within the resident tile
  budget, then sampling points from those tiles when the source point count
  exceeds the point budget. The current default starts from up to 64
  representative tiles and 500,000 rendered points.
- Tile payloads are read with a small fixed concurrency. This improves local
  SSD and desktop range-reader loading while keeping peak memory bounded to a
  few decoded tile payloads plus the current resident point buffers.
- Keep the default Point renderer on `Large points` for the first view,
  especially on onboard graphics. It is more visible and avoids fragile
  one-pixel point-list rendering on some WebGPU drivers. After the dataset is
  framed and visible, switch to `Fast 1px` for throughput on dense scans.
- Camera interaction temporarily limits both drawn point density and render
  pixel ratio. Full resident density and high-DPI output return automatically
  after input settles; the Performance panel shows the active stride and pixel
  ratio.
- The Canvas software fallback uses a buffered raster pass. It limits idle
  rendering to about 120,000 representative points and camera interaction to
  about 40,000 points, and caps output at 1x device resolution so orbit, pan,
  and zoom remain usable without WebGPU on scaled displays.
- Use the Dataset panel's Viewing scope row to tell whether the window is
  showing a budgeted overview, a view-dependent detail cache, or full selected
  detail. A budgeted overview or partial resident cache is expected for large
  files and does not imply that conversion skipped points.

## Diagnostics

The Beta foundation adds two always-visible diagnostic panels:

- Performance: presented FPS, presented frame time, loaded/visible tiles,
  rendered point count, GPU
  buffer count, estimated GPU memory, selected/total overview tiles, source
  point counts, overview sampling stride, effective point draw mode,
  adapter/canvas diagnostics, presented frame count, last render error, and the
  browser-reported WebGPU storage-buffer limit.
- Debug: tile count, LOD levels, loaded/visible nodes, dataset origin, renderer
  origin, coordinate range, and a compact tile-bounds tree.

The renderer normalizes large integer coordinates by subtracting a dataset
render origin before uploading `Float32` positions to the GPU. The Debug panel
exposes that origin and local coordinate range so precision issues are easier
to spot.

## If Only Part Of The Dataset Is Visible

Large files first open through a bounded viewer cache. In Auto or Coarse LOD,
the Viewer may sample a spatially distributed overview from a subset of tiles.
In Full mode, selected tiles are loaded at full point resolution; the Resident
tiles setting remains the main safety limit. Check the Dataset panel's Viewing
scope notice and the Performance panel before assuming the converter produced
a partial OPX file.

To see more detail, click Fit dataset to frame the full SpatialIndex extent,
orbit or fly to the area of interest, choose the Detail or Full visible
Streaming preset, or manually switch LOD mode to Full and increase Resident
tiles. For production diagnostics, compare the Viewer source point count with
`opx-info --summary`, `opx-check-layout --profile viewer`, and `opx-benchmark`.

## Binary Support Scope

The browser parser supports the OPX 0.7.0-dev PointTile subset needed for
viewer testing:

- PointTile 1.0 and 1.1.
- Int32 and Int64 position deltas.
- Uncompressed streams.
- RLE UInt8 attribute streams.
- Standard RGB, intensity, classification, and coordinate streams.

0.7.0-dev opens OPX files through browser `File.slice()` range reads for the
Superblock, RootDirectory, Metadata, CRS, and SpatialIndex. PointTile payloads
are loaded lazily according to the viewer cache budget instead of during
dataset open.

ZSTD-compressed streams are detected and rejected with:

```text
ZSTD-compressed OPX files are not supported by this viewer build yet.

## Development Commands

```bash
cd viewer
npm install
npm run typecheck
npm run build
npm run desktop:dev
npm run desktop:pack
npm run desktop:smoke
npm run desktop:smoke:opx
npm run smoke:opx -- ../build/viewer-test-data/synthetic.opx
npm run smoke:opx-range -- ../build/viewer-test-data/synthetic-100k.opx
npm run test
npm run dev
```

## Test Data Generation

Viewer test data should be generated under `build/viewer-test-data/`, which is
ignored by Git through the existing `build/` ignore rule.

Synthetic OPX:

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

CSV through `opx-converter`:

```bash
build/opx-converter build/viewer-test-data/viewer_points.csv build/viewer-test-data/csv_converted.opx --format xyz --delimiter comma --has-header --columns x,y,z,red,green,blue,intensity,classification --compression none --tiling fixed-grid --tiles-per-axis 1 --validate --summary --report build/viewer-test-data/csv_report.json
build/opx-validate build/viewer-test-data/csv_converted.opx
build/opx-info build/viewer-test-data/csv_converted.opx
```

LAS, LAZ, and E57 fixtures can be converted with `opx-converter` as long as the
required optional backends are enabled for LAZ/E57.

## Playwright And Screenshot Workflow

The default Playwright test opens the Vite app, loads
`build/viewer-test-data/synthetic.opx`, checks the dataset/layer/performance
and debug panels, switches render modes, toggles bounding boxes, and writes
screenshots to `viewer/test-output/`.

```bash
cd viewer
npm run test
```

Playwright uses `?renderer=software` to keep screenshots available in headless
browsers that cannot create a WebGPU device. Normal viewer sessions use native
WebGPU by default. A conditional native WebGPU startup test also checks the
point-cloud WGSL module and render pipeline when the browser exposes a WebGPU
adapter; it is skipped when that test browser cannot initialize WebGPU.
The interaction test rotates and zooms the camera, confirms that the rendered
image changes, checks that idle rendering stops, and protects against a CPU
point-pick being triggered by orbit drag release.

To test another file:

```bash
OPX_VIEWER_TEST_FILE=../build/viewer-test-data/synthetic-100k.opx npm run test
```

Relaxed screenshot comparison is optional:

```bash
OPX_VIEWER_COMPARE_SCREENSHOTS=1 npm run test -- --update-snapshots
OPX_VIEWER_COMPARE_SCREENSHOTS=1 npm run test
```

## Manual Checklist

- Load `synthetic.opx`.
- Confirm dataset info, tile count, point count, CRS summary, metadata summary,
  and SpatialIndex summary appear.
- Confirm points render in the WebGPU canvas.
- If the viewport stays black, click Fit dataset, switch Point renderer to
  Large points, toggle the background, and check the Performance panel's
  Adapter, Canvas, Presented frames, and Last render error rows. A render error
  no longer stops the UI loop; the viewer attempts to fall back from `Fast 1px`
  to `Large points` automatically.
- Switch RGB, intensity, classification, and height modes.
- Move the point size slider.
- Toggle the background.
- Toggle bounding boxes.
- Drag/drop another `.opx` file onto the viewport.
- Watch the Performance and Debug panels while orbiting or flying the camera.

The `viewer` package includes a lightweight parser smoke:

```bash
cd viewer
npm run smoke:opx -- ../build/viewer-test-data/synthetic.opx ../build/viewer-test-data/csv_converted.opx
```

The smoke decodes generated OPX files through the viewer TypeScript parser and
builds point-cloud buffers for all render modes.

For multi-GB files, prefer the range smoke. It uses the same range-open path as
the desktop viewer and reads only the startup blocks plus a configurable
tile/point budget:

```bash
npm run smoke:opx-range -- /path/to/large-viewer-ready.opx
OPX_VIEWER_SMOKE_MAX_TILES=8 OPX_VIEWER_SMOKE_MAX_POINTS=500000 npm run smoke:opx-range -- /path/to/large.opx
OPX_VIEWER_SMOKE_LOD_MODE=auto OPX_VIEWER_SMOKE_MAX_TILES=64 OPX_VIEWER_SMOKE_MAX_POINTS=500000 npm run smoke:opx-range -- /path/to/large.opx
OPX_VIEWER_SMOKE_MAX_PAYLOAD_MB=128 npm run smoke:opx-range -- /path/to/large.opx
OPX_VIEWER_SMOKE_EXPECT_PARALLEL=1 npm run smoke:opx-range -- /path/to/large.opx
```

The range smoke reports selected payload/budget bytes, total range reads, bytes
read, and peak concurrent
reads. Enable `OPX_VIEWER_SMOKE_EXPECT_PARALLEL=1` for performance regression
checks that require concurrent PointTile payload reads.

It also reports `recolor_rgb_ms`, `recolor_intensity_ms`,
`recolor_classification_ms`, and `recolor_height_ms` separately. These timings
cover all resident points and make render-mode regressions visible independently
from file I/O and PointTile decoding.

The Canvas compatibility renderer uses a buffered pixel pass with an
allocation-free per-point projection loop. It is capped at 1x device resolution
and uses a smaller point budget during camera input so orbit and wheel zoom stay
responsive on systems without a usable WebGPU adapter.

For large datasets, Overview uses a hybrid Tile selection. Half of the resident
Tile budget maintains evenly distributed project coverage; the other half is
reselected from visible nearby Tiles after camera input settles. This provides
local detail during navigation without making the rest of the project vanish.

## Known Limitations

- No conversion/import logic in the viewer.
- No backend or HTTP range loading yet; local File API range loading is present.
- No ZSTD/WASM ZSTD support yet.
- No rendering for images, vectors, survey/control networks, grids, 3DGS, or
  segmented scan storage yet.
- No production-scale billion-point streaming yet.
- Overview sampling still reads selected PointTile payloads and is intended as
  a Beta diagnostic/first-view path. Dedicated preview streams are planned for
  faster first paint on multi-GB files.
