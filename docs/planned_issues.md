# Planned Technical Issues

This file captures issue-like technical tasks that came out of format review
and expert feedback. They are intentionally written as implementation-ready
roadmap notes, not as current binary format changes.

## Expand Validator Coverage

- Add validation profiles for geodetic, survey, and cloud-streaming workflows.
- Check CRS consistency across CRS blocks, grids, transformations, image
  georefs, vector CRS overrides, scan setups, and imported LAS metadata.
- Add checksum strategy validation once checksums exist.
- Keep `opx-validate` as the stable CLI name.

## Add Geodetic Metadata Schema

- Define recommended metadata keys for vertical datum, geoid model
  name/version, vertical CRS, interpolation method, coordinate epoch, and
  source authority.
- Add conventions for covariance matrices and coordinate quality.
- Add examples for survey adjustment metadata and observation uncertainty.

## Add Separated Transformation Block

- Design a dedicated transformation block or minor-version payload that is
  referenced by PointTiles, Images, VectorLayers, scan setups, sensor-native
  observations, and future mesh/scene graph nodes.
- Keep existing GridBlock TransformationDefinition records valid.

## Add Helmert Definition

- Define 7-parameter Helmert storage with units, rotation convention, scale
  convention, direction semantics, epoch, and optional covariance.
- Add validation for finite values and required parameters.

## Design Sensor-Native Point Representation

- Add non-breaking representation tags: `cartesian`, `spherical`, and
  `sensor_native`.
- Define angle/range, scanner row/column, projection coordinate, timestamp,
  scanline, and return metadata streams.
- Keep Cartesian SpatialIndex bounds available for existing queries.

## Design Segmented Scan Storage

- Define projection segment descriptors for scanlines, range images, camera
  projections, and time windows.
- Make segments independently range-readable and compressible.
- Preserve links to PointTile, Image, Survey, and future Transformation
  records.

## Add Checksum Strategy

- Decide whether checksums live in block descriptors, optional checksum blocks,
  per-stream descriptors, or release manifests.
- Support block payload checksums and stream payload checksums.
- Keep unknown optional block preservation compatible with checksum updates.

## Add Projection Segment Streaming Model

- Align projection segments with `RangeReader`, `CloudOptimized` layout, cache
  policy, and future HTTP range transport.
- Define viewer partial-loading semantics and concurrent read/write
  expectations.
