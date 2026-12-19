# Sensor-Native Observation Storage

Current OPX PointTile payloads are Cartesian integer-coordinate tiles. Each
point stores X/Y/Z deltas relative to a tile origin, and the CRS block defines
the rational scale and unit model used to interpret those integers.

This is the correct first foundation for viewer queries, spatial indexing, LAS
interoperability, and deterministic validation. It is not meant to be the only
possible point representation forever.

OPX 0.3.0 added a first optional `SensorObservation` block beside PointTile
payloads. It preserves raw or corrected sensor observables, such as
horizontal angle, vertical angle, distance, scanner row/column, timestamp, and
instrument correction streams. It does not replace PointTile Cartesian storage
yet.

## Current Representation

The current representation is:

```text
cartesian:
  crs_origin int64[3]
  tile_origin int64[3]
  position_delta int32[3] or int64[3]
  scale rational numerator/denominator per axis
```

World coordinates are computed as:

```text
real_coordinate = crs_origin + tile_origin + integer_delta * scale
```

PointTile streams remain struct-of-arrays, aligned, and independently
compressed where supported.

## SensorObservationBlock

The block payload starts with `OPXR`, version `1.0`, and zero flags. It stores
a nonzero `sensor_id`, optional `station_id`, optional linked PointTile UUID,
a representation tag, observation count, and one or more typed streams.

Supported representations are:

- `Spherical`
- `SensorNative`

Supported stream kinds include horizontal angle, vertical angle, slope
distance, corrected distance, raw distance, intensity, timestamp, row, column,
return number, atmospheric correction, EDM scale correction, and EDM zero-point
correction.

Supported stream scalar types are `Float64`, `UInt8`, `UInt16`, `UInt32`, and
`Int32`. Each stream has a rational scale, float64 offset, compression
descriptor, and byte payload. Streams use the existing OPX compression
framework; unsupported codecs fail validation.

`Spherical` blocks must contain horizontal angle, vertical angle, and either
slope distance or corrected distance streams. The validator also checks scale
denominators, stream byte counts, linked PointTile UUIDs, and non-negative
float64 distance values.

## Future Non-Breaking Representation Tags

Future point payload versions can add an explicit representation tag without
changing existing Cartesian tiles:

- `cartesian`: the current integer X/Y/Z model.
- `spherical`: angle/range storage for scanner-native or instrument-native
  measurements.
- `sensor_native`: a general representation for native sensor observables and
  projection coordinates.

Existing readers would continue to read `cartesian` tiles. New readers could
select representation-specific decoders based on a PointTile minor version or
an optional companion block that describes native stream semantics.

## Sensor-Native Examples

Sensor-native streams can include:

- horizontal angle
- vertical angle
- slope distance or range
- EDM distance observations
- scanner row and column coordinates
- scanner projection coordinates
- timestamp, scanline, return, and pulse metadata
- raw amplitude or waveform summary attributes
- instrument correction flags
- atmospheric correction metadata
- zero-point and scale correction metadata

These values may be stored as regular typed attributes at first, but a future
representation model should make their coordinate role explicit.

## Why It Matters

Sensor-native storage is valuable for:

- terrestrial laser scanning workflows where raw angle/range observations
  remain important after registration.
- EDM correction workflows involving atmosphere, prism constants, zero point,
  and scale corrections.
- preserving proximity to raw data for audit, reprocessing, and provenance.
- compression, because angular/range grids and scanner rows can be more
  coherent than transformed Cartesian coordinates.
- photo-to-point-cloud and photo-to-mesh projection, where sensor coordinates
  can make image linkage cheaper.
- uncertainty propagation from observations into adjusted coordinates.

## Design Constraints

Future sensor-native support should remain non-breaking:

- Do not reinterpret current PointTile 1.0/1.1 Cartesian streams.
- Store native observables in explicitly typed streams with documented units.
- Keep 8-byte alignment and field-by-field little-endian serialization.
- Keep SpatialIndex references in Cartesian integer bounds so old query
  workflows still work.
- Preserve raw sensor metadata even when a reader cannot evaluate the full
  observation model.
