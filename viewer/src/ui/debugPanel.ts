import { bigintVectorToLabel } from "../core/opxBinaryReader";
import type { LoadedPointCloud, OpxDataset } from "../core/opxTypes";

export function renderDebugPanel(panel: HTMLElement, dataset?: OpxDataset, pointCloud?: LoadedPointCloud): void {
  const heading = panel.querySelector("h2");
  panel.innerHTML = "";
  if (heading) panel.append(heading);
  if (!dataset) {
    panel.append(empty("Spatial index and coordinate diagnostics appear after loading an OPX file."));
    return;
  }

  const lodLevels = dataset.spatialIndex
    ? Array.from(new Set(dataset.spatialIndex.nodes.map((node) => node.lodLevel))).sort((a, b) => a - b)
    : [];
  panel.append(
    definitionList([
      ["Tile count", dataset.pointTileDescriptors.length.toLocaleString()],
      ["Spatial nodes", (dataset.spatialIndex?.nodes.length ?? 0).toLocaleString()],
      ["LOD levels", lodLevels.length ? lodLevels.join(", ") : "none"],
      ["Loaded nodes", (pointCloud?.cacheStats?.residentTiles ?? 0).toLocaleString()],
      ["Visible nodes", (pointCloud?.cacheStats?.visibleTiles ?? dataset.spatialIndex?.nodes.length ?? 0).toLocaleString()],
      ["Evicted nodes", (pointCloud?.cacheStats?.evictedTiles ?? 0).toLocaleString()],
      ["LOD mode", pointCloud?.cacheStats?.lodMode ?? "auto"],
      ["Overview sampling", pointCloud?.cacheStats?.coverageSampling ? `stride ${pointCloud.cacheStats.sampleStride.toLocaleString()}` : "off"],
      [
        "Overview tiles",
        pointCloud?.cacheStats?.coverageSampling
          ? `${pointCloud.cacheStats.coverageTiles.toLocaleString()} / ${pointCloud.cacheStats.coverageSourceTiles.toLocaleString()}`
          : "off"
      ],
      ["Dataset origin", dataset.spatialIndex ? bigintVectorToLabel(dataset.spatialIndex.rootBounds.min) : "tile origin"],
      ["Renderer origin", pointCloud ? bigintVectorToLabel(pointCloud.renderOrigin) : "not loaded"],
      ["Coordinate range", pointCloud ? coordinateRange(pointCloud) : "not loaded"]
    ])
  );

  if (pointCloud?.tileBounds.length) {
    const details = document.createElement("details");
    details.className = "debug-tree";
    const summary = document.createElement("summary");
    summary.textContent = "Tile bounds";
    const list = document.createElement("ol");
    for (const tile of pointCloud.tileBounds.slice(0, 32)) {
      const item = document.createElement("li");
      item.textContent = `${shortUuid(tile.uuid)}: ${tile.pointCount.toLocaleString()} pts, LOD ${tile.lodLevel ?? 0}`;
      list.append(item);
    }
    if (pointCloud.tileBounds.length > 32) {
      const item = document.createElement("li");
      item.className = "muted";
      item.textContent = `${(pointCloud.tileBounds.length - 32).toLocaleString()} more tile(s)`;
      list.append(item);
    }
    details.append(summary, list);
    panel.append(details);
  }
}

function definitionList(rows: [string, string][]): HTMLElement {
  const dl = document.createElement("dl");
  dl.className = "metric-list compact";
  for (const [label, value] of rows) {
    const dt = document.createElement("dt");
    const dd = document.createElement("dd");
    dt.textContent = label;
    dd.textContent = value;
    dl.append(dt, dd);
  }
  return dl;
}

function empty(message: string): HTMLElement {
  const p = document.createElement("p");
  p.className = "muted";
  p.textContent = message;
  return p;
}

function coordinateRange(pointCloud: LoadedPointCloud): string {
  const dx = pointCloud.bounds.max[0] - pointCloud.bounds.min[0];
  const dy = pointCloud.bounds.max[1] - pointCloud.bounds.min[1];
  const dz = pointCloud.bounds.max[2] - pointCloud.bounds.min[2];
  return `${formatNumber(dx)} x ${formatNumber(dy)} x ${formatNumber(dz)}`;
}

function formatNumber(value: number): string {
  return Number.isFinite(value) ? value.toLocaleString(undefined, { maximumFractionDigits: 3 }) : "unknown";
}

function shortUuid(uuid: string): string {
  return uuid.slice(0, 8);
}
