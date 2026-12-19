# OPX Dataset Builder

The first OPX dataset builder is a deterministic in-memory writer for point
batches. It is intended to exercise the existing CRS, SpatialIndex, Metadata,
and PointTile blocks before the project adds a production octree or
multi-resolution builder.

## API

```cpp
opx::DatasetBuilderOptions options;
options.output_path = "synthetic.opx";
options.tiling_mode = opx::TilingMode::FixedGrid;
options.layout_profile = opx::LayoutProfile::CloudOptimized;
options.tiles_per_axis = 4;
options.crs = crs;
options.metadata.set_string("project.name", "synthetic");
options.with_lod = true;

opx::DatasetBuilder builder(options);
builder.add_points(points);
opx::DatasetBuildResult result = builder.write();
```

`BuildPoint` stores integer coordinates and optional standard attributes:
classification, intensity, red, green, and blue. `BuildWorldPoint` stores
world coordinates; the builder converts them through the configured
`CoordinateModel`.

`DatasetBuilderOptions::metadata` writes a typed `MetadataBlock`. If it is left
empty, the builder emits minimal default metadata including `format.name` and
`generator.name`.

Set `DatasetBuilderOptions::stage_point_tile_payloads = true` to write each
prepared PointTile payload to a temporary file as soon as it is serialized. The
final OPX file is still identical, but the writer no longer keeps all prepared
PointTile stream buffers resident at once. `temp_dir` selects the staging
location; when it is empty, the platform temporary directory is used. Import
tools enable this mode for large point cloud formats.

## Fixed Grid Tiling

`TilingMode::FixedGrid` is the default and preserves the original builder
behavior. The builder computes the global integer point bounding box, divides
it into a fixed `tiles_per_axis^3` grid, and assigns each point to one cell.
Empty cells are skipped. Each non-empty cell produces:

- one PointTile block
- one SpatialNodeDescriptor referencing that PointTile block
- tile-local point deltas relative to the cell minimum
- tile and spatial node bounding boxes covering the cell's points

The first builder uses `PositionDeltaType::Int64` for all generated tiles and
writes PointTile streams with `None` compression. It does not build
parent-child hierarchy nodes.

## Adaptive Octree Tiling

`TilingMode::AdaptiveOctree` recursively splits the root point bounds into
eight child regions. Children are visited in stable `0..7` order, where bit 0
is high X, bit 1 is high Y, and bit 2 is high Z. Point order inside each leaf
is the input order filtered through that deterministic traversal.

Splitting stops when:

- `point_count <= max_points_per_tile`
- `depth >= max_octree_depth`
- the integer bounds cannot be split further

The first octree writer stores leaf nodes only. SpatialNodeDescriptor
`node_id` values encode the implicit tree path using:

```text
root = 1
child = parent * 8 + child_index + 1
```

For octree leaves, `lod_level` stores the leaf depth. `child_mask` is zero
because internal nodes are not serialized in this first version. A leaf can
exceed `max_points_per_tile` only when the maximum depth or unsplittable
bounds stop recursion first.

## Layout Profile

`LayoutProfile::LocalOptimized` is the default and preserves the original
builder order: CRS, SpatialIndex, Metadata, optional LodSummary, then
PointTile payloads.

`LayoutProfile::CloudOptimized` keeps heavy payloads range-readable by writing
small discovery blocks first: CRS, Metadata, SpatialIndex, optional
LodSummary, then PointTile payloads. The Superblock remains at byte offset 0
and the RootDirectory immediately follows it.

When `DatasetBuilderOptions::with_lod` is true, the builder emits one optional
LodSummary block. For each generated PointTile, it writes deterministic sample
indices for LOD 1 and LOD 2 by default. Large tile sample lists are capped to
1,024 indices per tile/level, with a deterministic larger stride, so the
LodSummary block stays small for viewer-oriented multi-gigabyte files.
`max_lod_level` controls the highest generated level.

## Synthetic CLI

```sh
opx-build-synthetic --output synthetic.opx --points 10000 --tiles-per-axis 4 --with-rgb --with-intensity --with-classification --with-lod
opx-build-synthetic --output octree.opx --points 10000 --tiling octree --max-points-per-tile 5000 --max-octree-depth 8 --with-classification --with-lod
opx-build-synthetic --output cloud.opx --points 10000 --layout cloud --with-classification --with-lod
```

The generated file contains a Superblock, RootDirectory, CRS block,
SpatialIndex block, Metadata block, optional LodSummary block, and one
PointTile block per non-empty grid cell. These files can be opened with
`opx::open_dataset` and queried with `opx-query-box`.
