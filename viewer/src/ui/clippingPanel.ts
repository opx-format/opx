import { defaultClippingState, type ClippingState } from "../interaction/clipping";
import type { Vec3 } from "../utils/math";

export interface ClippingPanel {
  state: ClippingState;
  reset(bounds: { min: Vec3; max: Vec3 }): void;
  setEnabled(enabled: boolean): void;
  onChange(callback: (state: ClippingState) => void): void;
}

export function createClippingPanel(panel: HTMLElement): ClippingPanel {
  const heading = panel.querySelector("h2");
  let state = defaultClippingState();
  const callbacks: Array<(state: ClippingState) => void> = [];
  const notify = () => callbacks.forEach((callback) => callback(clone(state)));

  const render = (): void => {
    panel.innerHTML = "";
    if (heading) panel.append(heading);
    const enabled = checkbox("Enable", state.enabled, "clipping-toggle");
    const invert = checkbox("Invert", state.invert, "clipping-invert");
    enabled.input.addEventListener("change", () => {
      state.enabled = enabled.input.checked;
      notify();
    });
    invert.input.addEventListener("change", () => {
      state.invert = invert.input.checked;
      notify();
    });
    panel.append(enabled.wrapper, invert.wrapper);
    for (const axis of [0, 1, 2] as const) {
      const min = numberInput(state.min[axis], `clip-min-${axis}`);
      const max = numberInput(state.max[axis], `clip-max-${axis}`);
      min.addEventListener("change", () => {
        state.min[axis] = Number(min.value);
        notify();
      });
      max.addEventListener("change", () => {
        state.max[axis] = Number(max.value);
        notify();
      });
      panel.append(labeled(`${"XYZ"[axis]} min`, min), labeled(`${"XYZ"[axis]} max`, max));
    }
  };

  render();
  return {
    get state() {
      return state;
    },
    reset(bounds: { min: Vec3; max: Vec3 }): void {
      state = defaultClippingState(bounds);
      render();
      notify();
    },
    setEnabled(enabled: boolean): void {
      state.enabled = enabled;
      render();
      notify();
    },
    onChange(callback: (state: ClippingState) => void): void {
      callbacks.push(callback);
    }
  };
}

function clone(state: ClippingState): ClippingState {
  return { enabled: state.enabled, invert: state.invert, min: [...state.min], max: [...state.max] };
}

function checkbox(label: string, checked: boolean, testid: string): { wrapper: HTMLElement; input: HTMLInputElement } {
  const input = document.createElement("input");
  input.type = "checkbox";
  input.checked = checked;
  input.dataset.testid = testid;
  return { wrapper: labeled(label, input), input };
}

function numberInput(value: number, testid: string): HTMLInputElement {
  const input = document.createElement("input");
  input.type = "number";
  input.step = "1";
  input.value = Number.isFinite(value) ? value.toFixed(3) : "0";
  input.className = "control";
  input.dataset.testid = testid;
  return input;
}

function labeled(label: string, control: HTMLElement): HTMLElement {
  const wrapper = document.createElement("label");
  wrapper.className = "field";
  const span = document.createElement("span");
  span.textContent = label;
  wrapper.append(span, control);
  return wrapper;
}
