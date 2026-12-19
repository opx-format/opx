# Compression Strategy

OPX compression is designed around independently readable PointTile streams.
The goal is to reduce storage and transfer cost while preserving random access,
range loading, SIMD-friendly decode paths, and future GPU upload workflows.

## Per-Stream Compression

PointTile payloads are stored as structure-of-arrays streams:

- X delta stream
- Y delta stream
- Z delta stream
- one stream per attribute component

Each stream can carry its own CompressionDescriptor. This lets OPX use the
right codec for each data type and avoids forcing a reader to decompress
unneeded attributes.

Current codecs:

- `None`: always supported
- `RleUInt8`: built in, useful for small categorical UInt8 streams such as
  classification
- `Zstd`: optional, enabled only when OPX is built with `OPX_ENABLE_ZSTD=ON`

The browser viewer supports uncompressed streams and RLE UInt8 streams in
0.6.0-dev. It reports a clear error for ZSTD-compressed streams.

## Per-Tile Compression

Tiles should remain independently decompressible. A query or viewer should be
able to fetch and decode a single tile without reading preceding tiles. This is
more important than maximizing whole-file compression ratio.

Recommended policy:

- viewer-ready files: uncompressed attributes by default until browser ZSTD
  support lands
- exchange files: RLE for suitable UInt8 attributes
- archive files: no lossy compression; optional integrity metadata
- future cloud files: ZSTD chunks per stream with bounded chunk size

## Coordinate Streams

Coordinates are stored as integer deltas from tile origins. This already gives
predictable entropy and preserves survey precision. Future compression work
should evaluate:

- delta-of-delta predictors
- tile-local min/max normalization
- ZigZag coding for signed residuals
- bit packing for known delta ranges
- separate predictors for scanner rows/columns or trajectory order

Coordinate compression must remain lossless unless a future optional block
explicitly declares a lossy product.

## Attribute Streams

Attributes should be compressed independently from coordinates. Examples:

- classification: RLE UInt8 or future entropy coding
- intensity: integer predictor plus ZSTD
- RGB: per-channel predictor or grouped RGB transform
- normals: quantized vector-specific coding in a future optional extension
- semantic IDs: dictionary or integer delta coding

Unknown attributes should keep their declared type and scale metadata so future
codecs can be introduced without changing existing schemas.

## Sensor-Native Advantages

Scanner-native ordering often compresses better than shuffled Cartesian point
order. Future OPX point representations may store spherical or sensor-native
streams with row/column/range structure. Advantages include:

- smoother range residuals along scanlines
- better color and intensity coherence
- direct range-image LOD generation
- natural projection back to panoramic imagery

This is planned as a non-breaking extension, not a replacement for current
Cartesian PointTiles.

## Why Whole-File Compression Is Discouraged

Whole-file compression is a poor fit for OPX:

- it prevents efficient HTTP range reads
- it forces large decompression windows before metadata or tile access
- it blocks lazy loading in the browser viewer
- it makes partial validation and repair harder
- it defeats independent tile caching

Use per-stream or per-tile compression instead.

## Independently Decompressible Chunks

Future ZSTD support should support bounded chunks inside streams for very large
tiles. A reader should know:

- compressed byte range
- uncompressed byte count
- codec
- optional checksum
- optional predictor parameters

This makes partial decoding, retry, cache eviction, and GPU upload scheduling
practical.

## Future Work

- ZSTD in the browser viewer, likely via optional WASM
- predictor metadata for coordinate streams
- stream chunk tables for very large PointTiles
- mesh tile compression
- image thumbnail/transcoding strategy
- tile-level checksums for compressed payloads
- compression benchmark profiles in `opx-benchmark`
