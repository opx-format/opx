# OPX Web API Skeleton

This milestone defines a dependency-free JSON response contract for future OPX
HTTP services. It does not implement a web server, routing, authentication, or
network transport.

## C++ API

The public header is `opx/web_api.hpp`.

```cpp
opx::Dataset dataset = opx::open_dataset("scene.opx");

opx::WebApiOptions options;
options.pretty_print = true;
options.include_block_offsets = true;
options.include_uuids = true;

std::string info = opx::build_dataset_info_json(dataset, options);
std::string tiles = opx::build_tiles_json(dataset, std::nullopt, options);
```

`json_escape` is provided for the internal contract helpers and for small tools
that need to emit OPX-adjacent JSON without adding a JSON library.

## Response Files

`opx-export-webapi input.opx output_dir` writes:

- `dataset_info.json`
- `tiles.json`
- `attributes_schema.json`
- `images.json`
- `vectors.json`
- `control_points.json`
- `grids.json`
- `metadata.json`

`--bbox minx miny minz maxx maxy maxz` filters `tiles.json` only. The other
responses remain whole-dataset summaries.

## Options

`WebApiOptions::pretty_print` controls whitespace only.

`include_block_offsets` controls payload offsets and sizes in summary objects.
It defaults to true because tile range information is needed by future
range-read HTTP clients.

`include_uuids` controls UUID fields. It defaults to true so clients can join
SpatialIndex, PointTile, Image, VectorLayer, and future API responses.

## Determinism

The JSON helpers avoid external dependencies and keep output deterministic:

- arrays follow RootDirectory, SpatialIndex, or dataset file order
- metadata keys are sorted alphabetically where they are presented as keys or
  standalone metadata entry arrays
- attribute order follows the PointTile AttributeSchema order
- numeric values are emitted with stable standard stream formatting

The responses are summaries. Heavy payloads such as encoded image bytes,
PointTile streams, vector coordinates, and grid values are intentionally not
embedded in this skeleton.
