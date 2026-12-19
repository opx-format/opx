# OPX Streaming And Cloud Layout

OPX files are designed to be usable through byte-range reads. This milestone
adds the local abstraction layer, a small in-memory range cache, and an
optional HTTP reader placeholder. It does not add a real HTTP backend, retry
policy, or authentication.

## RangeReader

`RangeReader` is the minimal interface used by high-level Dataset opening and
lazy tile reads:

```cpp
class RangeReader {
public:
    virtual std::vector<std::uint8_t> read_range(
        std::uint64_t offset,
        std::uint64_t size) = 0;
    virtual std::uint64_t size() const = 0;
};
```

`FileRangeReader` implements the interface for local files. It validates that
requested byte ranges are inside EOF before reading.

```cpp
auto reader = std::make_shared<opx::FileRangeReader>("scene.opx");
opx::Dataset dataset = opx::open_dataset(reader);
```

`open_dataset(path)` uses `FileRangeReader` internally.

## Range Cache

`RangeCache` stores exact byte ranges by `offset + size` and evicts entries
with a simple least-recently-used policy when `CachePolicy::max_bytes` would be
exceeded. It copies cached bytes on read/write so callers cannot mutate cache
entries accidentally.

`CachedRangeReader` wraps any `RangeReader`:

```cpp
auto file = std::make_shared<opx::FileRangeReader>("scene.opx");
auto cached = std::make_shared<opx::CachedRangeReader>(
    file, opx::CachePolicy{64 * 1024 * 1024});
opx::Dataset dataset = opx::open_dataset(cached);
```

Cache statistics are available through `cache_stats()` and include hit count,
miss count, cached byte count, and entry count.

The cache is intentionally range-level rather than format-aware. Dataset tile
reads automatically benefit when a Dataset is opened through a
`CachedRangeReader`.

## HTTP Reader Placeholder

`HttpRangeReader` is part of the public API so applications can compile against
the cloud transport shape. `OPX_ENABLE_HTTP` is `OFF` by default. In builds
without an HTTP backend, constructing `HttpRangeReader` throws a clear runtime
error. No libcurl, WinHTTP, or other network dependency is required by default.

## Lazy Reads

Dataset opening reads the Superblock at offset 0, the RootDirectory, and known
metadata/index blocks through bounded ranges. The current browser Viewer only
needs CRS, Metadata, and SpatialIndex before PointTile payloads; optional
LodSummary payloads remain range-readable near the front for LOD-aware clients
but are not part of the browser first-paint startup path. PointTile payloads
are indexed by UUID and payload range but are not loaded until
`read_point_tile`, `query_points`, or `count_points` requests them.

## Layout Profiles

`LayoutProfile::LocalOptimized` preserves the original builder order:

```text
Superblock
RootDirectory
Crs
SpatialIndex
Metadata
optional LodSummary
PointTiles
```

`LayoutProfile::CloudOptimized` moves metadata before the SpatialIndex while
keeping all lightweight discovery blocks before heavy payloads:

```text
Superblock
RootDirectory
Crs
Metadata
SpatialIndex
optional LodSummary
PointTiles
```

The synthetic builder exposes this as:

```sh
opx-build-synthetic --output cloud.opx --layout cloud --with-lod
```

## Layout Checker

`opx-check-layout file.opx` prints file size, RootDirectory offset,
SpatialIndex offset, block order, and whether the file satisfies current
CloudOptimized recommendations. The checker is advisory; ordinary OPX
validation remains the source of truth for binary correctness.

For large files, repeated adjacent block types are printed compactly, for
example `PointTilex492`, so the layout summary remains readable while still
showing ordering and payload grouping.

## Range Fetch Tool

`opx-fetch-ranges` exercises the range reader from the command line:

```sh
opx-fetch-ranges scene.opx --cache-bytes 1048576 0:96 0:96
```

It prints file size, each requested range size, and cache statistics when the
cache is enabled. The tool currently accepts local files only.

`opx-query-box` also accepts `--cache-bytes N`; when set, it opens the Dataset
through `CachedRangeReader` and prints cache hit/miss statistics after the
query.
