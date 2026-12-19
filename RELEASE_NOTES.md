# OPX Release Notes

## 0.8.0-dev - Project interoperability

- Define a versioned Extension profile for scan caches, BIM and Surface
  assets, linked IFC data and recoverable workspace state.
- Add the C++ project reader, `opx-project-info`, Python packer and verifier,
  and generated interoperability tests.
- Display project scenes and inspect component properties in the viewer.
- Retain the OPX 1.0 header and existing PointTile layout.

See the [profile and limitations](docs/docsys_project.md) and [roadmap](docs/roadmap.md).

## OPX 0.2.0 Internal Milestone Release Notes

OPX 0.2.0 is an internal stable milestone of the Open Project Exchange
reference implementation. It is not the public launch release; public
promotion is planned later after additional interoperability, performance, and
governance work.

## Focus

This milestone focuses on interoperability, validation, integrity, and
transformation readiness:

- LAS 1.2 import/export foundation with formats 0, 1, 2, and 3 on read and
  formats 0 and 3 on write.
- LAS 1.4 header and EVLR foundation for legacy point formats.
- LAS VLR/EVLR preservation, GeoTIFF CRS metadata, WKT CRS metadata, and a
  practical Extra Bytes subset.
- JSON import/export reports for LAS conversion diagnostics.
- Optional ZSTD PointTile stream compression behind `OPX_ENABLE_ZSTD=ON`.
- Optional PDAL plugin skeleton and OPX/PDAL dimension mapping layer behind
  `OPX_ENABLE_PDAL=OFF` by default.
- TransformBlock foundation for matrix, quaternion-translation, Helmert,
  local-engineering, station-pose, and sensor-pose records.
- IntegrityBlock foundation with dependency-free CRC32 checksums.
- Validation severities for error, warning, and info messages.

## Build And Test

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
cmake --build build --target opx_release_check
```

Install and package:

```sh
cmake --install build --prefix build/install
cmake --build build --target package
```

## Known Limitations

- No LAZ compression yet.
- LAS 1.4 point formats 6-10 are detected but not decoded.
- No LAS waveform payload parsing.
- No PROJ/GDAL-backed CRS transformation evaluation.
- No production PDAL reader/writer yet.
- No sensor-native point storage or segmented scan storage yet.
- No 3D Gaussian splatting blocks yet.
- TransformBlock stores records but does not evaluate a full transform graph.
- IntegrityBlock uses CRC32 only; stronger integrity profiles are future work.
