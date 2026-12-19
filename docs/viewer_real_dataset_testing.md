# Viewer Real Dataset Testing

Large files are not checked into the repository or required in CI. Use this
workflow locally when validating real terrestrial scan projects.

## Convert

```sh
opx-converter input.e57 output_viewer.opx --preset viewer --validate --summary --report report.json
```

For very large E57 files, tune chunking and memory:

```sh
opx-converter input.e57 output_viewer.opx --preset viewer --chunk-size 250000 --max-memory-mb 2048 --validate --summary --report report.json
```

## Check Layout

```sh
opx-check-layout output_viewer.opx --profile viewer
opx-benchmark output_viewer.opx --stream-tiles 32 --json benchmark.json
```

Record:

- file size
- PointTile count
- largest PointTile payload
- total PointTile payload bytes
- compression status
- LOD presence
- estimated viewer memory, including decoded stream bytes and compact GPU
  buffer bytes

## Load In Viewer

```sh
cd viewer
npm install
npm run dev
```

Open `output_viewer.opx` and validate:

- metadata appears before all PointTiles are loaded
- resident tile and point budgets cap memory
- visible/queued/resident/evicted tile diagnostics update
- render modes work
- bounding boxes align with the point cloud
- point picking returns plausible coordinates
- measurements and clipping remain responsive

On small or integrated GPUs, start with the Overview streaming preset and LOD
mode Auto. The Viewer now checks the browser-reported WebGPU storage-buffer
limit before allocating point buffers; if a selected Full/Detail budget is too
large for the adapter, lower the Point budget or Resident tiles instead of
raising both at once.

## Reporting

When filing viewer issues, include:

- browser and version
- GPU/adapter if visible
- OPX package/version
- converter report
- layout check output
- benchmark JSON
- benchmark memory split fields:
  `estimated_viewer_overview_decoded_stream_bytes`,
  `estimated_viewer_overview_gpu_buffer_bytes`,
  `estimated_viewer_decoded_stream_bytes`, and
  `estimated_viewer_gpu_buffer_bytes`
- screenshot or short screen recording
