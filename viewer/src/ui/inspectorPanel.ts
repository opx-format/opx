import type { PickedPoint } from "../interaction/picking";

export interface InspectorPanel {
  render(point?: PickedPoint): void;
}

export function createInspectorPanel(panel: HTMLElement): InspectorPanel {
  const heading = panel.querySelector("h2");
  const render = (point?: PickedPoint): void => {
    panel.innerHTML = "";
    if (heading) panel.append(heading);
    if (!point) {
      panel.append(message("Click a resident point to inspect coordinates and attributes."));
      return;
    }
    const copy = document.createElement("button");
    copy.type = "button";
    copy.className = "button";
    copy.dataset.testid = "copy-coordinates";
    copy.textContent = "Copy coordinates";
    copy.addEventListener("click", () => {
      void navigator.clipboard?.writeText(point.world.map((value) => value.toFixed(3)).join(", "));
    });
    panel.append(
      definitionList([
        ["World XYZ", point.world.map((value) => value.toLocaleString(undefined, { maximumFractionDigits: 3 })).join(", ")],
        ["Tile", point.tileId.slice(0, 8)],
        ["Point index", point.tilePointIndex.toLocaleString()],
        ["RGB", point.rgb ? point.rgb.join(", ") : "not stored"],
        ["Intensity", point.intensity?.toLocaleString() ?? "not stored"],
        ["Classification", point.classification?.toLocaleString() ?? "not stored"]
      ]),
      copy
    );
  };
  render();
  return { render };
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
