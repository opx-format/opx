# LAS Roundtrip Guarantees

OPX `0.2.0` provides explicit LAS 1.2 roundtrip guarantees plus a LAS 1.4
header/EVLR foundation for the implemented uncompressed subset. These
guarantees apply to conversions through `opx-import-las` and `opx-export-las`,
plus the public LAS read/write API where noted.

## Preserved

For LAS point formats 0, 1, 2, and 3 on import, OPX preserves:

- integer X/Y/Z coordinates
- intensity
- return number
- number of returns
- classification
- scan angle rank
- user data
- point source ID
- GPS time for formats 1 and 3
- RGB for formats 2 and 3
- LAS scale, offset, point count, bounds, and selected public header fields as
  metadata
- LAS 1.4 extended point counts, EVLR offsets, and EVLR summaries as metadata
  when a legacy point-format LAS 1.4 file is imported

For CRS metadata, OPX preserves:

- raw WKT VLR or EVLR text from `LASF_Projection` record `2112`
- detected EPSG authority codes from WKT text
- common GeoTIFF CRS keys from records `34735`, `34736`, and `34737`
- GeoTIFF citation text where it is represented in the ASCII params VLR

For Extra Bytes, OPX preserves supported descriptors as OPX custom attributes:

- UInt8, Int8, UInt16, Int16, UInt32, Int32, Float32, and Float64
- scalar, 2-component, and 3-component descriptors
- descriptor names, scale, offset, and no-data summary metadata

Unknown VLR and EVLR payloads are preserved byte-for-byte when using the LAS
API directly. OPX dataset conversion records VLR/EVLR summaries in
MetadataBlock rather than embedding every LAS metadata payload as native OPX
data.

## Normalized

Some output is intentionally normalized:

- LAS point formats 1 and 2 may export as format 3 so the current writer can
  represent GPS time and RGB with one supported rich point format.
- LAS 1.4 export is opt-in with `--las-version 1.4`; LAS 1.2 remains the
  default output version.
- WKT CRS text is written as a VLR for LAS 1.2 and as an EVLR for LAS 1.4.
- Empty or duplicate Extra Bytes names are sanitized to stable OPX attribute
  names such as `extra_0`.
- OPX writes clear OPX defaults for LAS system/generating software fields when
  preserved LAS metadata is not available.
- Minimal GeoTIFF CRS VLRs are generated from OPX EPSG metadata; they are not a
  byte-for-byte copy of a source GeoTIFF VLR unless the LAS API is used
  directly.

## Not Yet Preserved

The current preview does not preserve or implement:

- LAZ compressed payloads
- LAS 1.4 point formats 6-10
- waveform packet records
- all LAS Extra Bytes edge cases
- full GeoTIFF or WKT semantic parsing
- PROJ/GDAL coordinate transformation behavior
- byte-for-byte LAS file identity after OPX conversion

## Report Warnings

`opx-import-las --report` and `opx-export-las --report` emit warnings when OPX
has to skip, normalize, or conservatively ignore data. Common warning causes
include:

- unsupported Extra Bytes descriptors
- point records with extra bytes but no Extra Bytes VLR
- malformed WKT or GeoTIFF CRS metadata
- custom OPX point attributes skipped because `--write-extra-bytes` was not
  used
- CRS metadata that cannot be represented by the current minimal LAS writer

Reports also include point counts, point format selection, CRS source,
imported/exported attributes, skipped attributes, and warnings in deterministic
JSON field order.
