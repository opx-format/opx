import { formatDistance, polylineLength, type MeasurementState } from "../interaction/measurements";

export interface MeasurementPanel {
  state: MeasurementState;
  render(): void;
  onChange(callback: (state: MeasurementState) => void): void;
}

export function createMeasurementPanel(panel: HTMLElement): MeasurementPanel {
  const heading = panel.querySelector("h2");
  const state: MeasurementState = { enabled: false, points: [] };
  const callbacks: Array<(state: MeasurementState) => void> = [];

  const notify = () => callbacks.forEach((callback) => callback({ enabled: state.enabled, points: [...state.points] }));
  const render = (): void => {
    panel.innerHTML = "";
    if (heading) panel.append(heading);
    const enabled = document.createElement("input");
    enabled.type = "checkbox";
    enabled.checked = state.enabled;
    enabled.dataset.testid = "measurement-toggle";
    enabled.addEventListener("change", () => {
      state.enabled = enabled.checked;
      notify();
      render();
    });
    const clear = document.createElement("button");
    clear.type = "button";
    clear.className = "button";
    clear.dataset.testid = "clear-measurements";
    clear.textContent = "Clear";
    clear.addEventListener("click", () => {
      state.points = [];
      notify();
      render();
    });
    panel.append(labeled("Measurement mode", enabled), clear);
    panel.append(
      definitionList([
        ["Picked points", state.points.length.toLocaleString()],
        ["Distance", state.points.length >= 2 ? formatDistance(polylineLength(state.points)) : "pick two points"],
        ["Polyline", state.points.length >= 2 ? formatDistance(polylineLength(state.points)) : "not enough points"]
      ])
    );
  };
  render();
  return {
    state,
    render,
    onChange(callback: (state: MeasurementState) => void): void {
      callbacks.push(callback);
    }
  };
}

function labeled(label: string, control: HTMLElement): HTMLElement {
  const wrapper = document.createElement("label");
  wrapper.className = "field";
  const span = document.createElement("span");
  span.textContent = label;
  wrapper.append(span, control);
  return wrapper;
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
