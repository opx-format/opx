# OPX Interactive Viewer Plan

The Viewer Beta foundation has moved into the 0.7.0-dev Interactive Viewer
milestone. It remains an OPX-only application: import and conversion stay in
`opx-converter`.

## Current Beta Foundation

- Static Vite/TypeScript app under `viewer/`.
- Optional Electron desktop shell for standalone app packaging without opening
  an external browser.
- Native WebGPU point renderer.
- Local `.opx` file picker and drag/drop loading.
- File API range loading for Superblock, RootDirectory, Metadata, CRS, and
  SpatialIndex.
- Lazy PointTile payload reads using `File.slice()`.
- Uncompressed and RLE UInt8 PointTile stream support.
- Render modes: RGB, intensity, classification, height.
- Scalar attribute render mode with a simple attribute selector and color map.
- Orbit controls and basic fly controls.
- Fit/reset/top/front/side camera commands and keyboard shortcuts.
- Dataset and tile bounding-box visualization.
- Point picking, point inspector, distance/polyline measurement, clipping box,
  layer visibility toggles, and PNG screenshot export.
- Live Performance panel:
  - FPS
  - frame time
  - loaded/visible tile count
  - resident/evicted tile count
  - cache budget
  - rendered point count
  - GPU buffer count
  - GPU memory estimate
  - WebGPU adapter and canvas size diagnostics
  - presented frame count and last render error
- Debug panel:
  - tile count
  - LOD levels
  - loaded/visible node counts
  - dataset and renderer origins
  - coordinate range
- compact tile tree
- Cache budget slider and LOD mode selector.
- Large-dataset overview sampling in Auto/Coarse LOD modes. When the dataset
  exceeds the resident point budget, the viewer samples across all SpatialIndex
  tiles so users see the project extent instead of an arbitrary first subset.
- Viewing scope notices in the Dataset and Performance panels. These explicitly
  label budgeted overview and view-dependent detail cache states so users do
  not confuse a responsive preview with a partial conversion.
- Tile-load progress messages for large local range reads.
- Progressive partial preview rendering while the full resident tile set is
  still loading.
- Safer first-view renderer defaults: `Overview` and `Detail` use visible
  large-point splats first, while `Fast 1px` remains available as an explicit
  performance mode after the dataset is visible.

## Testing Workflow

Generate small and medium OPX files under `build/viewer-test-data/`:

```bash
cmake -S . -B build
cmake --build build
mkdir -p build/viewer-test-data
build/opx-build-synthetic --output build/viewer-test-data/synthetic.opx --points 1000 --tiles-per-axis 2 --with-rgb --with-intensity --with-classification --with-lod
build/opx-build-synthetic --output build/viewer-test-data/synthetic-10k.opx --points 10000 --tiles-per-axis 4 --with-rgb --with-intensity --with-classification --with-lod
build/opx-build-synthetic --output build/viewer-test-data/synthetic-100k.opx --points 100000 --tiles-per-axis 6 --with-rgb --with-intensity --with-classification --with-lod
```

Run viewer checks:

```bash
cd viewer
npm install
npm run typecheck
npm run build
npm run smoke:opx -- ../build/viewer-test-data/synthetic.opx ../build/viewer-test-data/synthetic-10k.opx
npm run test
```

Use `OPX_VIEWER_TEST_FILE` to point Playwright at a larger generated file.
For very large local OPX files, verify that the status bar and Performance
panel report overview sampling stride and source point count. That confirms the
viewer is presenting a budgeted overview rather than implying that conversion
lost points.

Also verify the Dataset panel's Viewing scope row. It should say `Budgeted
overview`, `View-dependent detail cache`, or `Full selected detail`, matching
the active LOD mode and cache budget.

Large files should also show a partial preview before all selected tiles finish
loading. The status bar appends `Showing partial preview.` while more PointTile
payloads are still being decoded.

## Screenshot Workflow

Playwright screenshots are written under `viewer/test-output/` and are ignored
by Git. They are intended for local visual inspection and bug reports.

Optional relaxed screenshot comparison is controlled by
`OPX_VIEWER_COMPARE_SCREENSHOTS=1`. Use it when intentionally creating or
refreshing local baselines:

```bash
OPX_VIEWER_COMPARE_SCREENSHOTS=1 npm run test -- --update-snapshots
OPX_VIEWER_COMPARE_SCREENSHOTS=1 npm run test
```

The comparison is intentionally relaxed because WebGPU rasterization, adapter,
driver, and browser differences can shift pixels across machines.

## Performance Workflow

The Performance panel is a first-pass debugging tool, not a benchmark suite.
Use it to catch obvious regressions while loading the same generated datasets:

- 1k points: sanity smoke.
- 10k points: small interaction test.
- 100k points: medium local viewer test.
- 1M points: optional stress test when the machine and browser can handle it.

Record browser, GPU, point count, tile count, FPS range, and whether the file
used uncompressed or RLE streams when reporting performance. If the viewport is
black, include the Performance panel's Adapter, Canvas, Presented frames, Point
draw mode, and Last render error rows before changing settings.

## Future Streaming Roadmap

The current viewer uses a simple local file range reader and resident point
budget. It still treats all spatial nodes as visible, but it no longer needs to
read the entire OPX file into browser memory before opening metadata and the
SpatialIndex.

Future work should add:

- More precise SpatialIndex-driven frustum and screen-space visibility.
- LOD selection using OPX LodSummary sample indices instead of tile-only
  ordering.
- Dedicated lightweight preview streams or preview blocks so the viewer can
  draw a whole-project first frame without reading full PointTile payloads.
- cloud-hosted HTTP range loading.
- background request prioritization and eviction policy.
- Progressive loading indicators.
- Optional ZSTD/WASM ZSTD support.
- Separate render paths for images, vectors, survey data, grids, and 3DGS.

These remain intentionally out of scope for the 0.7.0-dev interactive
foundation.
