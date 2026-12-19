# Converter Presets

`opx-converter` presets are named conversion policies for common workflows.
They only set defaults. Any later explicit CLI option overrides the preset.

## Archive

`--preset archive` favors preservation and auditability:

- LocalOptimized layout
- fixed-grid tiling
- no attribute stream compression
- no LOD summaries by default
- IntegrityBlock generation enabled

Use this when the OPX file should retain maximum metadata and be easy to
validate or rewrite without depending on optional compression backends.

## Viewer

`--preset viewer` favors cloud and viewer readiness:

- CloudOptimized layout
- adaptive octree tiling
- LOD summary generation
- uncompressed PointTile attribute streams by default

The browser viewer does not decode ZSTD yet, so the viewer preset avoids ZSTD
unless explicitly requested:

```sh
opx-converter scan.las scan.opx --preset viewer
opx-converter scan.las scan.opx --preset viewer --viewer-compression zstd
```

## Exchange

`--preset exchange` balances compatibility and compactness:

- LocalOptimized layout
- fixed-grid tiling
- LOD summary generation
- built-in RLE UInt8 compression for compatible attribute streams

This is the safest preset for sharing OPX files with another developer using a
default dependency-free OPX build.

## Verification

The release test suite converts a generated LAS fixture with all three presets
and inspects the resulting block policies. It asserts that Archive writes an
IntegrityBlock without sampled LOD, Exchange writes compact LOD summaries with
built-in RLE streams, and Viewer produces a cloud-oriented, viewer-ready layout.

