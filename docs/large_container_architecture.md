# Large Container Architecture

OPX is intended to handle real reality-capture projects that can grow from a
few gigabytes to hundreds of gigabytes, with a path toward terabyte-scale
containers. The current 0.6.0-dev implementation keeps the binary container
model non-breaking while documenting the remaining places that still need
out-of-core hardening.

## 64-bit Offset Model

The core OPX container uses 64-bit little-endian fields for file placement and
large payload accounting:

- Superblock `file_size`
- Superblock top-level offsets
- BlockDescriptor `payload_offset`
- BlockDescriptor `payload_size`
- SpatialNodeDescriptor point-tile payload offsets and sizes
- PointTile `point_count`
- PointTile compression descriptor compressed and uncompressed stream sizes
- Grid dimensions and value counts
- Vector feature, part, point, and linked-block counts
- Survey, metadata, image, integrity, transform, quality, and sensor payload
  entry counts where payload growth can be large

The implementation avoids raw struct dumps and serializes these fields
explicitly. Unit tests cover metadata-only Superblock and RootDirectory
round-trips beyond 4 GiB without creating large files.

## Remaining Intentional 32-bit Limits

Some fields remain 32-bit by design in 0.6.0-dev:

- Block type identifiers
- RootDirectory `descriptor_count`, capped by the reader at 1,000,000
- AttributeSchema `attribute_count`, capped at 4,096
- PointTile `schema_id`, `position_delta_type`, and `stream_count`
- LOD sample indices, stored as `uint32`, so a single tile sample summary
  cannot reference point indices above 4,294,967,295
- LAS 1.2 legacy header point counts, though LAS 1.4 extended counts are
  available in the LAS interop layer

These are not file-size limits. They are per-structure limits chosen to keep
metadata bounded and parsers predictable.

## Block Directory Strategy

The Superblock points at a RootDirectory near the beginning of the file. The
RootDirectory contains typed BlockDescriptor records with 64-bit offsets and
payload sizes. Large OPX files should keep lightweight navigation blocks near
the front:

1. Superblock
2. RootDirectory
3. CRS
4. Metadata
5. SpatialIndex
6. LodSummary
7. other lightweight index or scene blocks
8. heavy payload blocks such as PointTiles, images, meshes, grids, and vectors

This layout supports file-range loading and viewer inspection without scanning
the whole file.

## Tile And Chunk Sizing

Recommended first-pass production settings:

- E57 import chunk size: 250,000 points by default
- E57 import chunk range: 100,000 to 1,000,000 points depending on RAM and
  attribute width
- Viewer PointTile payload warning threshold: 256 MiB
- Typical viewer-oriented point tile target: 50,000 to 250,000 points
- Large archive tile target: up to roughly 1,000,000 points when viewer
  interactivity is not the first priority
- Prefer `Int32` tile-local position deltas whenever the complete tile extent
  fits. Writers must check every axis and retain `Int64` for wider tiles; this
  is a lossless storage-width decision, not coordinate quantization.
- Out-of-core importers should transpose bounded temporary records directly
  into PointTile SOA streams. Reconstructing a full intermediate point-object
  array adds avoidable allocation, optional-field, and cache pressure.
- Generated LOD summary sample lists: capped to 1,024 indices per tile/level
  so the optional LodSummary block remains range-reader and friendly to
  LOD-aware clients

`opx-converter --max-memory-mb` provides an explicit memory guard. For E57,
LAS, LASzip-backed LAZ, PLY, XYZ/CSV, PTS, and PTX it checks the estimated
bounded chunk working set. Small generic inputs that fit in one chunk use the
original in-memory spatial builder path under the same guard.
When no explicit memory budget is set, OPX also applies a conservative
available-physical-memory guard so large imports fail with a diagnostic instead
of reaching a late `std::bad_alloc`.

## Expected Memory Behavior

The current E57 path preflights scans, reports declared scan and point counts,
and imports in chunks. DatasetBuilder supports both its original in-memory
point input and ownership transfer of complete staged PointTile payloads. The
staged path verifies each payload, retains only compact tile descriptors while
assembling the directory and SpatialIndex, and copies each payload into the
final container. Import adapters must still implement their own bounded
spatial partitioning. Large generic text/PTS/PTX/PLY, LAS, and LASzip-backed LAZ
viewer or multi-cell imports use bounded external spatial-grid staging. These
paths improve range-query locality without retaining the complete cloud, but
they are not yet a full external Morton sort or adaptive octree construction
pass.

Large production import should prefer:

- viewer preset or cloud layout
- adaptive octree tiling
- LOD summaries
- no browser-unsupported compression for viewer files
- conservative chunk size
- explicit temporary directory on a large local disk

## Range-Readable Payloads

PointTile payloads are individually range-readable because the directory and
SpatialIndex point to block UUIDs, offsets, and sizes. The WebGPU viewer uses
the browser File API as a range reader and loads selected tiles lazily.

For cloud use, avoid packaging OPX in whole-file compression formats. A server
or object store should be able to satisfy byte ranges for Superblock,
RootDirectory, SpatialIndex, LOD, and individual tile payloads.

## Viewer-First Layout

Viewer-ready files should pass:

```sh
opx-check-layout --profile viewer dataset.opx
```

The viewer profile warns when:

- the SpatialIndex is missing or not near the front
- PointTiles are missing or empty
- tile payloads exceed the viewer threshold
- LOD summaries are missing
- PointTile streams use ZSTD or unknown compression that the browser viewer
  cannot decode yet

## Rewrite Limitations

`opx-rewrite` preserves unknown optional blocks, but the current implementation
rewrites a complete output file. For very large files this can require a full
copy and comparable temporary storage. Future work should add append-only
metadata updates and partial rewrite support.

DatasetBuilder IntegrityBlock generation hashes staged PointTiles incrementally
through a fixed 64 KiB buffer while copying them into the final container.
Non-staged blocks are hashed one payload at a time, so checksum generation is
bounded by the largest individual in-memory block rather than the sum of all
PointTile payloads. Streamed E57, LAS, and LASzip-backed LAZ output use this
shared builder path, including Archive conversions with IntegrityBlock
generation.
The high-level `Dataset` reader validates IntegrityBlock structure and
descriptor references without rereading every payload, so opening an archive
does not become a full-file checksum pass. Use `opx-validate` when a complete
CRC32 payload verification pass is required.

## Audit Findings

The 0.6.0-dev audit found:

- container offsets and payload sizes are 64-bit
- PointTile point counts and stream sizes are 64-bit
- SpatialIndex tile references are 64-bit
- RootDirectory descriptor count is intentionally 32-bit and reader-capped
- LOD sample indices are intentionally 32-bit
- the builder can consume staged PointTile payloads, while several import
  adapters and the rewrite path are not fully out-of-core yet
- `Dataset` open avoids eager LodSummary and Integrity payload reads; explicit
  LOD queries and `opx-validate` perform the heavier reads when requested
- the viewer range reader avoids whole-file parsing for normal File API opens,
  but decoded selected tiles still need memory proportional to selected points

These findings are reflected in roadmap items rather than breaking layout
changes.
