# PLY Import

OPX `0.4.0` includes a PLY vertex importer for ASCII, binary
little-endian, and binary big-endian PLY files.

The importer parses the header, requires a `vertex` element, and maps supported
vertex properties:

- `x`, `y`, `z`
- `red`, `green`, `blue`
- `intensity`
- `classification`
- `nx`, `ny`, `nz` as OPX `normal_x`, `normal_y`, `normal_z` attributes

PLY files without a vertex element or without XYZ properties fail with clear
errors.

Binary PLY support is intentionally limited to scalar vertex properties. List
properties on non-vertex elements are skipped; list properties on the `vertex`
element fail because OPX PointTiles require one scalar value per point and per
attribute component in this importer.
