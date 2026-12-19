# TransformBlock

OPX 0.2.0 adds a non-breaking optional `Transform` block for transformation
and pose records. It is a storage foundation only; OPX does not yet evaluate a
full transformation graph.

## Payload

- Magic: `OPXF`
- Version: `1.0`
- Flags: must be zero
- Record count: `uint64`
- Records: explicit field-by-field little-endian values

Each record stores a `transform_id`, UUID, type, optional parent transform id,
name, source CRS text, target CRS text, type-specific numeric parameters, and
metadata entries using `MetadataValue`.

Supported record types are `Matrix4x4`, `QuaternionTranslation`,
`Helmert7Parameter`, `LocalEngineeringTransform`, `StationPose`, and
`SensorPose`.

Strings are encoded as `uint64` byte length, UTF-8 bytes, and zero padding to
the next 8-byte boundary. No C++ structure is raw-dumped.

## Validation

Validation checks supported version, zero flags, unique nonzero transform IDs,
non-empty names, finite numeric parameters, finite nonzero quaternions, valid
parent references, and payload truncation.
