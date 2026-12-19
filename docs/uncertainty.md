# Quality And Uncertainty

OPX 0.3.0 added an optional `Quality` block for quality, covariance, and
uncertainty metadata. It is a structural foundation for survey-grade quality
records; it does not perform least-squares adjustment, covariance propagation,
or confidence interval interpretation.

## Targets

Each `QualityRecord` can target:

- `Dataset`
- `PointTile`
- `ControlPoint`
- `ScanSetup`
- `SurveyObservation`
- `Transform`

PointTile targets may use a block UUID. Other target kinds use the numeric
`target_id` namespace of the related block.

## Covariance Encodings

Supported covariance encodings are:

- `None`: no numeric covariance values.
- `Scalar`: one non-negative value.
- `Diagonal3`: three non-negative diagonal values.
- `Matrix3x3`: nine finite values in row-major order.
- `Matrix6x6`: thirty-six finite values in row-major order.

The block also stores a unit string, optional confidence level, and
MetadataValue entries for profile-specific quality notes.

## Validation

The validator checks:

- payload magic `OPXU` and version `1.0`.
- flags are zero.
- covariance value count matches the declared covariance type.
- values are finite.
- scalar and diagonal covariance values are non-negative.
- optional confidence level is finite and positive.
- referenced PointTile UUIDs exist when a RootDirectory is available.
- nested metadata entries have valid keys and supported value types.

Survey observations may already store residuals and sigma values. The Quality
block complements those fields with reusable covariance metadata that can
target datasets, tiles, stations, observations, and transforms without changing
the older block layouts.
