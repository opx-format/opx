import type { ColorMapName, LodMode, RenderMode } from "../core/opxTypes";
import type { PointRenderMode } from "../render/webgpuRenderer";

type StreamingPreset = "overview" | "detail" | "full-visible" | "custom";

export interface RenderSettings {
  renderMode: RenderMode;
  pointRenderMode: PointRenderMode;
  pointSize: number;
  darkBackground: boolean;
  showBoundingBoxes: boolean;
  streamingPreset: StreamingPreset;
  maxLoadedPoints: number;
  maxResidentTiles: number;
  maxOverviewPayloadBytes: number;
  lodMode: LodMode;
  customAttribute: string;
  colorMap: ColorMapName;
}

export interface RenderSettingsPanel {
  settings: RenderSettings;
  onChange(callback: (settings: RenderSettings) => void): void;
  setAttributeNames(names: string[]): void;
  setPointRenderer(mode: PointRenderMode, pointSize: number): void;
}

export function createRenderSettingsPanel(panel: HTMLElement): RenderSettingsPanel {
  const heading = panel.querySelector("h2");
  panel.innerHTML = "";
  if (heading) panel.append(heading);
  const settings: RenderSettings = {
    renderMode: "height",
    pointRenderMode: "quality",
    pointSize: 3,
    darkBackground: true,
    showBoundingBoxes: false,
    streamingPreset: "overview",
    maxLoadedPoints: 500_000,
    maxResidentTiles: 64,
    maxOverviewPayloadBytes: 128 * 1024 * 1024,
    lodMode: "auto",
    customAttribute: "",
    colorMap: "height"
  };
  const callbacks: Array<(settings: RenderSettings) => void> = [];

  const renderMode = document.createElement("select");
  renderMode.className = "control";
  renderMode.dataset.testid = "render-mode";
  const options: Array<[RenderMode, string]> = [
    ["rgb", "RGB"],
    ["intensity", "Intensity"],
    ["classification", "Classification"],
    ["height", "Height"],
    ["attribute", "Attribute"]
  ];
  for (const [value, label] of options) {
    const option = document.createElement("option");
    option.value = value;
    option.textContent = label;
    renderMode.append(option);
  }
  renderMode.value = settings.renderMode;

  const pointRenderMode = document.createElement("select");
  pointRenderMode.className = "control";
  pointRenderMode.dataset.testid = "point-render-mode";
  for (const [value, label] of [
    ["auto", "Auto"],
    ["fast", "Fast 1px"],
    ["quality", "Large points"]
  ] satisfies Array<[PointRenderMode, string]>) {
    const option = document.createElement("option");
    option.value = value;
    option.textContent = label;
    pointRenderMode.append(option);
  }
  pointRenderMode.value = settings.pointRenderMode;

  const pointSize = document.createElement("input");
  pointSize.type = "range";
  pointSize.min = "1";
  pointSize.max = "12";
  pointSize.value = settings.pointSize.toString();
  pointSize.className = "control";
  pointSize.dataset.testid = "point-size";

  const background = document.createElement("input");
  background.type = "checkbox";
  background.checked = settings.darkBackground;
  background.dataset.testid = "dark-background";

  const boxes = document.createElement("input");
  boxes.type = "checkbox";
  boxes.checked = settings.showBoundingBoxes;
  boxes.dataset.testid = "show-bounding-boxes";

  const streamingPreset = document.createElement("select");
  streamingPreset.className = "control";
  streamingPreset.dataset.testid = "streaming-preset";
  for (const [value, label] of [
    ["overview", "Overview"],
    ["detail", "Detail"],
    ["full-visible", "Full visible"],
    ["custom", "Custom"]
  ] satisfies Array<[StreamingPreset, string]>) {
    streamingPreset.append(new Option(label, value));
  }
  streamingPreset.value = settings.streamingPreset;

  const cacheBudget = document.createElement("input");
  cacheBudget.type = "number";
  cacheBudget.min = "100000";
  cacheBudget.max = "200000000";
  cacheBudget.step = "100000";
  cacheBudget.value = settings.maxLoadedPoints.toString();
  cacheBudget.className = "control";
  cacheBudget.dataset.testid = "cache-budget";

  const residentTiles = document.createElement("input");
  residentTiles.type = "number";
  residentTiles.min = "1";
  residentTiles.max = "100000";
  residentTiles.step = "1";
  residentTiles.value = settings.maxResidentTiles.toString();
  residentTiles.className = "control";
  residentTiles.dataset.testid = "resident-tile-budget";

  const overviewPayloadBudget = document.createElement("input");
  overviewPayloadBudget.type = "number";
  overviewPayloadBudget.min = "16";
  overviewPayloadBudget.max = "4096";
  overviewPayloadBudget.step = "16";
  overviewPayloadBudget.value = Math.round(settings.maxOverviewPayloadBytes / (1024 * 1024)).toString();
  overviewPayloadBudget.className = "control";
  overviewPayloadBudget.dataset.testid = "overview-payload-budget";

  const lodMode = document.createElement("select");
  lodMode.className = "control";
  lodMode.dataset.testid = "lod-mode";
  for (const [value, label] of [["auto", "Auto"], ["full", "Full"], ["coarse", "Coarse"]] satisfies Array<[LodMode, string]>) {
    const option = document.createElement("option");
    option.value = value;
    option.textContent = label;
    lodMode.append(option);
  }

  const attributeSelect = document.createElement("select");
  attributeSelect.className = "control";
  attributeSelect.dataset.testid = "custom-attribute";
  attributeSelect.append(new Option("None", ""));

  const colorMap = document.createElement("select");
  colorMap.className = "control";
  colorMap.dataset.testid = "color-map";
  colorMap.append(new Option("Height ramp", "height"), new Option("Grayscale", "grayscale"));

  panel.append(
    labeled("Render mode", renderMode),
    labeled("Attribute", attributeSelect),
    labeled("Color map", colorMap),
    labeled("LOD mode", lodMode),
    labeled("Point renderer", pointRenderMode),
    labeled("Point size", pointSize),
    labeled("Streaming preset", streamingPreset),
    labeled("Cache budget", cacheBudget),
    labeled("Resident tiles", residentTiles),
    labeled("Overview I/O MB", overviewPayloadBudget),
    labeled("Dark background", background),
    labeled("Show bounding boxes", boxes)
  );

  const notify = () => callbacks.forEach((callback) => callback({ ...settings }));
  const syncControls = () => {
    pointRenderMode.value = settings.pointRenderMode;
    pointSize.value = settings.pointSize.toString();
    streamingPreset.value = settings.streamingPreset;
    cacheBudget.value = settings.maxLoadedPoints.toString();
    residentTiles.value = settings.maxResidentTiles.toString();
    overviewPayloadBudget.value = Math.round(settings.maxOverviewPayloadBytes / (1024 * 1024)).toString();
    lodMode.value = settings.lodMode;
  };
  const markCustom = () => {
    settings.streamingPreset = "custom";
    streamingPreset.value = "custom";
  };
  const applyStreamingPreset = (preset: StreamingPreset) => {
    settings.streamingPreset = preset;
    if (preset === "overview") {
      settings.lodMode = "auto";
      settings.maxLoadedPoints = 500_000;
      settings.maxResidentTiles = 64;
      settings.maxOverviewPayloadBytes = 128 * 1024 * 1024;
      settings.pointRenderMode = "quality";
      settings.pointSize = 3;
    } else if (preset === "detail") {
      settings.lodMode = "full";
      settings.maxLoadedPoints = 10_000_000;
      settings.maxResidentTiles = 256;
      settings.maxOverviewPayloadBytes = 512 * 1024 * 1024;
      settings.pointRenderMode = "quality";
      settings.pointSize = 2;
    } else if (preset === "full-visible") {
      settings.lodMode = "full";
      settings.maxLoadedPoints = 100_000_000;
      settings.maxResidentTiles = 100_000;
      settings.maxOverviewPayloadBytes = 4 * 1024 * 1024 * 1024;
      settings.pointRenderMode = "fast";
      settings.pointSize = 1;
    }
    syncControls();
  };
  renderMode.addEventListener("change", () => {
    settings.renderMode = renderMode.value as RenderMode;
    notify();
  });
  pointSize.addEventListener("input", () => {
    settings.pointSize = Number(pointSize.value);
    markCustom();
    notify();
  });
  pointRenderMode.addEventListener("change", () => {
    settings.pointRenderMode = pointRenderMode.value as PointRenderMode;
    markCustom();
    notify();
  });
  background.addEventListener("change", () => {
    settings.darkBackground = background.checked;
    notify();
  });
  boxes.addEventListener("change", () => {
    settings.showBoundingBoxes = boxes.checked;
    notify();
  });
  streamingPreset.addEventListener("change", () => {
    applyStreamingPreset(streamingPreset.value as StreamingPreset);
    notify();
  });
  cacheBudget.addEventListener("change", () => {
    settings.maxLoadedPoints = Number(cacheBudget.value);
    markCustom();
    notify();
  });
  residentTiles.addEventListener("change", () => {
    settings.maxResidentTiles = Number(residentTiles.value);
    markCustom();
    notify();
  });
  overviewPayloadBudget.addEventListener("change", () => {
    settings.maxOverviewPayloadBytes = Math.max(1, Number(overviewPayloadBudget.value)) * 1024 * 1024;
    markCustom();
    notify();
  });
  lodMode.addEventListener("change", () => {
    settings.lodMode = lodMode.value as LodMode;
    markCustom();
    notify();
  });
  attributeSelect.addEventListener("change", () => {
    settings.customAttribute = attributeSelect.value;
    if (settings.customAttribute && settings.renderMode !== "attribute") {
      settings.renderMode = "attribute";
      renderMode.value = "attribute";
    }
    notify();
  });
  colorMap.addEventListener("change", () => {
    settings.colorMap = colorMap.value as ColorMapName;
    notify();
  });

  return {
    settings,
    onChange(callback: (settings: RenderSettings) => void): void {
      callbacks.push(callback);
    },
    setPointRenderer(mode: PointRenderMode, size: number): void {
      settings.pointRenderMode = mode;
      settings.pointSize = Math.max(1, size);
      settings.streamingPreset = "custom";
      syncControls();
    },
    setAttributeNames(names: string[]): void {
      const selected = attributeSelect.value;
      attributeSelect.innerHTML = "";
      attributeSelect.append(new Option("None", ""));
      for (const name of names) {
        attributeSelect.append(new Option(name, name));
      }
      attributeSelect.value = names.includes(selected) ? selected : "";
      settings.customAttribute = attributeSelect.value;
    }
  };
}

function labeled(label: string, control: HTMLElement): HTMLElement {
  const wrapper = document.createElement("label");
  wrapper.className = "field";
  const text = document.createElement("span");
  text.textContent = label;
  wrapper.append(text, control);
  return wrapper;
}
