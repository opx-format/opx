# Security Policy

## Reporting Security Issues

Please report security-sensitive OPX issues privately to:

```text
opx@example.com
```

Include the affected version or commit, platform, a concise reproduction, and
whether a malformed OPX file is involved. Do not publish proof-of-concept
crashes for parser issues before maintainers have had time to respond.

## Parser Safety

OPX binary parsing is security-sensitive. Readers must treat files as
untrusted input and validate:

- Magic values and payload versions
- File sizes, offsets, ranges, and 8-byte alignment
- Descriptor counts and stream counts
- Cross-block UUID and offset references
- Integer overflow risks in size calculations
- Unsupported compression codecs and flags
- Truncated variable-length strings and payload arrays

The developer preview does not claim fuzzing coverage or production hardening.
Security fixes may change validation behavior in patch releases.

