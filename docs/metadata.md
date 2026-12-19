# OPX Metadata

The Metadata block provides a small JSON-like key/value layer without adding a
JSON dependency. It is intended for project, survey, software, provenance, and
other descriptive fields that should survive normal OPX tooling.

## Keys

Keys are UTF-8 strings and must be non-empty and unique inside one Metadata
block. Namespaces are expressed by convention with dots:

```text
project.name
project.author
survey.date
software.name
software.version
```

OPX does not assign special semantics to dot-separated segments in this draft;
they remain ordinary keys that applications can group in their UI.

## Values

Supported value types are:

- string
- int64
- uint64
- float64
- bool
- null

The public API exposes typed setters and getters:

```cpp
opx::MetadataBlock metadata;
metadata.set_string("project.name", "sample");
metadata.set_uint64("survey.point_count", 1000);
metadata.set_bool("project.public", true);

std::string name = metadata.get_string("project.name");
```

Missing keys or wrong typed getters throw `opx::MetadataError`.

## Binary Compatibility

Metadata payloads start with `OPXM`, version 1.0, flags, and an entry count.
Entries are serialized field-by-field in little-endian order. Strings are
stored as `uint64` byte length, UTF-8 bytes, and zero padding to the next
8-byte boundary.

Duplicate keys, empty keys, unknown value types, unsupported flags, nonzero
padding, and truncated payloads fail validation. Tools that rewrite OPX files
parse and reserialize known Metadata blocks, while unknown optional blocks
remain byte-for-byte preserved through the RawBlock path.
