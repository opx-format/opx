# Viewer Measurements

The 0.7.0-dev viewer includes first-pass distance and polyline measurement.

Workflow:

1. Enable measurement mode.
2. Click a resident point to add the first measurement point.
3. Click another resident point to show distance.
4. Continue clicking points to build a polyline.
5. Use Clear to remove the current measurement.

Measurements use the OPX coordinate values currently loaded into the viewer.
They do not perform CRS transformation evaluation in the browser. Units are the
stored project units from the CRS/coordinate model.

Limitations:

- picking is approximate CPU picking against resident points
- measurements are not persisted into OPX
- snapping to vectors, planes, meshes, or survey control is not implemented yet
