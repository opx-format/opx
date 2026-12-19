# IntegrityBlock

OPX 0.2.0 adds an optional `Integrity` block for per-block payload checksums.
The block is forward-compatible because it is stored as a normal optional
top-level block instead of changing `BlockDescriptor`.

## Payload

- Magic: `OPXZ`
- Version: `1.0`
- Flags: must be zero
- Entry count: `uint64`

Each entry stores `algorithm`, `checksum`, `block_uuid`, `payload_offset`,
`payload_size`, and `flags` in explicit little-endian fields. CRC32 entries
checksum block payload bytes, not descriptor bytes.

Supported algorithms are `None` and `CRC32`. The built-in CRC32 implementation
uses the standard Ethernet/ZIP polynomial and does not require external
dependencies.

## Rewrite Behavior

`opx-rewrite` regenerates IntegrityBlock entries when it rewrites a file,
because block payload offsets can change. The generated 0.2.0 IntegrityBlock
checks all non-Integrity block payloads and intentionally avoids self-checksum
cycles.

## Validation

Validation checks version, flags, duplicate entries, known algorithms,
referenced block UUIDs, descriptor offset/size matches, and CRC32 mismatches
when payload bytes are available.

`opx-validate` is the canonical full-file integrity verifier and rereads
payload bytes when an IntegrityBlock is present. The high-level `Dataset`
reader validates the IntegrityBlock metadata and RootDirectory references
without hashing every payload during `open_dataset`, which keeps large archives
range-readable and avoids surprising full-file reads in interactive tools.

DatasetBuilder computes CRC32 incrementally while copying staged PointTile
payloads into the output file. It uses a fixed 64 KiB buffer and never retains
all tile payload bytes at once. Non-staged blocks are serialized and hashed one
at a time, bounding temporary checksum memory by the largest individual block.
The E57 and uncompressed LAS importers both use this staged builder path.
