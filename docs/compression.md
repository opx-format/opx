# OPX Compression

The first compression layer is a stream-level framework. Existing files remain
readable, new PointTile streams default to `None`, and no external compression
libraries are required by default.

## Codecs

`CompressionCodec::None` stores bytes unchanged.

`CompressionCodec::RleUInt8` is a small built-in run-length codec for raw byte
streams. It stores repeated pairs:

```text
count uint8
value uint8
```

Runs longer than 255 are split into multiple pairs. A zero count, odd payload
length, unsupported codec, wrong compressed size, or wrong decompressed size
fails validation.

`CompressionCodec::Zstd` uses codec id `2` for Zstandard-compressed streams.
It is optional and is compiled only when CMake is configured with
`OPX_ENABLE_ZSTD=ON`. If OPX is built without ZSTD, the codec remains known but
unsupported: validation and point loading fail clearly when a ZSTD-compressed
stream is encountered. `opx-info` can still print PointTile stream descriptors
without decompressing the stream payload.

OPX does not vendor Zstandard. Enabling ZSTD requires Zstandard development
headers and libraries to be available to CMake:

```sh
cmake -S . -B build-zstd -DOPX_ENABLE_ZSTD=ON
```

## PointTile Streams

PointTile version 1.1 writes one 32-byte CompressionDescriptor per stream.
The descriptor stores codec, uncompressed size, compressed size, and flags.
Flags must be zero.

PointTile version 1.0 did not have stream descriptors. Readers treat all 1.0
streams as `None` codec streams and expose implicit descriptors after reading.

For this draft, `RleUInt8` is allowed only for one-byte attribute streams such
as `classification`. ZSTD may be applied to attribute streams. Coordinate
streams remain uncompressed by the sample and synthetic writers for now.

## CLI

`opx-create-sample --with-point-tile --compress-rle output.opx` creates a
sample PointTile with RLE-compressed `classification` values.

`opx-create-sample --with-point-tile --compress-zstd output.opx` creates a
sample PointTile with ZSTD-compressed attribute streams when OPX was built with
`OPX_ENABLE_ZSTD=ON`.

`opx-build-synthetic --compress-zstd ...` applies ZSTD to generated attribute
streams. The option fails clearly when the executable was built without ZSTD.

`opx-info` prints each PointTile stream's codec, uncompressed size, and
compressed size.
