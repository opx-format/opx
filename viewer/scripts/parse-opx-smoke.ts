import { existsSync, readFileSync } from "node:fs";
import { basename } from "node:path";

import { parseOpxDataset } from "../src/core/opxDataset";
import { buildPointCloud, loadPointTiles, recolorPointCloud } from "../src/core/opxTileLoader";
import type { RenderMode } from "../src/core/opxTypes";

const defaultFiles = [
  "../build/viewer-test-data/synthetic.opx",
  "../build/viewer-test-data/synthetic-100k.opx",
  "../build/viewer-test-data/csv_converted.opx"
];

const files = process.argv.slice(2);
if (files.length === 0) {
  files.push(...defaultFiles.filter((file) => existsSync(file)));
}

if (files.length === 0) {
  throw new Error(
    "Usage: npm run smoke:opx -- <file.opx> [more.opx]. No default build/viewer-test-data fixtures were found."
  );
}

for (const file of files) {
  const bytes = readFileSync(file);
  const arrayBuffer = bytes.buffer.slice(bytes.byteOffset, bytes.byteOffset + bytes.byteLength);
  const dataset = parseOpxDataset(basename(file), arrayBuffer);
  const tiles = await loadPointTiles(dataset, { maxLoadedPoints: 500_000, lodMode: "auto", maxResidentTiles: 64 });
  const pointCloud = buildPointCloud(dataset, tiles, "rgb", { maxLoadedPoints: 500_000, lodMode: "auto", maxResidentTiles: 64 });

  for (const mode of ["rgb", "intensity", "classification", "height"] satisfies RenderMode[]) {
    recolorPointCloud(pointCloud, mode);
  }

  console.log(
    `${basename(file)}: blocks=${dataset.rootDirectory.descriptors.length} tiles=${tiles.length} points=${pointCloud.pointCount} metadata=${dataset.metadata.length}`
  );
}
