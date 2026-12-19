# Segmented Scan Storage Roadmap

OPX is spatial-first today: files use a RootDirectory, SpatialIndex, and
range-readable PointTile payloads. A future scan-oriented layer can build on
that foundation by storing projection-based scan segments that are separately
readable, independently compressed, and friendly to concurrent processing.

This is a strategic design note, not a current binary layout.

## Motivation

Large terrestrial, mobile, and airborne scans often have natural sensor
organization:

- scanner rows and columns
- scanlines
- panorama or range-image projections
- camera projection footprints
- acquisition blocks or passes
- time windows
- return groups

Storing every workflow only as spatial Cartesian tiles can make some
operations more expensive than necessary. Projection-based segments can keep
raw sensor locality, support incremental loading, and preserve acquisition
provenance.

## Segment Model Direction

A future segment model should let OPX store:

- projection segment descriptors.
- segment-local bounding boxes in Cartesian integer coordinates.
- sensor-native bounds, such as row/column, angle/range, scanline/time, or
  camera pixel extents.
- links to PointTile blocks or future sensor-native point streams.
- links to Image blocks, scan setups, and transformation records.
- per-segment compression descriptors and checksums.
- segment provenance and quality metadata.

Segments should be top-level blocks or descriptors that are discoverable
through the RootDirectory and compatible with RangeReader.

## Concurrent Read And Write

Segmented storage is intended to support:

- multi-core writers that emit independent segments.
- concurrent readers that fetch only needed segments.
- cloud viewers that load coarse metadata first and heavy payloads later.
- partial updates or append-style workflows in a future update model.
- background compression and checksum generation.

The current OPX rewrite path still creates compact immutable files. A true
streaming update model is deferred.

## Viewer And Projection Workflows

Projection segments can help viewers and processing tools:

- load only visible scanlines or projection tiles.
- project photos onto points or meshes without scanning unrelated payloads.
- keep panorama/image links close to the point ranges they illuminate.
- accelerate preview rendering before full-resolution Cartesian tiles load.
- serve large scans through HTTP range requests.
- expose coarse navigation data while preserving raw sensor provenance.

## Relationship To Existing Blocks

The design should reuse current foundations:

- RootDirectory for block discovery.
- SpatialIndex for Cartesian range queries.
- RangeReader and CloudOptimized layout for partial reads.
- PointTile SOA streams for decoded Cartesian payloads.
- Sensor-native representation tags for raw observables.
- Image, Survey, Grid, and future Transformation records for context.
- Unknown optional block preservation for forward compatibility.

Any first implementation should be optional and non-breaking. Existing OPX
files without segmented scan blocks must remain valid and readable.
