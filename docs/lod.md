# OPX LOD Summaries

OPX's first multi-resolution layer is intentionally small: an optional
`LodSummary` block stores deterministic sample indices for existing PointTile
blocks. The PointTile remains the source of truth; LOD summaries only describe
which point indices to load for lower-density queries.

## Levels

LOD level 0 is full resolution and is not stored as a summary. Builder-created
LOD summaries currently use:

- LOD 1: every second point
- LOD 2: every fourth point

For large tiles, generated summaries cap each tile/level sample list to 1,024
indices by increasing the stride deterministically. This keeps the LodSummary
block small enough for viewer-first files; for example, hundreds of 250k-point
tiles no longer create a hundreds-of-megabytes startup block. For non-empty
tiles, each generated LOD keeps at least one point. Sample indices are sorted,
unique, and refer to zero-based point positions inside the referenced
PointTile.

## Dataset Queries

```cpp
opx::QueryOptions options;
options.lod_mode = opx::LodMode::Adaptive;
options.max_points = 100000;

std::vector<opx::PointBatch> batches =
    dataset.query_points(bounds, options);
```

`FullResolution` ignores LOD summaries. `Coarse` uses
`requested_lod_level`, defaulting to LOD 1. `Adaptive` inspects summaries for
the tiles intersecting the query and chooses the coarsest available level that
can stay under `max_points` when possible. `exact_filter` remains enabled by
default, so sampled points are still tested against the integer query box.

## CLI

```sh
opx-build-synthetic --output synthetic.opx --points 100000 --tiles-per-axis 4 --with-lod
opx-query-box synthetic.opx minx miny minz maxx maxy maxz --lod adaptive --max-points 10000 --count-points
opx-dump-points synthetic.opx minx miny minz maxx maxy maxz --lod coarse --lod-level 2 --limit 100
```

`opx-create-sample --with-point-tile --with-lod` writes a small sample file
with CRS, SpatialIndex, Metadata, PointTile, and LodSummary blocks.

## Compatibility

Files without a LodSummary block continue to read and validate. LOD summaries
are optional top-level blocks and are serialized field-by-field in
little-endian order. Unknown LOD payload flags fail validation.
