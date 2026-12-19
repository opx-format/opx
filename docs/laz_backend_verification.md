# LAZ Backend Verification

OPX `0.4.0` has optional LAZ import support. The LASzip-backed path was built
and verified with a small real fixture during the 0.4.0 finalization pass.
This document remains the repeatable workflow for validating future backend or
dependency changes.

## Intended Backend Priority

1. LASzip C API
2. laz-perf future adapter

The current compiled adapter is the LASzip C API path. CMake probes for
laz-perf first so dependency environments can be detected, but the laz-perf
reader adapter is not active yet.

## Current Status

- LASzip adapter implemented and fixture-verified for the 0.4.0 milestone.
- laz-perf detection is planned/probed, but laz-perf decoding is not active.
- `OPX_ENABLE_LAZ=OFF` remains the default.

## Required Packages

Windows:

- Install LASzip development files with a package manager such as vcpkg or
  Conan, then point CMake at the installed package prefix.
- Example vcpkg package names vary by registry, but commonly use `laszip`.
- If using a manual install, make sure `laszip_api.h` and the LASzip library
  are discoverable by CMake.

Ubuntu/Debian:

- Prefer distribution packages if available, for example `liblaszip-dev` or a
  packaged LASzip equivalent.
- If no distribution package exists, install LASzip from source into a local
  prefix and pass that prefix through `CMAKE_PREFIX_PATH`.

vcpkg/Conan:

- Install a LASzip package in the chosen package manager.
- Configure OPX with the package-manager toolchain or prefix, for example:

```sh
cmake -S . -B build-laz-on \
  -DOPX_ENABLE_LAZ=ON \
  -DCMAKE_TOOLCHAIN_FILE=/path/to/vcpkg/scripts/buildsystems/vcpkg.cmake
```

## Build Commands

```sh
cmake -S . -B build-laz-on -DOPX_ENABLE_LAZ=ON
cmake --build build-laz-on
ctest --test-dir build-laz-on --output-on-failure
```

If no backend is found, configuration should fail with:

```text
OPX_ENABLE_LAZ=ON requires laz-perf or LASzip development files
```

## Fixture-Based CTest Hook

For real backend verification, provide a small LAZ fixture:

```sh
cmake -S . -B build-laz-on \
  -DOPX_ENABLE_LAZ=ON \
  -DOPX_LAZ_TEST_FILE=/path/to/sample.laz
cmake --build build-laz-on
ctest --test-dir build-laz-on --output-on-failure
```

When `OPX_ENABLE_LAZ=ON` and `OPX_LAZ_TEST_FILE` is defined, CTest adds:

- `opx.release_laz_fixture_import`
- `opx.release_laz_fixture_validate`

When `OPX_LAZ_TEST_FILE` is not defined, these fixture tests are skipped and
the configure step prints a status message.

## Fixture Recommendation

Use a small LAS/LAZ pair with known content:

- known point count
- RGB, intensity, and classification when possible
- return metadata when possible
- GPS time when possible
- CRS metadata through GeoTIFF or WKT VLRs when possible
- an uncompressed LAS sibling for independent comparison

Do not use a large production dataset for the first verification pass.

## Acceptance Criteria

LAZ backend verification is considered complete when:

- CMake configure finds the backend.
- `opx-import-pointcloud sample.laz sample.opx --format laz --report
  import.json` succeeds.
- `opx-validate sample.opx` succeeds.
- `import.json` records detected format `LAZ`, backend name, and point count.
- Queried or exported OPX point count matches the expected fixture count.
- Any missing optional metadata is reported as a warning rather than silently
  discarded.

The 0.4.0 milestone used this workflow with LASzip and a tiny fixture. Repeat it
before changing LAZ backend behavior or claiming support for another backend.
