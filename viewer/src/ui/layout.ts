export interface ViewerLayout {
  root: HTMLElement;
  viewport: HTMLElement;
  canvas: HTMLCanvasElement;
  fileInput: HTMLInputElement;
  status: HTMLElement;
  datasetInfo: HTMLElement;
  layerPanel: HTMLElement;
  settingsPanel: HTMLElement;
  navigationPanel: HTMLElement;
  attributePanel: HTMLElement;
  inspectorPanel: HTMLElement;
  measurementPanel: HTMLElement;
  clippingPanel: HTMLElement;
  performancePanel: HTMLElement;
  debugPanel: HTMLElement;
}

export function createLayout(container: HTMLElement): ViewerLayout {
  container.innerHTML = "";
  const root = document.createElement("div");
  root.className = "viewer-shell";
  root.dataset.testid = "viewer-shell";
  const sidebar = document.createElement("aside");
  sidebar.className = "viewer-sidebar";
  const title = document.createElement("header");
  title.className = "viewer-title";
  title.innerHTML = "<h1>OPX Interactive Viewer</h1><p>Open, inspect, measure, and debug converted OPX datasets.</p>";

  const fileSection = document.createElement("section");
  fileSection.className = "panel";
  fileSection.innerHTML = "<h2>File</h2>";
  const fileInput = document.createElement("input");
  fileInput.type = "file";
  fileInput.accept = ".opx,application/octet-stream";
  fileInput.className = "file-input";
  fileInput.dataset.testid = "file-input";
  const status = document.createElement("p");
  status.className = "status";
  status.dataset.testid = "status";
  status.textContent = "No file loaded.";
  fileSection.append(fileInput, status);

  const datasetInfo = panel("Dataset");
  const layerPanel = panel("Layers");
  const settingsPanel = panel("Render");
  const navigationPanel = panel("Navigation");
  const attributePanel = panel("Attributes");
  const inspectorPanel = panel("Point Inspector");
  const measurementPanel = panel("Measurements");
  const clippingPanel = panel("Clipping");
  const performancePanel = panel("Performance");
  const debugPanel = panel("Debug");
  datasetInfo.dataset.testid = "dataset-info";
  layerPanel.dataset.testid = "layer-panel";
  settingsPanel.dataset.testid = "settings-panel";
  navigationPanel.dataset.testid = "navigation-panel";
  attributePanel.dataset.testid = "attribute-panel";
  inspectorPanel.dataset.testid = "inspector-panel";
  measurementPanel.dataset.testid = "measurement-panel";
  clippingPanel.dataset.testid = "clipping-panel";
  performancePanel.dataset.testid = "performance-panel";
  debugPanel.dataset.testid = "debug-panel";
  sidebar.append(
    title,
    fileSection,
    datasetInfo,
    layerPanel,
    settingsPanel,
    navigationPanel,
    attributePanel,
    inspectorPanel,
    measurementPanel,
    clippingPanel,
    performancePanel,
    debugPanel
  );

  const viewport = document.createElement("main");
  viewport.className = "viewer-viewport";
  viewport.dataset.testid = "viewer-viewport";
  const canvas = document.createElement("canvas");
  canvas.className = "viewer-canvas";
  canvas.dataset.testid = "viewer-canvas";
  canvas.tabIndex = 0;
  viewport.append(canvas);
  root.append(sidebar, viewport);
  container.append(root);
  return {
    root,
    viewport,
    canvas,
    fileInput,
    status,
    datasetInfo,
    layerPanel,
    settingsPanel,
    navigationPanel,
    attributePanel,
    inspectorPanel,
    measurementPanel,
    clippingPanel,
    performancePanel,
    debugPanel
  };
}

function panel(title: string): HTMLElement {
  const section = document.createElement("section");
  section.className = "panel";
  const heading = document.createElement("h2");
  heading.textContent = title;
  section.append(heading);
  return section;
}
