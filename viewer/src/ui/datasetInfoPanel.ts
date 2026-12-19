import { bigintVectorToLabel } from "../core/opxBinaryReader";
import { BlockType, type LoadedPointCloud, type OpxDataset } from "../core/opxTypes";
import { summarizeViewerScope } from "../core/viewerScope";

export function renderDatasetInfoPanel(panel: HTMLElement, dataset?: OpxDataset, pointCloud?: LoadedPointCloud): void {
  const heading = panel.querySelector("h2");
  panel.innerHTML = "";
  if (heading) panel.append(heading);
  if (!dataset) {
    panel.append(empty("Open an OPX file to inspect its container metadata."));
    return;
  }
  const rows: [string, string][] = [
    ["File", dataset.fileName],
    ["Version", `${dataset.superblock.majorVersion}.${dataset.superblock.minorVersion}`],
    ["File size", `${dataset.superblock.fileSize.toLocaleString()} bytes`],
    ["Blocks", dataset.rootDirectory.descriptors.length.toString()],
    ["Point tiles", dataset.pointTileDescriptors.length.toString()],
    ["Metadata entries", dataset.metadata.length.toString()]
  ];
  if (dataset.crs) {
    rows.push(["CRS", dataset.crs.epsgCode ? `EPSG:${dataset.crs.epsgCode}` : "stored"]);
    rows.push(["Units", dataset.crs.unitName || "unspecified"]);
    rows.push(["WKT", dataset.crs.wkt2Present ? "present" : "absent"]);
    rows.push(["Vertical CRS", dataset.crs.verticalCrsPresent ? "present" : "absent"]);
  }
  if (dataset.spatialIndex) {
    rows.push(["Spatial nodes", dataset.spatialIndex.nodes.length.toString()]);
    rows.push(["Root min", bigintVectorToLabel(dataset.spatialIndex.rootBounds.min)]);
    rows.push(["Root max", bigintVectorToLabel(dataset.spatialIndex.rootBounds.max)]);
  }
  const scope = summarizeViewerScope(dataset, pointCloud);
  if (pointCloud) rows.push(["Loaded points", pointCloud.pointCount.toLocaleString()]);
  if (scope) rows.push(["Viewing scope", scope.label]);
  const transformCount = dataset.rootDirectory.descriptors.filter((descriptor) => descriptor.blockType === BlockType.Transform).length;
  const qualityCount = dataset.rootDirectory.descriptors.filter((descriptor) => descriptor.blockType === BlockType.Quality).length;
  rows.push(["Transforms", transformCount ? transformCount.toLocaleString() : "none"]);
  rows.push(["Quality", qualityCount ? `${qualityCount.toLocaleString()} block(s)` : "not present"]);
  panel.append(definitionList(rows));
  if (scope?.isPartial) {
    const notice = document.createElement("p");
    notice.className = "notice";
    notice.dataset.testid = "viewer-scope-notice";
    notice.textContent = scope.detail;
    panel.append(notice);
  }

  if (dataset.metadata.length) {
    const details = document.createElement("details");
    const summary = document.createElement("summary");
    summary.textContent = "Metadata";
    const list = document.createElement("dl");
    list.className = "metric-list compact";
    for (const entry of dataset.metadata.slice(0, 16)) {
      const dt = document.createElement("dt");
      const dd = document.createElement("dd");
      dt.textContent = entry.key;
      dd.textContent = String(entry.value);
      list.append(dt, dd);
    }
    details.append(summary, list);
    panel.append(details);
  }
}

function definitionList(rows: [string, string][]): HTMLElement {
  const dl = document.createElement("dl");
  dl.className = "metric-list";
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
