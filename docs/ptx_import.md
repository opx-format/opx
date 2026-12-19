# PTX Import

The PTX importer handles the common registered-grid form:

1. column count
2. row count
3. scanner registered position
4. scanner axes
5. 4x4 transform matrix
6. grid point records

Header transform lines are preserved as metadata. Point records are imported as
XYZ plus optional intensity and RGB. Common invalid grid placeholders with
zero XYZ and zero intensity are skipped with warnings.

This first implementation does not evaluate or apply the PTX transform graph;
it preserves transform metadata for later survey/native scan work.
