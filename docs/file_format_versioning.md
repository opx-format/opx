# File Format Versioning

OPX uses separate versions for the project, the container, and each typed
payload. This keeps compatibility decisions local and explicit.

## Project Version

The library and tools use semantic project versions. The first developer
preview is `0.1.0`. Project versions describe source, API, CLI, packaging, and
documentation changes.

## Container Version

The Superblock stores `major_version` and `minor_version` for the top-level
container. Readers currently accept the supported OPX 1.0 container version and
reject unknown major versions or newer minor versions.

## Payload Versions

Every typed block payload has its own version fields. Examples include CRS,
Metadata, PointTile, SpatialIndex, Image, VectorLayer, Survey, Grid,
LodSummary, Transform, Integrity, GeodeticMetadata, Quality,
SensorObservation, and future extension blocks.

Payload readers should:

- Reject unknown major versions.
- Reject newer minor versions unless forward-compatible parsing rules are
  explicitly documented.
- Validate unsupported flags before trusting optional fields.

## Feature Flags

Superblock feature flags describe required top-level capabilities such as
Metadata, CRS, and SpatialIndex presence. Unknown required feature flags fail
validation because an older reader cannot safely interpret the file.

Block descriptor flags mark individual payload requirements. Unknown optional
block types can be preserved by tools that do not understand them. Unknown
required block types fail validation.

## Unknown Optional Blocks

Forward compatibility depends on preserving unknown optional blocks. Dataset
rewrite tools must carry the original descriptor UUID and raw payload bytes
into the rewritten file unless the user explicitly asks to remove them.

## Compatibility Notes

OPX 0.1.0 is not a final stable file-format contract. Binary compatibility
decisions should favor safe rejection over partial interpretation when a reader
does not understand a required feature, block type, payload version, or flag.
