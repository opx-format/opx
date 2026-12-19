# E57 Import

E57 import is optional in OPX `0.7.0-dev`. The dependency-free default build keeps
`OPX_ENABLE_E57=OFF`; `.e57` files are detected, but import fails clearly with:

```text
E57 support is not built.
```

When `OPX_ENABLE_E57=ON`, CMake requires libE57Format development files:

```sh
cmake -S . -B build-e57-on -DOPX_ENABLE_E57=ON -DCMAKE_PREFIX_PATH=/path/to/e57/prefix
cmake --build build-e57-on
ctest --test-dir build-e57-on --output-on-failure
```

The enabled importer uses libE57Format's Simple API and currently maps:

- E57 `Data3D` Cartesian XYZ records to OPX PointTiles
- color, intensity, timestamp, return index, and return count fields to OPX
  standard point attributes where present
- row and column index fields to OPX custom `row_index` and `column_index`
  attributes where present
- scan pose translation/quaternion to metadata, and applies the pose to point
  coordinates by default
- scan names, GUIDs, sensor vendor/model/serial, point counts, root GUID, and
  library/version metadata to MetadataBlock entries
- WKT-like root coordinate metadata to the OPX CRS block; other coordinate
  metadata is preserved in MetadataBlock entries
- deterministic report JSON with scan count, imported scan count, image count,
  per-scan declared point counts, pose count, coordinate source, imported
  attributes, skipped fields, and warnings

Large E57 files are imported in bounded chunks. OPX first runs a preflight pass
over scan metadata, records scan counts, per-scan declared point counts, field
availability, and an estimated chunk memory footprint, then reads point payloads
chunk by chunk. The default chunk size is 250,000 points and can be changed with:

```sh
opx-import-pointcloud scan.e57 scan.opx --chunk-size 250000 --report import.json
opx-converter scan.e57 scan.opx --chunk-size 250000 --validate --report report.json
```

Chunked E57 import uses streamed spatial-grid staging when scan bounds are
usable. Decoded chunks are binned into temporary spatial cells, and each cell is
materialized into one or more OPX PointTiles capped by `max_points_per_tile`.
Cell staging uses a precomputed fixed record layout and batches explicit
little-endian records into one contiguous write per active chunk bucket and one
contiguous read per output tile. It does not raw-dump `BuildPoint`, so the
faster temporary path remains independent of compiler ABI and preserves the
existing OPX payload layout. Batching removes per-point stream dispatch while
adding at most one bounded fixed-record buffer to the chunk working set.
Active chunk buckets use pre-sized hash lookup, while final cells remain
ordered by their integer grid key. This avoids ordered-map work per decoded
point without changing deterministic PointTile materialization.
The grid axis is derived from declared point count and the tile point budget,
then capped at 64 cells per axis to keep temporary file fan-out bounded while
remaining spatially coherent for billion-point datasets. If bounds are missing,
OPX falls back to sequential chunk tiles. Both paths build a normal OPX
SpatialIndex over the final PointTile chunks.

This avoids reserving one giant point vector for large terrestrial laser scan
projects. If memory still runs low, reduce `--chunk-size`; the report includes
`declared_point_count`, `chunk_size`, `max_points_per_tile`,
`spatial_grid_cells_per_axis`, `spatial_grid_non_empty_cells`,
`point_tile_chunk_count`, `estimated_chunk_memory_bytes`, and
`estimated_temp_storage_bytes` even when conversion fails after preflight where
the information is available. Full conversion reports also include
`available_temp_storage_bytes` once the actual temporary staging directory is
known.
`estimated_temp_storage_bytes` covers temporary staged point records and staged
PointTile payloads. For spatial-grid imports this can be roughly two temporary
copies of the point streams plus overhead, so place `--temp-dir` on a fast drive
with ample free space for very large scans. The importer deletes staged spatial
cell files after they are materialized into PointTiles, and deletes staged
PointTile payload files after they are copied into the final OPX, so this
estimate is intentionally conservative rather than a guaranteed peak.
When the reported available space is below that estimate, import stops before
point decoding with a clear request to select a larger `--temp-dir`.

Spatial staging transposes temporary records directly into PointTile streams.
When local deltas fit, the writer can use lossless Int32 positions. Test both
the compact representation and the Int64 fallback when changing this path.

Current limitations:

- `OPX_ENABLE_E57` remains `OFF` by default and no backend is bundled.
- Only Cartesian point records are imported in this first backend.
- Chunked E57 import prioritizes bounded memory over a full in-memory octree.
  Spatial-grid staging keeps tile payloads range-readable and coherent for the
  viewer, but it is still a first streaming partitioner rather than the final
  adaptive out-of-core octree.
- Archive conversions can emit an OPX IntegrityBlock. Staged PointTile payloads
  are hashed incrementally through a fixed-size buffer while they are copied
  into the final OPX file, so integrity generation remains bounded-memory.
- E57 image extraction, spherical-to-Cartesian conversion, advanced grouping
  semantics, and rich survey network mapping are not complete yet.
- Real fixture coverage is opt-in through `OPX_E57_TEST_FILE`; if unset, CTest
  runs the default detection/error path and reports that fixture import was
  skipped.
- On Windows, OPX forces binary CRT file mode before opening libE57Format
  readers so compressed E57 pages containing Ctrl-Z bytes are not truncated by
  text-mode reads.

Fixture verification:

```sh
cmake -S . -B build-e57-on \
  -DOPX_ENABLE_E57=ON \
  -DOPX_E57_TEST_FILE=/path/to/small-scan.e57 \
  -DOPX_E57_EXPECTED_POINTS=30571 \
  -DOPX_E57_EXPECTED_SCANS=1 \
  -DCMAKE_PREFIX_PATH=/path/to/e57/prefix
cmake --build build-e57-on
ctest --test-dir build-e57-on --output-on-failure
```

The fixture tests import the E57 file, validate the generated OPX, run
`opx-info`, and inspect the report JSON. The expected count variables are
optional but recommended for release verification.
