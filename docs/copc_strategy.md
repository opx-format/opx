# COPC Strategy

COPC is a cloud-optimized LAZ profile built around spatially ordered point
data, hierarchy metadata, and HTTP range requests. OPX should treat COPC as an
important interoperability source, but not as a native storage model to copy
verbatim.

## Relationship to OPX

OPX already has several concepts that line up with COPC workflows:

- `RangeReader` and cloud-layout validation for byte-range access
- `SpatialIndex` nodes with integer bounding boxes and point-tile references
- `PointTile` payloads with SOA attribute streams and optional compression
- `LodSummary` blocks for lower-density query paths

A future COPC importer should translate COPC hierarchy pages into OPX
SpatialIndex nodes and translate COPC point chunks into OPX PointTile blocks.
The resulting OPX file should remain valid without requiring a COPC reader at
query time.

## Possible Import Path

1. Read the COPC LAS header and COPC VLR metadata.
2. Parse hierarchy pages and collect node bounds, point counts, byte offsets,
   byte sizes, and LOD/depth metadata.
3. Decompress LAZ chunks through the same optional LAZ backend used by
   `opx-import-pointcloud`.
4. Write one OPX PointTile per imported COPC chunk or per merged group of small
   chunks, preserving deterministic node ordering.
5. Write an OPX SpatialIndex block that references the generated PointTile
   descriptors.
6. Store COPC source metadata, hierarchy summaries, and conversion warnings in
   MetadataBlock entries.

## Cloud Workflow Notes

COPC is already designed for direct cloud reads. OPX should preserve the same
ergonomic goals:

- index and metadata blocks near the beginning of the file
- tile payloads aligned and independently range-readable
- bounded query work for tile discovery
- lazy PointTile loading through `Dataset` and `RangeReader`

For imported COPC datasets, `LayoutProfile::CloudOptimized` should be the
default writer profile unless the user requests a local layout.

## Not Implemented Yet

This document is a strategy note only. OPX does not yet implement:

- COPC hierarchy VLR parsing (the profile VLR is detected for diagnostics)
- COPC hierarchy page traversal
- COPC hierarchy-aware LAZ chunk decompression
- COPC-to-OPX LOD policy decisions
- direct remote COPC reads

Current LASzip builds stop recognized COPC inputs with a specific diagnostic;
they do not silently decode the file as a sequential LAS stream. The remaining
pieces should land as a dedicated, hierarchy-aware importer rather than as a
special case in the ordinary LAZ path.
