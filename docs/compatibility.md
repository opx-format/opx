# OPX Compatibility

Forward compatibility is a core OPX design goal. Readers should reject data
only when continuing would be unsafe, and rewrite tools should avoid discarding
information they do not understand.

## Unknown Optional Blocks

Unknown optional top-level block types are allowed. The Dataset reader exposes
them as:

```cpp
struct RawBlock {
    opx::BlockDescriptor descriptor;
    std::vector<std::uint8_t> payload;
};
```

The descriptor keeps the raw numeric `block_type`, version, flags, offsets,
size, and UUID. The payload stores the exact bytes from the descriptor payload
range.

## Unknown Required Blocks

Unknown block types marked with the required descriptor flag fail validation.
This is intentional: a reader that does not understand a required block cannot
know whether the rest of the file is safe or meaningful to process.

## Safe Rewrite

`rewrite_dataset_preserving_unknown_blocks` rebuilds a file without discarding
unknown optional blocks. It:

- reads supported known blocks through normal parsers
- reserializes known Metadata blocks through the stable Metadata writer
- reserializes known Image blocks through the stable Image writer
- reserializes known VectorLayer blocks through the stable VectorLayer writer
- reserializes known Survey blocks through the stable Survey writer
- reserializes known Grid blocks through the stable Grid writer
- reserializes known PointTile blocks while preserving supported stream
  compression descriptors
- copies unknown optional payload bytes exactly
- preserves block UUIDs
- assigns new 8-byte-aligned payload offsets
- rebuilds the Superblock and RootDirectory
- patches SpatialIndex PointTile payload offsets after PointTiles are rewritten
- validates the rewritten output by default

The `opx-rewrite` CLI exposes this behavior:

```sh
opx-rewrite input.opx output.opx
```

Known-but-not-yet-implemented payload families, such as future scene graph
blocks, are also treated as raw passthrough payloads by the rewrite path.

## Current Limits

OPX still rejects unknown Superblock feature flags, unknown Metadata payload
flags, unknown Image payload flags, unknown VectorLayer payload flags, unknown
Survey payload flags, unknown Grid payload flags, unknown CRS payload flags,
unknown PointTile payload flags, unknown PointTile compression descriptor
flags, unsupported compression codecs, and unknown SpatialIndex payload flags.
Those flags affect structures the current reader attempts to interpret, so
ignoring them would be unsafe.
