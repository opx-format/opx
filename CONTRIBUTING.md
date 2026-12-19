# Contributing To OPX

OPX is currently a C++20 developer-preview library and binary format draft.
Contributions should keep the public API clear, the binary layout explicit,
and validation conservative.

## Build And Test

Use a C++20 compiler and CMake:

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

Build examples when changing public APIs:

```sh
cmake -S . -B build-examples -DOPX_BUILD_EXAMPLES=ON
cmake --build build-examples
ctest --test-dir build-examples --output-on-failure
```

Run the release smoke target before release candidates:

```sh
cmake --build build --target opx_release_check
```

## Coding Style

- Use C++20 and the standard library only unless a dependency is explicitly
  accepted for the project.
- Keep public headers self-contained.
- Keep namespaces under `opx`.
- Prefer explicit, readable code over clever abstractions.
- Do not introduce global mutable state.
- Serialize binary payloads field-by-field in little-endian order.
- Do not raw-dump structs to disk.
- Keep 8-byte alignment decisions documented near binary layout code.
- Return clear validation errors for malformed files.

## Tests

Every binary payload change should include roundtrip and validation tests.
When adding a CLI behavior, add a CTest smoke test where practical. When
changing install/export behavior, keep the CMake package consumer test passing.

## Adding A New Block Type

1. Add a public header for the block type in `include/opx`.
2. Add implementation in `src` with explicit little-endian read/write helpers.
3. Add a `BlockType` value or use `Extension` for experimental payloads.
4. Add validation for magic, versions, flags, counts, offsets, truncation, and
   cross-block references.
5. Add Dataset parsing only if the block is a stable public feature.
6. Add CLI summaries to `opx-info` and validation to `opx-validate`.
7. Add tests for valid roundtrip, invalid flags, invalid references, and
   truncated payloads.
8. Update `docs/specification.md`, `docs/binary_layout.md`, and any
   feature-specific documentation.

Unknown optional blocks must remain preservable by Dataset rewrite tools.

