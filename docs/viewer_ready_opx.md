# Viewer-Ready OPX

Viewer-ready OPX files are ordinary OPX files arranged so the browser viewer can
open the index first and then load PointTile payloads progressively.

Recommended command:

```sh
opx-converter input.e57 output.opx --preset viewer --validate --summary --report report.json
```

The `viewer` preset currently means:

- cloud/range-oriented layout
- adaptive octree tiling
- LOD summaries enabled
- SpatialIndex near the front of the file
- PointTile payloads individually range-readable
- uncompressed PointTile attribute streams by default

The browser viewer does not decode ZSTD yet. To create an experimental
ZSTD-compressed viewer file anyway, opt in explicitly:

```sh
opx-converter input.e57 output.opx --preset viewer --viewer-compression zstd
```

Check a file against viewer profile recommendations:

```sh
opx-check-layout --profile viewer output.opx
```

The profile check verifies that SpatialIndex and PointTile blocks exist, that
LOD summaries are present, that payloads are aligned and range-readable, and
that the cloud layout recommendations are satisfied.

For the 0.7.0-dev Interactive Viewer, prefer files with:

- adaptive octree tiling
- LOD summaries
- PointTile payloads under the viewer profile warning threshold
- uncompressed or RLE UInt8 streams
- `scan_id`, `classification`, `intensity`, and RGB attributes when available

The viewer can inspect CRS, metadata, transforms, quality block presence,
attributes, tile hierarchy, and resident cache state. It does not yet render
images, vectors, survey networks, grids, meshes, or 3DGS payloads.
