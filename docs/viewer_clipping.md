# Viewer Clipping

The 0.7.0-dev viewer includes an axis-aligned clipping box.

Controls:

- Enable clipping
- Invert clipping
- numeric min/max X/Y/Z bounds

The WebGPU renderer applies clipping in the point shader. The software test
renderer applies the same predicate on the CPU so Playwright can exercise the
UI in headless environments.

Clipping bounds are expressed in renderer-local coordinates after OPX origin
normalization. This avoids Float32 precision loss for large projected or UTM
coordinates while keeping the UI values manageable.

Future clipping work should add draggable gizmos, saved clipping presets,
multiple clipping volumes, and section-box export.
