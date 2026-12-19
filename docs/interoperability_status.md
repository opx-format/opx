# Interoperability Status

OPX `0.8.0-dev` adds the [project profile](docsys_project.md). The reference
tools preserve packaged IFC bytes and resolve indexed BIM properties.
Profile caches remain separate from native PointTiles.

OPX `0.6.0-dev` builds on the internal LAS interoperability milestones, the
0.4.0 point cloud import facade, 0.4.1 E57 fixture verification, Windows
reader hardening, and the first Converter Alpha workflow. The native OPX
format remains the primary implementation target; external format support is
intentionally small, explicit, and dependency-free by default.

| Format | Import | Export | Metadata Fidelity | CRS Fidelity | Attribute Fidelity |
| --- | --- | --- | --- | --- | --- |
| OPX native | Supported | Supported | High for implemented blocks | High for stored CRS text/EPSG and coordinate model | High for implemented PointTile schemas |
| LAS 1.2 | Supported for uncompressed point formats 0, 1, 2, 3 | Supported for uncompressed point formats 0 and 3 | Medium-high: public header fields, VLR summaries, WKT/GeoTIFF summaries, and Extra Bytes summaries are preserved where represented | Medium: WKT text is preserved, common GeoTIFF EPSG keys are detected/written, no PROJ/GDAL evaluation | Medium-high for standard fields and supported Extra Bytes subset |
| LAS 1.4 | Foundation support for uncompressed legacy point formats 0, 1, 2, 3; formats 6-10 rejected clearly | Optional header export for formats 0 and 3 with WKT EVLR support | Medium: extended header fields and EVLR summaries are preserved where represented | Medium: WKT EVLR text is preserved, GeoTIFF VLR support remains minimal, no PROJ/GDAL evaluation | Same as LAS 1.2 for legacy point formats only |
| XYZ/TXT/CSV | Supported for XYZ plus common scalar/color columns | Not implemented | Low-medium: source path, format, warnings, and selected import metadata | User-provided EPSG only | Medium for supported columns |
| PTS | Foundation support for common scan-count blocks | Not implemented | Medium: scan block count and warnings are stored | User-provided EPSG only | Medium for XYZ/I/RGB rows |
| PTX | Foundation support for common registered grid files | Not implemented | Medium: scanner header and transform rows are stored as metadata | User-provided EPSG only | Medium for XYZ/I/RGB rows |
| PLY | Foundation support for ASCII, binary little-endian, and binary big-endian vertex XYZ/RGB/intensity/normals/classification | Not implemented | Low-medium: vertex count and source metadata | User-provided EPSG only | Medium for supported scalar vertex properties |
| LAZ | Optional LASzip-backed import; disabled by default; fixture verified for 0.4.0 | Planned | Medium when backend exposes LAS header/VLR metadata | Medium when WKT/GeoTIFF VLRs are exposed by backend | Same as LAS path for decoded legacy point formats |
| PDAL pipeline | Skeleton only | Skeleton only | Planned | Planned | Planned |
| E57 | Optional libE57Format-backed Cartesian scan import; disabled by default; fixture verified for 0.4.1 | Planned | Medium for scan/root metadata and report summaries | Low-medium: WKT-like root coordinate metadata is stored, no PROJ/GDAL evaluation | Medium for XYZ, color, intensity, timestamps, returns, and row/column indices where present |
| COPC | Planned | Planned | Not implemented | Not implemented | Not implemented |

## Generic Point Cloud Import Scope

`opx-import-pointcloud` supports `--format auto|las|laz|e57|xyz|pts|ptx|ply`.
For end-user workflows, `opx-converter` is the recommended wrapper because it
adds presets, inspection, validation, batch conversion, and JSON reports. LAS
delegates to the existing LAS adapter. XYZ/TXT/CSV, PTS, PTX, and PLY are
imported directly into OPX DatasetBuilder output with CRS, Metadata,
SpatialIndex, and PointTile blocks. PLY support covers ASCII and binary
little-/big-endian scalar vertex properties.

E57 and LAZ are disabled by default. With `OPX_ENABLE_E57=OFF`, E57 import
fails with `E57 support is not built`. With `OPX_ENABLE_LAZ=OFF`, LAZ import
fails with `LAZ support is not built`. When enabled, CMake requires
libE57Format for E57 and laz-perf or LASzip development files for LAZ. The
0.4.0 finalization pass verified the LASzip path with a small real fixture.
The 0.4.1 pass verified libE57Format E57 import with public Cartesian fixtures;
E57 fixture tests remain opt-in through `OPX_E57_TEST_FILE` and can assert
counts with `OPX_E57_EXPECTED_POINTS` and `OPX_E57_EXPECTED_SCANS`.

## LAS 1.2 Scope

The current LAS adapter reads uncompressed LAS 1.2 point formats 0, 1, 2, and
3. It writes format 0 for simple point data and format 3 when GPS time or RGB
attributes need to be represented.

Supported LAS metadata includes:

- public header fields
- unknown VLR read/write preservation through the LAS API
- WKT CRS VLR record `2112`
- GeoTIFF CRS VLR records `34735`, `34736`, and `34737`
- a practical Extra Bytes VLR subset for common scalar and 2/3 component
  numeric attributes
- deterministic import/export report JSON

## LAS 1.4 Foundation Scope

The LAS 1.4 path is intentionally a foundation, not full LAS 1.4 support. OPX
parses the extended public header fields, reads and writes EVLR records through
the LAS API, imports WKT EVLR CRS text, and can export a LAS 1.4 header when
explicitly requested with `opx-export-las --las-version 1.4`.

Only legacy point formats 0, 1, 2, and 3 are decoded. LAS 1.4 point formats
6-10, waveform payloads, EVLR waveform semantics, and LAZ compression are
still out of scope.

## Preview Expectations

This checkpoint is meant to prove the OPX conversion path and expose fidelity
gaps early. It is not a complete LAS/E57 ecosystem implementation. LAZ export,
laz-perf-backed decoding, LAS 1.4 point formats 6-10, waveform data, E57 image
extraction, E57 spherical conversion, full E57 grouping coverage, and full CRS
interpretation are still future work.

The optional PDAL integration currently reserves `readers.opx` and
`writers.opx` plugin targets behind `OPX_ENABLE_PDAL=ON`. It is not enabled by
default and does not yet perform production point conversion.
