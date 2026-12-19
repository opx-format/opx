# OPX Point Tile Draft

The first OPX point tile payload is intentionally simple, self-describing, and
tile-local. It is referenced by the first SpatialIndex tile index, but it does
not implement full hierarchy construction, external streams, or LOD
generation.

Current PointTile coordinates are Cartesian integer coordinates. Each tile
stores X/Y/Z integer deltas relative to a tile origin; the CRS block provides
the dataset origin, rational scale, and unit model. Future point payload
versions may add explicit representation tags such as `cartesian`,
`spherical`, and `sensor_native`, but existing PointTile 1.0/1.1 payloads
remain Cartesian.

Each PointTile embeds an AttributeSchema and stores point data as struct of
arrays:

- `x_delta[]`, `y_delta[]`, `z_delta[]`
- one stream for each attribute component in schema order

This makes the first payload easy to validate while preserving the future path
for SIMD filtering, production compression, and GPU upload.

Position deltas may be `Int32` or `Int64`. Attribute streams use the scalar type
declared by the schema. Every stream starts at an 8-byte boundary, and all
padding bytes must be zero.

Current DatasetBuilder and streamed E57 writers select the narrowest lossless
position representation per tile. If all deltas, including bounding-box
deltas, fit signed 32-bit range, the tile uses `Int32`; otherwise it falls back
to `Int64`. This changes only storage width, never the integer coordinate model
or survey precision. Spatially local tiles therefore avoid paying twice the
coordinate I/O and GPU decode input for unnecessarily wide deltas.

PointTile 1.0 stores raw streams directly after the embedded AttributeSchema.
PointTile 1.1 adds one CompressionDescriptor per stream before the stream
payloads. New tiles default to `CompressionCodec::None`, so the stream bytes
are unchanged unless the writer explicitly selects another supported codec.

Compressed codecs currently include `RleUInt8`, a small count/value byte RLE
intended for tests and simple UInt8 attributes such as `classification`, and
optional `Zstd` when OPX is built with `OPX_ENABLE_ZSTD=ON`. The sample and
synthetic writers apply ZSTD only to attribute streams for now; coordinate
streams remain uncompressed.

Files with ZSTD-compressed streams remain structurally recognizable when OPX is
built without ZSTD support, but validation and point loading fail clearly
because the stream payload cannot be decompressed.

## Future Sensor-Native Storage

Sensor-native storage is planned as a non-breaking extension for workflows that
need raw or near-raw scanner observables. Examples include horizontal angle,
vertical angle, slope distance or range, EDM distance observations, scanner
row/column coordinates, projection coordinates, scanline/timestamp metadata,
return metadata, and correction metadata such as atmospheric, zero-point, or
scale corrections.

The current design direction is to keep Cartesian SpatialIndex bounds
available for existing queries while allowing future payloads or companion
blocks to preserve `spherical` or `sensor_native` streams. See
[sensor_native_storage.md](sensor_native_storage.md).
