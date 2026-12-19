# OPX Dataset API

The high-level Dataset API wraps the low-level block readers for common read
workflows. It does not replace the explicit Superblock, RootDirectory,
Metadata, Image, VectorLayer, Survey, Grid, CRS, SpatialIndex, or PointTile
APIs.

## Opening A Dataset

```cpp
opx::Dataset dataset = opx::open_dataset("scene.opx");

const opx::OpxSuperblock& superblock = dataset.superblock();
const opx::RootDirectory& directory = dataset.root_directory();
const std::optional<opx::MetadataBlock>& metadata = dataset.metadata();
std::vector<opx::ImageBlock> images = dataset.images();
std::vector<opx::VectorLayerBlock> vector_layers = dataset.vector_layers();
std::vector<opx::SurveyBlock> survey_blocks = dataset.survey_blocks();
std::vector<opx::GridBlock> grid_blocks = dataset.grid_blocks();
std::vector<opx::LodSummaryBlock> lod_blocks = dataset.lod_summary_blocks();
```

Opening a dataset reads and validates the Superblock and RootDirectory.
Metadata, Image, VectorLayer, Survey, Grid, LodSummary, CRS, and SpatialIndex
payloads are loaded when their descriptors are present. PointTile payloads are
not loaded until requested.

Datasets can also be opened from a byte-range reader:

```cpp
auto reader = std::make_shared<opx::FileRangeReader>("scene.opx");
opx::Dataset dataset = opx::open_dataset(reader);
```

The path-based overload uses `FileRangeReader` internally. A
`CachedRangeReader` can wrap any reader when repeated range or tile reads
should be cached. `HttpRangeReader` is available as an optional placeholder;
the default build throws a clear runtime error because no HTTP backend is
linked.

## Metadata

```cpp
if (dataset.metadata()) {
    std::string project = dataset.metadata()->get_string("project.name");
}
```

`MetadataBlock` stores JSON-like key/value entries with typed accessors for
string, int64, uint64, float64, bool, and null values. Missing keys or wrong
typed accessors throw `opx::MetadataError`.

## Images

```cpp
for (const opx::ImageBlock& image : dataset.images()) {
    std::cout << opx::image_type_name(image.image_type) << "\n";
}
```

`Dataset::images()` returns parsed Image blocks in RootDirectory order. OPX
stores encoded image bytes and image metadata only; applications remain
responsible for decoding JPEG, PNG, WEBP, AVIF, TIFF, or unknown encodings.

## Vector Layers

```cpp
for (const opx::VectorLayerBlock& layer : dataset.vector_layers()) {
    std::cout << layer.layer_name << ": "
              << opx::vector_geometry_type_name(layer.geometry_type)
              << "\n";
}
```

`Dataset::vector_layers()` returns parsed VectorLayer blocks in RootDirectory
order. Vector features store integer X/Y/Z coordinates, MetadataValue
attributes, optional text labels, and optional links to PointTile and Image
UUIDs.

## Survey Blocks

```cpp
for (const opx::SurveyBlock& survey : dataset.survey_blocks()) {
    std::cout << survey.network.control_points.size() << "\n";
}
```

`Dataset::survey_blocks()` returns parsed Survey blocks in RootDirectory
order. Survey blocks contain control points, scan setups, observations,
residuals, and per-record MetadataValue attributes.

## Grids

```cpp
for (const opx::GridBlock& block : dataset.grid_blocks()) {
    std::cout << block.grids.size() << "\n";
}
```

`Dataset::grid_blocks()` returns parsed Grid blocks in RootDirectory order.
Grid blocks contain geoid, horizontal shift, vertical shift, combined
transformation, or generic scalar grid definitions plus transformation
definitions that reference those grids.

## Querying Tiles

```cpp
opx::Box3i bounds{
    opx::IntVector3{0, 0, 0},
    opx::IntVector3{1000000, 1000000, 1000000}
};

std::vector<opx::SpatialNodeDescriptor> hits =
    dataset.query_tiles(bounds);
```

`query_tiles` requires a SpatialIndex block. Datasets without one throw
`opx::DatasetError`.

## Querying Points

```cpp
std::vector<opx::PointBatch> batches =
    dataset.query_points(bounds);

std::uint64_t count = dataset.count_points(bounds);
```

`query_points` first queries SpatialIndex nodes, then loads the matching
PointTile payloads and filters individual points against the exact integer
query box. Returned batches contain only points inside the requested bounds.
`count_points` uses the same exact filtering; it does not simply sum tile-level
or node-level `point_count` values.

Lower-density queries use `QueryOptions`:

```cpp
opx::QueryOptions options;
options.lod_mode = opx::LodMode::Adaptive;
options.max_points = 10000;

std::vector<opx::PointBatch> batches =
    dataset.query_points(bounds, options);
```

`LodMode::FullResolution` is the default and matches the exact behavior above.
`LodMode::Coarse` uses `requested_lod_level`, defaulting to LOD 1.
`LodMode::Adaptive` chooses the coarsest available LodSummary level that stays
under `max_points` when possible. `exact_filter` remains true by default, so
sampled points are still tested against the exact integer query box.

## Loading Point Tiles

```cpp
for (const opx::SpatialNodeDescriptor& node : hits) {
    opx::PointTile tile = dataset.read_point_tile(node);
}

std::array<std::uint8_t, 16> uuid = ...;
opx::PointTile tile = dataset.read_point_tile_by_uuid(uuid);
```

Spatial nodes resolve to PointTile blocks by UUID first and by payload
offset/size as a fallback. Unknown UUIDs or unresolved node references throw
`opx::DatasetError`.

## CLI

```sh
opx-query-box scene.opx minx miny minz maxx maxy maxz --count-points --lod adaptive --max-points 10000 --cache-bytes 1048576
```

The command prints the matching tile count and the summed `point_count` stored
in matching SpatialNodeDescriptor records. With `--count-points`, it loads the
matching PointTile payloads and prints the actual point count. LOD options are
`--lod full|coarse|adaptive`, `--lod-level N`, and `--max-points N`. With
`--cache-bytes N`, the command opens through `CachedRangeReader` and prints
cache statistics.

```sh
opx-dump-points scene.opx minx miny minz maxx maxy maxz --limit 100 --lod coarse --lod-level 2 --attributes classification,intensity,red,green,blue
```

`opx-dump-points` prints `x,y,z` plus requested standard attributes as
CSV-like rows. Attribute access is type checked through PointBatch.
