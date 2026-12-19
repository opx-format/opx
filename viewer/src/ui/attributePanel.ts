import { AttributeType, type LoadedPointCloud } from "../core/opxTypes";

export function renderAttributePanel(panel: HTMLElement, pointCloud?: LoadedPointCloud): void {
  const heading = panel.querySelector("h2");
  panel.innerHTML = "";
  if (heading) panel.append(heading);
  if (!pointCloud) {
    panel.append(message("Load points to discover PointTile attributes."));
    return;
  }
  const rows: [string, string][] = [];
  const seen = new Set<string>();
  for (const tile of pointCloud.tiles) {
    for (const attribute of tile.schema.attributes) {
      if (seen.has(attribute.name)) continue;
      seen.add(attribute.name);
      rows.push([
        attribute.name,
        `${AttributeType[attribute.type] ?? attribute.type} x${attribute.componentCount}${attribute.unit ? `, ${attribute.unit}` : ""}`
      ]);
    }
  }
  panel.append(definitionList(rows.length ? rows : [["Attributes", "none"]]));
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

function message(text: string): HTMLElement {
  const p = document.createElement("p");
  p.className = "muted";
  p.textContent = text;
  return p;
}
