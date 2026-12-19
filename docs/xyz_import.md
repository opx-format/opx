# XYZ / TXT / CSV Import

OPX imports simple text point files through `opx-import-pointcloud`.

Supported delimiters:

- whitespace
- comma
- semicolon
- tab
- auto detection

Required columns are `x`, `y`, and `z`. Optional recognized columns include
`intensity`, `red`, `green`, `blue`, `classification`, `gps_time`,
`return_number`, `number_of_returns`, `scan_angle_rank`, `user_data`,
`point_source_id`, and normal aliases `nx`, `ny`, `nz`.

Header rows are detected when they contain alphabetic tokens, or can be forced
with `--has-header`. When no header or `--columns` list is provided, OPX uses
`x y z`, `x y z intensity`, or `x y z intensity red green blue` depending on
the token count.

Malformed rows are skipped with warnings by default. The public options include
a stricter fail-on-malformed mode for applications.
