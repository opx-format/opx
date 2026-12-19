# Viewer Interaction

The OPX 0.7.0-dev Interactive Viewer adds first-pass browser interaction on top
of the WebGPU point renderer.

## Picking

Point picking is CPU based for this milestone. The picker projects resident
points through the active camera and selects the nearest point within a small
screen-space radius. It reports:

- approximate world XYZ
- local renderer XYZ
- tile UUID
- point index within the tile
- RGB when present
- intensity when present
- classification when present

This is intentionally simple and works only on resident points. A future GPU
picking pass can add exact point IDs without scanning resident arrays on the
CPU.

## Navigation

The viewer supports orbit controls, basic fly controls, dataset fit, reset,
top, front, and side views. Fit and the preset views frame the full SpatialIndex
dataset extent when available, not just the currently resident overview tiles.
Keyboard shortcuts:

- left drag: orbit
- right drag, middle drag, or Shift + drag: pan
- mouse wheel: zoom
- `W`/`S`: fly forward/back
- `A`/`D`: fly left/right
- `Q`/`E`: fly down/up
- `F`: fit to dataset bounds
- `R`: reset view
- `1`: top view
- `2`: front view
- `3`: side view
- `M`: toggle measurement mode
- `C`: toggle clipping

Navigation speed is tied to the current camera distance so large coordinate
ranges remain controllable after origin normalization.

## Screenshots

The PNG button exports the current canvas content. The export is local to the
browser and does not include a server component.
