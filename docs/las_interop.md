# LAS Interoperability

LAS file import uses bounded point batches in current development builds.
Memory scales with the smaller of `chunk_size` and `max_points_per_tile`, not
total LAS point count. The low-level
`opx-import-las` CLI accepts `--chunk-size N`; `opx-converter --chunk-size N`
forwards the same setting. Staged payloads use `--temp-dir` when supplied and
are removed after the final OPX has consumed them.

The bounded-memory LAS path uses external spatial-grid staging when a
multi-cell fixed grid or adaptive tiling is requested. Raw LAS records are
bucketed in bounded batches, preserving supported Extra Bytes, and then
materialized as local PointTiles. Uncompressed LAS records are copied into the
temporary cell streams after decoding only their little-endian XYZ fields for
cell assignment; the complete record is decoded once when its PointTile is
materialized. This preserves record padding and Extra Bytes while avoiding an
otherwise redundant decode/encode pass. A fixed grid with one cell per axis
retains a faster source-order path for workflows that do not require spatial
reordering.
This first external partitioner is deterministic but is not yet a full Morton
sort or adaptive octree construction pass.

A generated one-million-point LAS Format 3 validation run using the viewer
preset and a 250,000-point chunk produced 27 local tiles at about 1.57 million
points/second on the development Windows host. Raw-record staging reduced
end-to-end conversion from about 0.90 to 0.64 seconds, and hash-based active
cell buckets subsequently measured about 0.60 seconds, with identical OPX
bytes. Peak working set remained about 19 MB, the output validated, and the
viewer layout check passed. These figures are development evidence rather than
a cross-platform performance guarantee.

OPX `0.2.0` includes a minimal LAS interoperability layer. The current scope
is intentionally narrow: uncompressed LAS 1.2 plus a LAS 1.4 header/EVLR
foundation, with no LAZ compression and no external LAS/PDAL dependency.

## Supported Reads

- LAS public header blocks for versions 1.2 and 1.4
- LAS 1.4 extended header fields:
  - waveform data packet record offset, stored but not interpreted
  - first EVLR offset and EVLR count
  - extended point count
  - extended points-by-return array
- Variable Length Records (VLRs), including preservation of unknown VLR
  payloads when a LAS file is read and written again through the LAS API
- Extended Variable Length Records (EVLRs) for LAS 1.4, including preservation
  of unknown EVLR payloads through the LAS API
- Point data record formats 0, 1, 2, and 3
- LAS 1.4 point formats 6, 7, 8, 9, and 10 are detected and rejected with a
  clear unsupported-format error
- Scale and offset metadata
- Point count and bounding boxes
- Minimal GeoTIFF CRS metadata from `LASF_Projection` VLRs:
  - record `34735` GeoKeyDirectoryTag
  - record `34736` GeoDoubleParamsTag
  - record `34737` GeoAsciiParamsTag
  - `ProjectedCSTypeGeoKey`
  - `GeographicTypeGeoKey`
  - `VerticalCSTypeGeoKey`
  - citation strings stored in GeoAsciiParamsTag
- Minimal WKT CRS metadata from `LASF_Projection` record `2112`, from either
  a VLR or a LAS 1.4 EVLR:
  - raw UTF-8 WKT text
  - simple EPSG authority-code detection by string search
  - non-UTF-8 payloads are reported as metadata warnings, not parsed as WKT
- Practical Extra Bytes metadata from `LASF_Spec` record `4`:
  - 192-byte descriptor records
  - UInt8, Int8, UInt16, Int16, UInt32, Int32, Float32, and Float64
  - scalar, 2-component, and 3-component forms for those supported types
  - empty or duplicate Extra Bytes names are sanitized to stable OPX names
- Standard point fields:
  - integer X/Y/Z
  - intensity
  - return number
  - number of returns
  - classification
  - scan angle rank
  - user data
  - point source ID
  - GPS time for formats 1 and 3
  - RGB for formats 2 and 3

## Supported Writes

- LAS 1.2 public header block by default
- Optional LAS 1.4 public header block when `opx-export-las --las-version 1.4`
  or `LasExportOptions::version_minor = 4` is used
- Variable Length Records before point data
- Preservation of unknown VLRs when using the LAS read/write API directly
- Preservation of unknown EVLRs when using the LAS read/write API directly and
  writing LAS 1.4
- Minimal GeoTIFF CRS VLRs when exporting an OPX dataset with a CRS EPSG code
- WKT CRS record `2112` when exporting an OPX dataset with CRS WKT2 text:
  written as a VLR for LAS 1.2 and as an EVLR for LAS 1.4
- Optional Extra Bytes VLR record `4` for OPX custom point attributes that
  can be represented by the supported LAS Extra Bytes subset
- Point data record format 0 for simple point data
- Point data record format 3 when GPS time or RGB attributes are present
- Scale, offset, point counts, points-by-return, and bounds

## OPX Mapping

`opx-import-las` stores LAS integer coordinates directly as OPX integer
coordinates. LAS scale and offset values are preserved in the OPX Metadata
block under keys such as `las.scale_x` and `las.offset_x`.

If a LAS file contains a WKT CRS VLR, the importer stores the raw WKT text in
the OPX CRS block `wkt2` field. If an EPSG authority code is detected by simple
string search, the importer also sets the OPX CRS block `epsg_code`.

If a LAS file contains a minimal GeoTIFF CRS VLR with a projected EPSG code,
the importer maps it to the OPX CRS block `epsg_code`. If no projected CRS is
present but a geographic EPSG code is available, that code is used instead.
When WKT and GeoTIFF CRS metadata are both present, OPX keeps both summaries
but prefers the WKT CRS definition because it is the richer source. Vertical
EPSG codes and GeoTIFF citation strings are preserved as OPX metadata.

LAS public header metadata is preserved in the OPX Metadata block under keys
such as:

- `las.file_source_id`
- `las.global_encoding`
- `las.system_identifier`
- `las.generating_software`
- `las.creation_day_of_year`
- `las.creation_year`
- `las.header_size`
- `las.point_data_offset`
- `las.point_data_format`
- `las.point_data_record_length`
- `las.point_count`
- `las.scale_x`, `las.scale_y`, `las.scale_z`
- `las.offset_x`, `las.offset_y`, `las.offset_z`
- `las.bounds.min_x`, `las.bounds.min_y`, `las.bounds.min_z`
- `las.bounds.max_x`, `las.bounds.max_y`, `las.bounds.max_z`

The importer also stores a VLR summary in the Metadata block:

- `las.vlr_count`
- `las.vlr.N.user_id`
- `las.vlr.N.record_id`
- `las.vlr.N.payload_size`
- `las.vlr.N.description`

For LAS 1.4, the importer also stores EVLR and extended-header summary keys:

- `las.evlr_count`
- `las.evlr.N.user_id`
- `las.evlr.N.record_id`
- `las.evlr.N.payload_size`
- `las.evlr.N.description`
- `las.extended_point_count`
- `las.extended_variable_length_record_count`
- `las.first_extended_variable_length_record_offset`
- `las.waveform_data_packet_record_offset`

Minimal GeoTIFF CRS details are stored under keys such as
`las.geotiff.projected_epsg`, `las.geotiff.geographic_epsg`,
`las.geotiff.vertical_epsg`, and `las.geotiff.citation`.

WKT CRS details are stored under keys such as `las.wkt.present`,
`las.wkt.payload_size`, `las.wkt.epsg_authority_count`, `las.wkt.epsg`, and
`las.wkt.warning`.

When an Extra Bytes VLR is available, `opx-import-las` imports supported
descriptors as normal OPX custom point attributes. Import is enabled by
default because unsupported descriptors are skipped rather than guessed.
Metadata keys include:

- `las.extra_bytes.count`
- `las.extra_bytes.imported_count`
- `las.extra_bytes.total_size`
- `las.extra_bytes.warning`
- `las.extra_bytes.N.name`
- `las.extra_bytes.N.type`
- `las.extra_bytes.N.component_count`
- `las.extra_bytes.N.byte_size`
- `las.extra_bytes.N.supported`
- `las.extra_bytes.N.no_data_present`

Scale, offset, and no-data descriptor slots are also preserved as metadata for
the first three components using keys such as
`las.extra_bytes.N.0.scale`, `las.extra_bytes.N.0.offset`, and
`las.extra_bytes.N.0.no_data`.

If point records contain extra bytes but no Extra Bytes VLR is present, OPX
skips those bytes safely and records a metadata warning instead of inventing
attribute semantics.

Standard LAS fields are mapped to OPX point attributes:

- `intensity` as UInt16
- `classification` as UInt8
- `return_number` as UInt8
- `number_of_returns` as UInt8
- `scan_angle_rank` as Int8
- `user_data` as UInt8
- `point_source_id` as UInt16
- `gps_time` as Float64
- `red`, `green`, `blue` as UInt16

## CLI

Import LAS to OPX:

```sh
opx-import-las [--prefer-wkt-crs] [--include-extra-bytes] [--max-memory-mb N] [--report report.json] input.las output.opx
```

Export OPX to LAS:

```sh
opx-export-las [--write-wkt-vlr] [--write-extra-bytes] [--las-version 1.2|1.4] [--report report.json] input.opx output.las
```

When the OPX CRS block has WKT2 text, `opx-export-las` writes LAS WKT VLR
record `2112` for LAS 1.2 and WKT EVLR record `2112` for LAS 1.4. If the OPX
CRS block only has an EPSG code, `opx-export-las` writes minimal GeoTIFF VLRs
so downstream LAS readers can recover that EPSG reference. If the OPX metadata
indicates the source LAS used a geographic key, the export keeps that
distinction; otherwise EPSG codes are written as projected CRS keys.

On export, OPX uses preserved LAS metadata for `system_identifier` and
`generating_software` when those fields are available. Otherwise, clear OPX
defaults are used.

`opx-export-las --write-extra-bytes` writes supported non-standard OPX point
attributes as LAS Extra Bytes. Without the flag, custom OPX attributes are
not written to LAS because LAS consumers may not expect arbitrary Extra Bytes
streams.

## Conversion Reports

Both LAS conversion tools can write deterministic JSON reports with
`--report`. The reports are dependency-free JSON strings generated by OPX and
are intended for CI logs, import audits, and interoperability debugging.

Import reports include:

- input and output point counts
- LAS point format
- CRS source: `none`, `geotiff`, `wkt`, or `both`
- imported standard attributes
- imported Extra Bytes attributes
- skipped attributes
- estimated import memory bytes
- explicit memory guard limit/source when `LasImportOptions::max_memory_mb`
  is set
- warnings

Export reports include:

- input and output point counts
- selected LAS point format
- CRS export source: `none`, `geotiff`, or `wkt`
- exported standard attributes
- exported Extra Bytes attributes
- skipped attributes
- warnings

The CLIs also print a short diagnostic summary containing point counts, point
format selection, CRS detection/export mode, skipped attribute count, and
warning count.

The direct LAS-to-OPX API performs a metadata preflight before loading point
records. When `LasImportOptions::max_memory_mb` is non-zero, OPX estimates the
compatibility import working set from the declared point count and fails before
point data loading if the estimate exceeds the limit. This mirrors the
converter guardrail and makes low-level LAS API use safer for large files. The
import path reads LAS point records sequentially into converted OPX builder
points, so it does not keep a complete intermediate `LasPoint` vector in memory.
Before point decoding starts, OPX also compares the estimated staged PointTile
storage with the free space on `--temp-dir`. The import fails early instead of
filling the drive during conversion. Import reports expose both
`estimated_temp_storage_bytes` and `available_temp_storage_bytes`.

## Roundtrip Fidelity

OPX `0.2.0` tests strict LAS roundtrips for supported LAS 1.2 point
formats:

- format 0 preserves integer XYZ, intensity, return fields, classification,
  scan angle rank, user data, and point source ID
- format 1 additionally preserves GPS time when exported through LAS format 3
- format 2 preserves RGB when exported through LAS format 3
- format 3 preserves GPS time and RGB
- supported Extra Bytes attributes are preserved when export uses
  `--write-extra-bytes`
- WKT CRS text is preserved when export uses `--write-wkt-vlr`
- GeoTIFF EPSG CRS metadata imports into the OPX CRS block and exports as a
  minimal CRS VLR
- LAS 1.4 legacy point-format files preserve extended header point counts and
  EVLR summaries during import
- LAS 1.4 WKT EVLR text imports into the OPX CRS block and can be exported
  again as a WKT EVLR when `--las-version 1.4 --write-wkt-vlr` is used

Roundtrip non-guarantees:

- LAZ payloads are imported only when OPX is built with `OPX_ENABLE_LAZ=ON` and
  a supported backend; LAZ export is not implemented.
- LAS 1.4 point formats 6-10 are not decoded yet.
- LAS waveform payloads are not parsed.
- Unsupported Extra Bytes descriptor types are skipped with warnings.
- Full GeoTIFF and WKT CRS semantics are not evaluated without PROJ/GDAL.
- OPX may export LAS format 3 for source formats 1 or 2 so GPS time and RGB can
  be represented with one supported writer format.

See `docs/las_roundtrip_guarantees.md` for the detailed preservation,
normalization, and warning policy.

## Validation

The LAS reader rejects:

- non-`LASF` signatures
- unsupported versions
- unsupported point formats
- LAZ/LASzip compressed point data markers in the direct LAS reader; `.laz`
  files must go through the optional LAZ import path
- point-data offsets beyond EOF
- point-data records smaller than the expected format length
- VLR headers or payloads that overrun the point-data offset
- EVLR headers or payloads that overrun EOF
- truncated point data
- truncated Extra Bytes point payloads

## Limitations

- LAZ import is optional and currently uses the LASzip adapter when available;
  LAZ export/compression is not implemented.
- LAS 1.4 point formats 6-10 are recognized but not implemented.
- LAS 1.4 waveform data is not parsed.
- Full GeoTIFF parsing is not implemented; OPX currently extracts common EPSG
  keys and citation text only.
- Full WKT parsing is not implemented; OPX stores WKT text and detects common
  EPSG authority-code patterns only.
- Extra Bytes support is intentionally partial; OPX currently supports common
  scalar and 2/3 component numeric descriptors, but not every LAS Extra Bytes
  edge case.
- Direct LAS import still uses the compatibility in-memory PointTile builder
  after preflight and direct point-record conversion. Use `max_memory_mb` to
  fail early for files that exceed the local memory budget until the future
  fully streamed LAS tile writer lands.
- Export currently writes format 3 whenever RGB or GPS time is present, even if
  only one of those feature groups exists.
