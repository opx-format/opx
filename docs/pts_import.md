# PTS Import

The PTS importer supports the common structure where each scan block starts
with a point-count line followed by point rows.

Recognized point rows:

- `x y z`
- `x y z intensity`
- `x y z intensity red green blue`

Multiple scan blocks are accepted. OPX records the scan block count in metadata
so future survey or scan-setup enrichment can preserve richer station
boundaries without changing the current PointTile payload layout.

The importer validates point-count blocks and warns when a block declares more
points than are available.
