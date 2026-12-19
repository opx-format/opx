import { compressionCodecName, type LoadedPointCloud, type OpxDataset } from "../core/opxTypes";
import type { ViewerLayer } from "../core/layerModel";

export function renderLayerPanel(
  panel: HTMLElement,
  dataset?: OpxDataset,
  pointCloud?: LoadedPointCloud,
  layers: ViewerLayer[] = [],
  onToggle?: (layerId: string, visible: boolean) => void
): void {
  const heading = panel.querySelector("h2");
  panel.innerHTML = "";
  if (heading) panel.append(heading);
  if (!dataset) {
    panel.append(message("No layers loaded."));
    return;
  }
  panel.append(summaryRow("PointTile blocks", dataset.pointTileDescriptors.length.toLocaleString()));
  panel.append(summaryRow("Spatial nodes", (dataset.spatialIndex?.nodes.length ?? 0).toLocaleString()));
  panel.append(summaryRow("Loaded points", (pointCloud?.pointCount ?? 0).toLocaleString()));
  if (layers.length) {
    panel.append(summaryLabel("Visibility"));
    for (const layer of layers) {
      const checkbox = document.createElement("input");
      checkbox.type = "checkbox";
      checkbox.checked = layer.visible;
      checkbox.dataset.testid = `layer-toggle-${layer.id.replace(/[^a-z0-9_-]/gi, "-")}`;
      checkbox.addEventListener("change", () => onToggle?.(layer.id, checkbox.checked));
      const label = document.createElement("label");
      label.className = "layer-toggle";
      const text = document.createElement("span");
      text.textContent = `${layer.name} (${layer.pointCount.toLocaleString()} pts, ${layer.tileUuids.length.toLocaleString()} tiles)`;
      label.append(checkbox, text);
      panel.append(label);
    }
  }
  if (pointCloud?.attributeNames.length) {
    const attributes = document.createElement("p");
    attributes.className = "attributes";
    attributes.textContent = pointCloud.attributeNames.join(", ");
    panel.append(summaryLabel("Attributes"), attributes);
  }
  if (pointCloud) {
    const codecs = Array.from(new Set(pointCloud.tiles.flatMap((tile) => tile.compression.map((descriptor) => compressionCodecName(descriptor.codec))))).sort();
    panel.append(summaryLabel("Compression"), message(codecs.join(", ")));
  }
}

function summaryRow(label: string, value: string): HTMLElement {
  const row = document.createElement("div");
  row.className = "summary-row";
  const span = document.createElement("span");
  const strong = document.createElement("strong");
  span.textContent = label;
  strong.textContent = value;
  row.append(span, strong);
  return row;
}

function summaryLabel(label: string): HTMLElement {
  const h = document.createElement("h3");
  h.textContent = label;
  return h;
}

function message(text: string): HTMLElement {
  const p = document.createElement("p");
  p.className = "muted";
  p.textContent = text;
  return p;
}
