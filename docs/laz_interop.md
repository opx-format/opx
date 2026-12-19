# LAZ Interoperability

OPX `0.4.0` includes an optional LAZ import path. The LASzip adapter has been
implemented and verified with a small real LAZ fixture during the 0.4.0
finalization pass. The feature is disabled by default so normal builds remain
dependency-free:

```sh
cmake -S . -B build -DOPX_ENABLE_LAZ=OFF
```

When enabled, CMake probes for LAZ backends in this order:

1. laz-perf package discovery
2. LASzip package/header/library discovery

The current compiled adapter uses the LASzip C API when LASzip development
files are available. If `OPX_ENABLE_LAZ=ON` is requested and no supported
backend is found, configuration fails with:

```text
OPX_ENABLE_LAZ=ON requires laz-perf or LASzip development files
```

## Import Path

`opx-import-pointcloud input.laz output.opx` calls the LAZ adapter, streams
points through the selected backend into bounded OPX `BuildPoint` batches,
serializes each batch immediately as a staged PointTile, and then reuses the
shared LAS metadata and DatasetBuilder output path. This keeps
LAS header metadata, VLR summaries, WKT/GeoTIFF CRS metadata, Extra Bytes
handling, DatasetBuilder tiling, and import report behavior in one path without
writing a temporary uncompressed LAS file.

The adapter does not materialize the full decoded LAZ point set as a
`LasFile::points` vector and does not perform a second LAS file read. Resident
point memory is capped by the smaller of `--chunk-size` and
`--max-points-per-tile`. Serialized PointTile payloads are kept in temporary
storage until the root directory, spatial index, optional LOD summaries, and
optional integrity records are assembled.

Before decompression starts, OPX checks whether `--temp-dir` has enough free
space for the estimated staged PointTile payloads. The import fails early with
a clear diagnostic when the estimate cannot fit. Reports include
`estimated_temp_storage_bytes` and `available_temp_storage_bytes`.

Supported fields are the fields already represented by the LAS import layer:

- XYZ integer coordinates
- intensity
- classification
- return number and number of returns
- GPS time for point formats that contain it
- RGB for point formats that contain it
- point source ID
- supported Extra Bytes descriptors when present in VLR metadata

If a backend exposes VLRs, OPX preserves GeoTIFF and WKT CRS metadata through
the existing LAS metadata path. If a backend cannot expose some optional LAZ
metadata, the import report records a warning and imports points where safe.

## Default Runtime Behavior

Without LAZ support built in, `.laz` detection still works and import fails
clearly:

```text
LAZ support is not built.
```

Before the backend is invoked, OPX now preflights the LAS-compatible public
header in `.laz` files when possible. This records the declared point count and
`estimated_import_memory_bytes` in the import/converter report and allows
`--max-memory-mb` to fail early for very large LAZ files even in builds where
the real LAZ backend is not available.

## Current Limitations

- LAZ export/compression is not implemented.
- LAS 1.4 point formats 6-10 are still rejected clearly by the LAS layer.
  COPC VLRs are recognized before this check so COPC inputs receive a specific
  unsupported-COPC diagnostic instead of being mistaken for ordinary LAZ.
- Multi-cell and adaptive LAZ imports feed decompressed raw LAS records into the
  bounded external spatial-grid stager. A fixed one-cell grid retains the
  source-order fast path. The external grid improves range-query locality but is
  not yet a full Morton sort or adaptive octree construction pass.
- Temporary storage must accommodate the staged PointTile payloads, usually on
  the same order as the final uncompressed OPX point payload size.
- The laz-perf package is probed first, but the current production adapter is
  the LASzip C API adapter.
- Real backend verification should be rerun with `OPX_ENABLE_LAZ=ON` and a
  local fixture when changing the adapter or dependency version.
- EVLR payload preservation depends on backend exposure; the LASzip C API path
  preserves VLR payloads and records a warning when EVLR payloads are not
  exposed through the adapter.

Release smoke tests cover LAZ detection and the default unsupported path. Full
LAZ import smoke tests should run only in builds where `OPX_ENABLE_LAZ=ON` and
a compatible backend plus fixture are available.

See [laz_backend_verification.md](laz_backend_verification.md) for the exact
backend install, configure, fixture, CTest, and acceptance workflow.
