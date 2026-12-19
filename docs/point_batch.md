# OPX PointBatch API

`PointBatch` is the first high-level decoded point view for OPX applications.
It is a value object produced from PointTile payloads, usually through
`Dataset::query_points`.

## Querying Points

```cpp
opx::Dataset dataset = opx::open_dataset("scene.opx");

opx::Box3i bounds{
    opx::IntVector3{0, 0, 0},
    opx::IntVector3{1000000, 1000000, 1000000}
};

std::vector<opx::PointBatch> batches = dataset.query_points(bounds);
```

The Dataset first queries the SpatialIndex for candidate tiles. It then loads
each matching PointTile and filters individual points against the exact query
box. A tile whose bounds intersect the query can therefore produce an empty
batch or a batch containing only a subset of its points.

## Positions

```cpp
for (const opx::PointBatch& batch : batches) {
    for (std::size_t i = 0; i < batch.size(); ++i) {
        std::int64_t x = batch.x()[i];
        std::int64_t y = batch.y()[i];
        std::int64_t z = batch.z()[i];
    }
}
```

Position arrays contain absolute integer coordinates in OPX coordinate-model
integer space:

```text
absolute_integer = tile_origin + point_delta
```

Use the CRS CoordinateModel to convert these integer positions into real-world
coordinates when needed.

## Attributes

PointBatch keeps the tile AttributeSchema and provides type-checked named
accessors for the first standard attributes used by the builder and tools:

```cpp
if (batch.has_attribute("classification")) {
    const std::vector<std::uint8_t>& classification =
        batch.attribute_uint8("classification");
}

const std::vector<std::uint16_t>& intensity =
    batch.attribute_uint16("intensity");

const std::vector<double>& gps_time =
    batch.attribute_float64("gps_time");
```

Missing attributes and wrong typed accessors throw `opx::PointBatchError`.
Multi-component attributes should be read through the lower-level PointTile API
until PointBatch gains component-aware accessors.

## CLI

```sh
opx-dump-points scene.opx minx miny minz maxx maxy maxz --limit 100 --attributes classification,intensity,red,green,blue
```

The tool prints CSV-like rows with `x,y,z` plus the requested standard
attributes.
