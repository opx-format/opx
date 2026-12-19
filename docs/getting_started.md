# Getting Started

This guide uses the command-line tools first, then points to the matching C++
examples.

## Build From Source

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

Build the example programs:

```sh
cmake -S . -B build-examples -DOPX_BUILD_EXAMPLES=ON
cmake --build build-examples
```

## Convert Real Input Data

Use `opx-converter` for the recommended end-user conversion workflow:

```sh
opx-converter scan.las scan.opx --preset exchange --validate --report scan-report.json
opx-converter input_folder output_folder --recursive --preset archive --validate
opx-converter --inspect scan.las --summary
```

The converter accepts LAS, XYZ/TXT/CSV, PTS, PTX, ASCII/binary PLY, and
optional LAZ/E57 when OPX is built with those backends.

## Create A Synthetic Dataset

```sh
opx-build-synthetic --output samples/synthetic.opx --points 10000 --tiles-per-axis 4 --with-classification --with-intensity --with-rgb --with-lod
```

The C++ equivalent starts with `examples/create_synthetic.cpp`, which uses
`opx::DatasetBuilder`.

## Validate And Inspect

```sh
opx-validate samples/synthetic.opx
opx-info --summary samples/synthetic.opx
opx-check-layout samples/synthetic.opx
```

`opx-validate` is the binary correctness check. `opx-info` prints summaries of
known blocks. Use `opx-info --summary` for large OPX files where detailed block
output would be too verbose. `opx-check-layout` reports whether the file follows current
cloud/range-read layout recommendations.

## Query Points

```sh
opx-query-box samples/synthetic.opx 0 0 0 3000000 3000000 3000000 --count-points
opx-dump-points samples/synthetic.opx 0 0 0 3000000 3000000 3000000 --limit 10 --attributes classification,intensity,red,green,blue
```

The C++ equivalent is `examples/query_points.cpp`, which opens a Dataset,
queries the SpatialIndex, and counts exact points inside the requested integer
box.

## Export Web API JSON

```sh
opx-export-webapi samples/synthetic.opx webapi-output --bbox 0 0 0 3000000 3000000 3000000
```

This writes `dataset_info.json`, `tiles.json`, `attributes_schema.json`,
`images.json`, `vectors.json`, `control_points.json`, `grids.json`, and
`metadata.json`. The C++ equivalent is `examples/export_webapi.cpp`.

## Consume OPX From Another CMake Project

```sh
cmake --install build --prefix build/install
cmake -S my_app -B my_app_build -DCMAKE_PREFIX_PATH=/absolute/path/to/build/install
cmake --build my_app_build
```

```cmake
find_package(OPX CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE OPX::opx)
```
