# OPX Images

The Image block stores encoded image payloads and the metadata needed to place
them in an OPX scene. OPX does not decode or encode image formats in this
layer; it stores the encoded bytes and a declared encoding label.

## Supported Types

- `Panorama`: posed spherical or panoramic image.
- `Perspective`: posed frame camera image with intrinsics.
- `Ortho`: orthophoto with georeferencing.

Supported encoding labels are `JPEG`, `PNG`, `WEBP`, `AVIF`, `TIFF`, and
`Unknown`.

## Pose

Panorama and perspective images require pose:

```text
position int64[3]
orientation_quaternion float64[4]
```

The position uses the same integer coordinate model as point tiles. The
quaternion is stored as four float64 values and is not normalized by the
reader.

Image poses are currently stored directly inside the Image block. OPX does not
yet have a separated transformation record that multiple images, point tiles,
vectors, scan setups, or project models can reference. Future transformation
work should allow image pose records to reference shared station, sensor,
local project, Helmert, or transform-chain definitions when that avoids
duplicating pose context.

## Perspective Intrinsics

Perspective images require:

```text
width, height
focal_x, focal_y
principal_x, principal_y
distortion_model
distortion_parameters[]
```

The dimensions must match the Image block dimensions. Distortion parameters are
opaque float64 values interpreted by the named distortion model.

## Ortho Georeferencing

Ortho images require:

```text
crs_reference
origin int64[3]
pixel_size_x rational
pixel_size_y rational
rotation float64
```

`crs_reference` may be an EPSG reference such as `EPSG:32633` or CRS text. OPX
stores the value but does not parse it in this layer.

## Point Tile Links

Image blocks may link to PointTile blocks by UUID. This allows frame imagery or
orthos to be associated with point data without introducing hardcoded payload
offset dependencies. Dataset validation checks these links when the
RootDirectory is available.

## Encoded Bytes

The encoded image payload is stored as:

```text
uint64 encoded_image_byte_length
uint8 encoded_image_bytes[encoded_image_byte_length]
zero padding to the next 8-byte boundary
```

Truncated encoded bytes, unsupported flags, invalid dimensions, missing
required pose/intrinsics/georeferencing, and unresolved PointTile links fail
validation.

See [transformations.md](transformations.md) for planned shared transform
records and [segmented_scan_storage.md](segmented_scan_storage.md) for future
projection-segment links between images and scan payloads.
