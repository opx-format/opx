# OPX Survey Blocks

Survey blocks store survey control and observation data that anchors OPX scene
content to field measurements. The first implementation defines stable binary
storage and validation for control points, scan setups, observations, and
adjustment residuals.

The Survey payload uses the `ControlPoints` top-level block type and starts
with `OPXS`, version 1.0.

## Control Points

Each control point stores:

- stable `id`
- non-empty `name`
- integer `position` as `int64[3]`
- per-axis accuracy values as `float64`
- point type: `Unknown`, `Control`, `Check`, `Tie`, or `Temporary`
- MetadataValue attributes

Accuracy values must be finite and non-negative.

Future metadata conventions should distinguish accuracy, standard deviation,
variance, covariance, confidence level, quality class, and adjustment status.
Full covariance matrices are not a dedicated binary field yet, but they can be
preserved as MetadataValue entries using stable keys until a compact matrix
encoding is defined.

## Scan Setups

Each scan setup stores:

- stable `id`
- `name`
- integer `position`
- orientation quaternion as `float64[4]`
- timestamp text
- instrument name
- serial number
- MetadataValue attributes

Quaternion values must be finite. OPX stores the quaternion values as supplied
and does not normalize them in this layer.

Station covariance, instrument calibration, setup uncertainty, and registration
quality metadata are planned conventions. They should be stored on the scan
setup record or in dataset metadata with keys such as
`survey.adjustment.method`, `quality.station_covariance`, and
`observation.uncertainty_model`.

## Observations

Each observation stores:

- stable `id`
- referenced `setup_id`
- referenced `target_control_point_id`
- observed integer position
- residual X/Y/Z values
- sigma X/Y/Z values
- MetadataValue attributes

Observations must reference existing setup and control point ids in the same
SurveyBlock. Sigma values must be finite and non-negative. Residual values
must be finite.

The current block stores adjusted positions, residuals, and sigmas. It does
not yet store raw angle/range observations as first-class coordinate
observables, covariance matrices, variance factor, or network adjustment
provenance. Those are planned as metadata conventions and future
sensor-native/observation extensions.

## Attributes

Record attributes use the same JSON-like `MetadataValue` model as the OPX
Metadata block:

- string
- int64
- uint64
- float64
- bool
- null

Attribute keys must be non-empty and unique within one control point, setup, or
observation.

## CLI

`opx-create-sample --with-survey` writes two control points, one scan setup,
and two observations.

`opx-info` prints survey block count plus the control point, scan setup, and
observation counts for each Survey block.

## Planned Survey Metadata

See [geodetic_metadata.md](geodetic_metadata.md) for the broader roadmap. High
priority survey items include:

- coordinate quality and uncertainty conventions
- control point covariance
- station covariance
- observation uncertainty and covariance
- adjustment method, constraints, variance factor, and residual statistics
- links from scan setups and observations to future separated transformation
  records
