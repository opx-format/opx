# DocSys project profile 1

Status: experimental interoperability profile for OPX 1.0 Extension blocks.
Profile identifier: `docsys.cloudview.project/1`. The reference tool uses
Python 3.10+ and its standard library. The base OPX version stays unchanged.
A generic reader can skip the optional blocks. To retain a working project,
preserve all three blocks, their roles and the profile layout together.
The standalone OPX Viewer detects this profile on open. The native C++ library
and the viewer provide independent read-only implementations. Use the Python
tool below to write projects.

## Open a project in the standalone viewer

Open or drop the .opx file. The DocSys scene uses WebGL 2. Drag to orbit,
right-drag to pan and scroll to zoom. Use **Fit project** to recover the full
extent. Toggle layers to expose the model, select a saved view or review point,
and expand the workspace data to inspect stored values. Station previews use
embedded E57 imagery when available.

Click a Revit triangle to inspect its owner. Expand **Instance**, **Type** or an
IFC group for values. **No IFC link** means the selected element has no matching
index entry. A review marker in a cloud-only file does not create BIM properties.
The viewer reads the packaged index. To check the original IFC bytes as well,
run the native verification command below.

The viewer loads RGB cache tiles into memory and supports Revit JSON geometry
(v1) and binary geometry (v2). The viewer limits counted geometry to 2 GiB. Allow additional memory for textures
and GPU buffers. Surface support covers mesh parts and base detail only.
Adaptive refinement, immersive station navigation and CAD editing are outside
this viewer path. Workspace JSON is available for inspection.

## Native C++ reader

Build the CMake target `opx-project-info`. Use the following commands with the
executable on PATH. Replace OWNER with the document-scoped key from a mesh
owner range, quoted for your shell. A numeric Revit element ID alone is
generally insufficient.

```sh
opx-project-info --docsys project.opx
opx-project-info --docsys project.opx --state
opx-project-info --docsys project.opx --component OWNER
opx-project-info --docsys project.opx --verify-ifc
```

Include `<opx/docsys_project.hpp>` and construct `opx::DocSysProject` with an
immutable `opx::RangeReader&` that outlives it. Construction checks profile
roles, chooses the highest intact state generation and inventories stored
ZIP/ZIP64 members and cache tiles. The native reader expects no ZIP comment,
at most 100,000 entries and a central directory of at most 64 MiB.

- Use `generation()`, `state_json()`, `manifest_json()`, `members()` and `clouds()`
  for project discovery.
- `read_slice(name, offset, count)` uses member-relative offsets. For CRC
  checking use `read_member(name, byteLimit)` on a complete member.
- `component_json(owner)` resolves the instance, optional type and linked IFC
  properties. Element and property tables are each limited to 256 MiB here.
  Use `verify_ifc()` to stream and hash the embedded IFC and its property index.
  Opening a project alone does not verify every payload.

## Interoperability checks

With Python 3.10+ available at CMake configuration time, build the CLI and run
`ctest -R opx-docsys-interop --output-on-failure` in the build directory.
From the viewer directory run `npx playwright test docsys.spec.ts`. The tests
generate a small binary mesh and simulate a damaged newer state slot.

## Sharing a project

The archive can contain complete source files, property sets, source paths,
images and review notes. Hiding a layer does not remove its bytes. Inspect
both state slots and all assets before sharing. Build public examples from
synthetic inputs in a fresh archive.

## Inspect or create a project

Run from the repository root:

```sh
python scripts/docsys_project.py project.opx
python scripts/docsys_project.py project.opx --verify
python scripts/docsys_project.py new.opx --pack assets state.json
python scripts/test_docsys_project.py
```

The first command reports the identity, selected generation, source IDs, entry
count and state field names. In Python, `inspect_project(path)["state"]` returns
the complete selected state. Inspection checks layout and referenced resources.
Verification additionally reads every ZIP member through its CRC and compares
both IFC SHA-256 digests. It does not authenticate the producer, parse IFC STEP,
prove spatial registration, decode every triangle or qualify point accuracy.

Packing takes a prepared archive tree (including docsys-project.json) and a
separate state object without the profile wrapper. Include only intended files.
Use a stable input snapshot. The writer builds a fresh identity, verifies the
candidate and publishes by hard link without overwriting an existing file.
Allow space for two archive copies on the destination volume. It requires a
filesystem supporting hard links. It does not convert raw E57 or RVT files.
Inspection materializes JSON metadata, up to 512 MiB for model.json, 256 MiB
each for the element table and IFC index, 1 MiB for the root manifest and
64 MiB per other manifest. Parsed objects can use substantially more RAM.
The ZIP central directory is loaded before the 100,000-entry check.

## Wire layout

Integers are little endian. UUIDs use RFC byte order. The 136-byte OPX header
has version 1.0, actual file length, root at 136, zero spatial and metadata
offsets, flags and reserved bytes. The OPXD 1.0 directory has exactly three
contiguous 48-byte Extension descriptors (kind 255, version 1.0, flags zero).
The role UUIDs are UUIDv5, URL namespace, with the role appended to
`https://docsys.de/opx/project/v1/`.

| Role | Start | Length | UUID |
| --- | ---: | ---: | --- |
| state-a | 296 | 4194304 | a07b1867-53b1-5e8a-99f5-d286f5ab4951 |
| state-b | 4194600 | 4194304 | 876c0e37-e09d-565e-8232-8be2c1b1a471 |
| assets | 8388904 | to EOF | acda08b6-42fc-5d0e-8942-c2ebb8b5f995 |

Each state slot begins with ASCII DSSTATE1, uint64 generation, uint64 payload
length and SHA-256 over the two little-endian integers followed by the exact
payload bytes. The UTF-8 JSON payload contains `profile` and an object `state`.
Ignore invalid slots. Select the greatest valid generation, preferring A on
ties. Fail if neither is valid. For state-only saves CloudView invalidates the
inactive slot, flushes, writes and flushes the body, then commits and flushes
the header. Writers must serialize updates and check identity and generation.
Changed assets require a fresh archive. The reference packer writes generation
one in A. Local cache receipts and lock files are outside this contract.

## Archive and point access

The assets block is a self-contained stored ZIP with ZIP64 as needed, offsets
relative to that block. Use contiguous local records in directory order,
no encryption, compression, data descriptors, duplicate case-folded names,
directory records, absolute paths, backslashes, colons or dot components.
CloudDraft indexes local headers and reads ranges directly. Consumers must
confine reads to the declared member and distinguish partial reads from CRC
verification. Keep the original file available for attached CAD references.

`docsys-project.json` contains the same profile, a sources array and optional
nullable revitModel and surfaceMesh objects. Each present model token is 32
lowercase hex digits and must match its state counterpart. At least one cloud,
Revit model or Surface mesh is required. CloudDraft point attachment needs a cloud.

* A source has unique id matching `[a-z0-9_-]+`, source path
  `sources/<id>.e57`, byte size and mtime in nanoseconds.
* An edited cloud uses an edit- prefixed id and edited=true. Its cache manifest
  has edited=true and an empty images array. No original E57 is implied.
* Each cloud uses `cache/<id>/manifest.json` with cacheVersion 3. The CAD
  subset requires potree2/metadata.json, hierarchy.bin and octree.bin under
  that cache. Preserve scan, panorama, tile and image resources. Local source
  paths in cache metadata are hints. Resolve sources through the archive.
  These stored octrees are distinct from native OPX PointTiles.

## Revit, CloudDraft and IFC

Under `revit/<token>/`, model.json describes document, view, session,
coordinate mode, origin in metres, materials and meshes. Apply the saved
origin, quaternion (xyzw) and scale when restoring local metre geometry.
Texture names use texture- followed by lowercase hex and .png, .jpg or .jpeg.

* Version 1 stores positions, normals, uv and indices inline. Legacy models
  can be display-only. Version 2 references geometry.bin via geometryFile
  and geometryBytes (at most 1 GiB). Consecutive meshes use byte offset and
  scalar positionsCount, normalCount, uvCount, indexCount. Each writes XYZ,
  optional normals and optional UV as little-endian float32, then triangle
  indices as little-endian uint32. Normals match position count, UV has two
  scalars per vertex. The last index ends at geometryBytes.
* The optional elementsFile points to elements.json version 1. Each mesh's
  owners array contains increasing [firstTriangle, elementKey] pairs starting
  at zero. Each run ends before the next start or at mesh end. Empty keys
  denote unassigned faces. Resolve the key in elements, then typeKey in types.
  Retain document scope, uniqueId, elementId, category, family and type,
  parameter ID, shared GUID, storage, raw value, display string and unit.
  Revit internal doubles and formatted display values have different units
  and rounding rules. Never infer ownership from material or triangle order.
* state.revitModel.ifc records name, sha256, index and count. The two lowercase
  SHA-256 digests identify the exact bytes of source-<digest>.ifc and
  ifc-<digest>.json respectively. Index version 1 carries schema, objects
  keyed by elementKey and definitions. Object fields include globalId,
  ifcClass, name, tag, storey and groups of [scope, definition ID]. Resolve
  IDs as decimal string keys to name and values. The producer matches stored
  IFC GUIDs or compressed Revit export IDs and omits ambiguous links. Keep
  unlinked Revit records. The original IFC preserves relationships beyond
  the query index. No editable RVT reconstruction is implied.

## Surface and workspace

surfaceMesh selects an asset in surface/project.json, with visible boolean,
finite translation, unit quaternion and nonzero scale components. Under
surface/assets/<id>/ keep the meshLod descriptor and its resources, or the
previewParts/parts with key.bin, key-index.bin, optional key-uv.bin and
texture or key-colors.bin. Embedded meshes are a subset of a Surface project.

Preserve state version 1 and unknown fields. savedViews, reviewPoints,
sectionWorkspace, analysisRecipe and inspectionCases carry named views,
review locations, section and plan settings, analysis inputs and cases.
Retain projectIds, visibleProjects, camera, cloudCamera, mode, panorama,
measurements, controls, mapOverrides, panel flags and details. A recipe
can require recomputation. Selections and inspection cases do not certify
a measured result. The reference tool preserves these application objects
without executing or interpreting their UI operations.
