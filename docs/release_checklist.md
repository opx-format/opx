# Release Checklist

Use this checklist for OPX developer-preview builds.

## Build

```sh
cmake -S . -B build
cmake --build build
```

## Tests

```sh
ctest --test-dir build --output-on-failure
cmake --build build --target opx_release_check
```

## Examples

```sh
cmake -S . -B build-examples -DOPX_BUILD_EXAMPLES=ON
cmake --build build-examples
ctest --test-dir build-examples --output-on-failure
```

## Install

```sh
cmake --install build --prefix build/install
```

Confirm the CMake package consumer test passes through CTest.

## Package

```sh
cmake --build build --target package
```

Expected developer-preview artifacts include ZIP and TGZ archives.

## Sample Generation And Validation

```sh
opx-create-sample --with-point-tile --with-image --with-vector --with-survey --with-grid --with-transform --with-integrity --with-lod --with-geodetic-metadata --with-quality --with-sensor-observations --compress-rle release-full.opx
opx-validate release-full.opx
opx-info release-full.opx
```

## Query And Rewrite

```sh
opx-query-box release-full.opx 0 5700000 0 2000 5702000 100 --count-points --lod coarse --lod-level 1
opx-rewrite release-full.opx release-full-rewritten.opx
opx-validate release-full-rewritten.opx
```

## Web API Export

```sh
opx-export-webapi release-full.opx webapi-output --bbox 0 5700000 0 2000 5702000 100
```

Confirm `dataset_info.json`, `tiles.json`, `metadata.json`, and feature
summary JSON files are written.

## Point Cloud Import Smoke

```sh
opx-import-pointcloud input.xyz imported.opx --format auto --report import.json
opx-validate imported.opx
opx-converter input.xyz converted.opx --validate --report converter-report.json
opx-converter --inspect input.xyz --summary
opx-converter input.las viewer.opx --preset viewer --validate --report viewer.json
opx-check-layout --profile viewer viewer.opx
opx-benchmark --stream-tiles 4 --json benchmark.json viewer.opx
```

`opx_release_check` includes smoke coverage for XYZ, CSV, PTS, PTX, ASCII PLY,
binary PLY, default E57 unsupported detection, and default LAZ unsupported
detection. It also covers `opx-converter` LAS conversion, PTS conversion,
batch conversion, inspect mode, viewer preset conversion, viewer layout
checking, and benchmark JSON output. Dependency-backed LAZ and E57 import smoke
tests are enabled only when the relevant optional backend and fixture path are
configured with `OPX_LAZ_TEST_FILE` or `OPX_E57_TEST_FILE`. E57 fixture runs can
additionally assert report counts with `OPX_E57_EXPECTED_POINTS` and
`OPX_E57_EXPECTED_SCANS`. The optional Converter E57 fixture runs with
`--preset viewer` and checks `viewer_ready=true` plus compact LodSummary
diagnostics so release verification catches regressions that would create a
valid but poor viewer dataset.
