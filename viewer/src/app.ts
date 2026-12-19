import { isDocSys } from "./core/docsys";
import { openOpxDataset, openOpxDatasetFromRange } from "./core/opxDataset";
import { OpxParseError } from "./core/opxBinaryReader";
import { createLayerModel, filterTilesByLayers, type ViewerLayer } from "./core/layerModel";
import {
  buildPointCloud,
  loadPointTiles,
  makePointCloudCacheStats,
  recolorPointCloud,
  type TileLoadOptions
} from "./core/opxTileLoader";
import { OpxDesktopRangeReader } from "./core/opxRangeReader";
import type { DecodedPointTile, LoadedPointCloud, OpxDataset } from "./core/opxTypes";
import { TileLruCache } from "./core/tileScheduler";
import { Camera } from "./interaction/camera";
import { FlyControls } from "./interaction/flyControls";
import { OrbitControls } from "./interaction/orbitControls";
import { pickPointCpu } from "./interaction/picking";
import type { DebugBox } from "./render/debugLines";
import { WebGpuRenderer } from "./render/webgpuRenderer";
import { renderAttributePanel } from "./ui/attributePanel";
import { createClippingPanel, type ClippingPanel } from "./ui/clippingPanel";
import { renderDatasetInfoPanel } from "./ui/datasetInfoPanel";
import { renderDebugPanel } from "./ui/debugPanel";
import { createInspectorPanel, type InspectorPanel } from "./ui/inspectorPanel";
import { renderLayerPanel } from "./ui/layerPanel";
import { createLayout, type ViewerLayout } from "./ui/layout";
import { createMeasurementPanel, type MeasurementPanel } from "./ui/measurementPanel";
import { createNavigationPanel, type NavigationPanel } from "./ui/navigationPanel";
import { performanceStatsFromRenderer, renderPerformancePanel } from "./ui/performancePanel";
import { createRenderSettingsPanel, type RenderSettingsPanel } from "./ui/renderSettingsPanel";

const GPU_POSITION_BYTES_PER_POINT = 12;

export class OpxViewerApp {
  private readonly layout: ViewerLayout;
  private readonly camera = new Camera();
  private readonly renderer: WebGpuRenderer;
  private readonly settingsPanel: RenderSettingsPanel;
  private readonly navigationPanel: NavigationPanel;
  private readonly inspectorPanel: InspectorPanel;
  private readonly measurementPanel: MeasurementPanel;
  private readonly clippingPanel: ClippingPanel;
  private readonly flyControls: FlyControls;
  private dataset?: OpxDataset;
  private residentTiles: DecodedPointTile[] = [];
  private readonly decodedTileCache = new TileLruCache<DecodedPointTile>(64, 500_000);
  private layers: ViewerLayer[] = [];
  private pointCloud?: LoadedPointCloud;
  private desktopFileId?: string;
  private lastPresentedFrameTimestamp = 0;
  private smoothedPresentedFrameMs = 16.7;
  private lastPanelUpdate = 0;
  private needsRender = true;
  private renderErrorLatched = false;
  private projectController?: AbortController;
  private tileLoadGeneration = 0;
  private tileLoadAbortController?: AbortController;
  private cameraTileRefreshTimer: number | undefined;
  private cameraQualityTimer: number | undefined;

  constructor(container: HTMLElement) {
    this.layout = createLayout(container);
    this.renderer = new WebGpuRenderer(this.layout.canvas);
    this.settingsPanel = createRenderSettingsPanel(this.layout.settingsPanel);
    this.navigationPanel = createNavigationPanel(this.layout.navigationPanel);
    this.inspectorPanel = createInspectorPanel(this.layout.inspectorPanel);
    this.measurementPanel = createMeasurementPanel(this.layout.measurementPanel);
    this.clippingPanel = createClippingPanel(this.layout.clippingPanel);
    this.flyControls = new FlyControls(this.camera);
    new OrbitControls(this.layout.canvas, this.camera, () => this.onCameraChanged());
    this.attachEvents();
  }

  async start(): Promise<void> {
    renderDatasetInfoPanel(this.layout.datasetInfo);
    renderLayerPanel(this.layout.layerPanel);
    renderAttributePanel(this.layout.attributePanel);
    renderPerformancePanel(this.layout.performancePanel);
    renderDebugPanel(this.layout.debugPanel);
    try {
      await this.renderer.initialize();
      if (!this.projectController) this.setStatus(`${this.renderer.rendererModeDescription()} ready. Open an OPX file to begin.`);
      this.animate();
    } catch (error) {
      this.requestRender();
      this.setStatus(formatError(error));
    }
  }

  private attachEvents(): void {
    this.layout.fileInput.addEventListener("change", () => {
      const file = this.layout.fileInput.files?.[0];
      if (file) {
        void this.loadFile(file);
      }
    });

    this.settingsPanel.onChange((settings) => {
      this.renderer.setPointSize(settings.pointSize);
      this.renderer.setPointRenderMode(settings.pointRenderMode);
      this.renderer.setDarkBackground(settings.darkBackground);
      this.renderer.setShowBoundingBoxes(settings.showBoundingBoxes);
      const cacheChanged =
        this.pointCloud?.cacheStats &&
        (this.pointCloud.cacheStats.maxLoadedPoints !== settings.maxLoadedPoints ||
          this.pointCloud.cacheStats.maxResidentTiles !== settings.maxResidentTiles ||
          this.pointCloud.cacheStats.overviewPayloadBudgetBytes !== settings.maxOverviewPayloadBytes ||
          this.pointCloud.cacheStats.lodMode !== settings.lodMode);
      if (cacheChanged && this.dataset) {
        void this.loadDatasetTiles(this.dataset, "Updating tile cache...", false);
        return;
      }
      if (this.pointCloud) {
        recolorPointCloud(this.pointCloud, settings.renderMode, this.tileOptions());
        this.renderer.updateColors(this.pointCloud);
      }
      this.requestRender();
    });

    this.clippingPanel.onChange((clipping) => {
      this.renderer.setClipping(clipping);
      this.requestRender();
    });
    this.navigationPanel.on("fit", () => this.fitToDataset());
    this.navigationPanel.on("reset", () => this.resetView());
    this.navigationPanel.on("top", () => {
      this.camera.viewTop(this.viewBounds());
      this.onCameraChanged();
    });
    this.navigationPanel.on("front", () => {
      this.camera.viewFront(this.viewBounds());
      this.onCameraChanged();
    });
    this.navigationPanel.on("side", () => {
      this.camera.viewSide(this.viewBounds());
      this.onCameraChanged();
    });
    this.navigationPanel.on("screenshot", () => this.exportScreenshot());

    this.layout.canvas.addEventListener("click", (event) => this.pick(event));
    window.addEventListener("keydown", (event) => this.onKey(event));

    this.layout.viewport.addEventListener("dragenter", (event) => this.onDrag(event));
    this.layout.viewport.addEventListener("dragover", (event) => this.onDrag(event));
    this.layout.viewport.addEventListener("dragleave", () => this.layout.viewport.classList.remove("drag-active"));
    this.layout.viewport.addEventListener("drop", (event) => {
      event.preventDefault();
      this.layout.viewport.classList.remove("drag-active");
      const file = Array.from(event.dataTransfer?.files ?? []).find((candidate) => candidate.name.toLowerCase().endsWith(".opx"));
      if (file) {
        void this.loadFile(file);
      } else {
        this.setStatus("Drop an .opx file to load it in the viewer.");
      }
    });

    window.opxDesktop?.onOpenFile((file) => {
      void this.loadDesktopFile(file);
    });
    window.addEventListener("resize", () => this.requestRender());
    window.addEventListener("focus", () => this.requestRender());
    document.addEventListener("visibilitychange", () => {
      if (!document.hidden) this.requestRender();
    });
  }

  private beginOpen(): AbortController {
    this.projectController?.abort();
    this.projectController = new AbortController();
    ++this.tileLoadGeneration;
    this.resetDecodedTileCache();
    this.dataset = undefined;
    this.residentTiles = [];
    this.layers = [];
    this.pointCloud = undefined;
    this.renderer.clearPointCloud();
    return this.projectController;
  }

  private async displayDataset(dataset: OpxDataset, signal: AbortSignal): Promise<void> {
    signal.throwIfAborted();
    if (isDocSys(dataset)) {
      const { showProject } = await import("./ui/docsysView");
      signal.throwIfAborted();
      await showProject(this.layout, dataset, signal, message => {
        if (!signal.aborted) this.setStatus(message);
      });
      return;
    }
    this.dataset = dataset;
    await this.loadDatasetTiles(dataset, `Loading ${dataset.fileName} tiles...`, true);
  }

  private async loadFile(file: File): Promise<void> {
    const controller = this.beginOpen();
    await this.closeDesktopFile();
    if (controller.signal.aborted) return;
    this.setStatus(`Loading ${file.name}...`);
    try {
      const dataset = await openOpxDataset(file);
      await this.displayDataset(dataset, controller.signal);
    } catch (error) {
      if (controller.signal.aborted) return;
      controller.abort();
      this.dataset = undefined;
      this.residentTiles = [];
      this.layers = [];
      this.pointCloud = undefined;
      this.renderer.clearPointCloud();
      renderDatasetInfoPanel(this.layout.datasetInfo);
      renderLayerPanel(this.layout.layerPanel);
      renderAttributePanel(this.layout.attributePanel);
      this.inspectorPanel.render();
      renderPerformancePanel(this.layout.performancePanel);
      renderDebugPanel(this.layout.debugPanel);
      this.setStatus(formatError(error));
    }
  }

  private async loadDesktopFile(file: OpxDesktopFileDescriptor): Promise<void> {
    const controller = this.beginOpen();
    await this.closeDesktopFile(file.id);
    if (controller.signal.aborted) return;
    this.desktopFileId = file.id;
    this.setStatus(`Loading ${file.name}...`);
    try {
      const dataset = await openOpxDatasetFromRange(file.name, new OpxDesktopRangeReader(file.id, file.size));
      await this.displayDataset(dataset, controller.signal);
    } catch (error) {
      if (controller.signal.aborted) return;
      controller.abort();
      if (this.desktopFileId === file.id) {
        this.desktopFileId = undefined;
      }
      await window.opxDesktop?.closeFile(file.id);
      this.dataset = undefined;
      this.residentTiles = [];
      this.layers = [];
      this.pointCloud = undefined;
      this.renderer.clearPointCloud();
      renderDatasetInfoPanel(this.layout.datasetInfo);
      renderLayerPanel(this.layout.layerPanel);
      renderAttributePanel(this.layout.attributePanel);
      this.inspectorPanel.render();
      renderPerformancePanel(this.layout.performancePanel);
      renderDebugPanel(this.layout.debugPanel);
      this.requestRender();
      this.setStatus(formatError(error));
    }
  }

  private async closeDesktopFile(exceptFileId?: string): Promise<void> {
    if (!this.desktopFileId || this.desktopFileId === exceptFileId) {
      return;
    }
    const fileId = this.desktopFileId;
    this.desktopFileId = undefined;
    await window.opxDesktop?.closeFile(fileId);
  }

  private async loadDatasetTiles(dataset: OpxDataset, statusMessage: string, frameOnComplete = false): Promise<void> {
    this.tileLoadAbortController?.abort();
    const abortController = new AbortController();
    this.tileLoadAbortController = abortController;
    const generation = ++this.tileLoadGeneration;
    this.setStatus(statusMessage);
    if (!this.pointCloud && dataset.spatialIndex) {
      this.camera.frameBounds(normalizedDatasetBounds(dataset));
    }
    let showedPartialPreview = false;
    const tileOptions = this.tileOptions((progress) => {
      this.setStatus(formatTileLoadProgress(statusMessage, progress));
      this.requestRender();
    });
    tileOptions.signal = abortController.signal;
    tileOptions.onPartialTiles = (partialTiles, progress) => {
      if (generation !== this.tileLoadGeneration) return;
      this.residentTiles = partialTiles;
      this.layers = createLayerModel(partialTiles, this.layers);
      this.rebuildPointCloud(!showedPartialPreview && !this.pointCloud);
      showedPartialPreview = true;
      this.setStatus(formatTileLoadProgress(statusMessage, progress) + " Showing partial preview.");
    };
    const tiles = await loadPointTiles(dataset, tileOptions);
    if (generation !== this.tileLoadGeneration) return;
    this.tileLoadAbortController = undefined;
    const unchangedSelection = this.pointCloud !== undefined && sameDecodedTileSelection(this.residentTiles, tiles);
    this.residentTiles = tiles;
    this.layers = createLayerModel(tiles, this.layers);
    if (unchangedSelection && this.pointCloud) {
      this.pointCloud.cacheStats = makePointCloudCacheStats(dataset, tiles, tileOptions);
      renderDatasetInfoPanel(this.layout.datasetInfo, dataset, this.pointCloud);
      renderDebugPanel(this.layout.debugPanel, dataset, this.pointCloud);
      this.updatePerformancePanel(performance.now(), true);
      this.setStatus(formatLoadedPointCloudStatus(this.pointCloud, dataset));
      return;
    }
    this.rebuildPointCloud(frameOnComplete || !this.pointCloud);
  }

  private rebuildPointCloud(frame: boolean): void {
    if (!this.dataset) return;
    const visibleTiles = filterTilesByLayers(this.residentTiles, this.layers);
    if (visibleTiles.length === 0) {
      this.pointCloud = undefined;
      this.renderer.clearPointCloud();
      renderLayerPanel(this.layout.layerPanel, this.dataset, undefined, this.layers, (layerId, visible) => this.toggleLayer(layerId, visible));
      renderAttributePanel(this.layout.attributePanel);
      this.requestRender();
      this.setStatus("No visible layers are enabled.");
      return;
    }
    const visiblePointCount = visibleTiles.reduce((sum, tile) => sum + tile.header.pointCount, 0);
    const uploadLimitMessage = this.gpuUploadLimitMessage(visiblePointCount);
    if (uploadLimitMessage) {
      this.setStatus(uploadLimitMessage);
      this.requestRender();
      return;
    }
    const tileOptions = this.tileOptions();
    const pointCloud = buildPointCloud(this.dataset, visibleTiles, this.settingsPanel.settings.renderMode, tileOptions);
    this.pointCloud = pointCloud;
    this.settingsPanel.setAttributeNames(pointCloud.attributeNames);
    if (frame) {
      const bounds = datasetBoundsForRender(this.dataset, pointCloud);
      this.camera.frameBounds(bounds);
      this.clippingPanel.reset(bounds);
    }
    this.renderer.setPointSize(this.settingsPanel.settings.pointSize);
    this.renderer.setPointRenderMode(this.settingsPanel.settings.pointRenderMode);
    this.renderer.setDarkBackground(this.settingsPanel.settings.darkBackground);
    this.renderer.setShowBoundingBoxes(this.settingsPanel.settings.showBoundingBoxes);
    this.renderer.setClipping(this.clippingPanel.state);
    this.renderer.setPointCloud(pointCloud);
    this.renderer.setDebugBoxes(makeDebugBoxes(pointCloud, this.dataset));
    renderDatasetInfoPanel(this.layout.datasetInfo, this.dataset, pointCloud);
    renderLayerPanel(this.layout.layerPanel, this.dataset, pointCloud, this.layers, (layerId, visible) => this.toggleLayer(layerId, visible));
    renderAttributePanel(this.layout.attributePanel, pointCloud);
    renderDebugPanel(this.layout.debugPanel, this.dataset, pointCloud);
    this.updatePerformancePanel(performance.now(), true);
    this.requestRender();
    this.setStatus(formatLoadedPointCloudStatus(pointCloud, this.dataset));
  }

  private gpuUploadLimitMessage(pointCount: number): string | undefined {
    if (this.renderer.isSoftwareMode()) return undefined;
    const maxStorageBufferBindingSize = this.renderer.stats().maxStorageBufferBindingSize;
    if (!maxStorageBufferBindingSize) return undefined;
    const requiredPerBufferBytes = pointCount * GPU_POSITION_BYTES_PER_POINT;
    if (requiredPerBufferBytes <= maxStorageBufferBindingSize) return undefined;
    const recommendedPointBudget = Math.max(1, Math.floor(maxStorageBufferBindingSize / GPU_POSITION_BYTES_PER_POINT));
    return (
      `Selected ${pointCount.toLocaleString()} point(s), but this GPU can upload about ` +
      `${recommendedPointBudget.toLocaleString()} point(s) per WebGPU storage buffer ` +
      `(${formatBytes(maxStorageBufferBindingSize)} limit). Use Overview, lower Point budget / Resident tiles, ` +
      "or keep LOD mode Auto before switching to more detail."
    );
  }

  private animate(timestamp = performance.now()): void {
    if (this.flyControls.update()) {
      this.onCameraChanged();
    }
    const shouldRender = this.needsRender && !this.renderErrorLatched;
    if (shouldRender) {
      try {
        this.renderer.render(this.camera);
        if (this.lastPresentedFrameTimestamp > 0) {
          const frameMs = timestamp - this.lastPresentedFrameTimestamp;
          this.smoothedPresentedFrameMs = this.smoothedPresentedFrameMs * 0.85 + frameMs * 0.15;
        }
        this.lastPresentedFrameTimestamp = timestamp;
        this.needsRender = false;
        this.renderErrorLatched = false;
      } catch (error) {
        const recovered = this.tryRecoverRenderError(error);
        if (!recovered) {
          this.needsRender = false;
          this.renderErrorLatched = true;
          this.setStatus(`Renderer error: ${formatError(error)}. Try reducing Point budget / Resident tiles or use Point renderer: Large points.`);
        }
      }
    }
    this.updatePerformancePanel(timestamp);
    window.requestAnimationFrame((nextTimestamp) => this.animate(nextTimestamp));
  }

  private requestRender(): void {
    this.needsRender = true;
    this.renderErrorLatched = false;
  }

  private tryRecoverRenderError(error: unknown): boolean {
    if (!this.pointCloud) return false;
    if (this.renderer.stats().pointDrawMode !== "fast" && this.settingsPanel.settings.pointRenderMode !== "fast") {
      return false;
    }
    const fallbackSize = Math.max(2, this.settingsPanel.settings.pointSize);
    this.settingsPanel.setPointRenderer("quality", fallbackSize);
    this.renderer.setPointRenderMode("quality");
    this.renderer.setPointSize(fallbackSize);
    this.needsRender = true;
    this.renderErrorLatched = false;
    this.setStatus(`Fast WebGPU point renderer failed (${formatError(error)}). Switched to Large points for this GPU.`);
    return true;
  }

  private onCameraChanged(): void {
    this.renderer.setInteractionActive(true);
    this.requestRender();
    if (this.cameraQualityTimer !== undefined) {
      window.clearTimeout(this.cameraQualityTimer);
    }
    this.cameraQualityTimer = window.setTimeout(() => {
      this.cameraQualityTimer = undefined;
      this.renderer.setInteractionActive(false);
      this.requestRender();
    }, 140);
    this.scheduleCameraTileRefresh();
  }

  private scheduleCameraTileRefresh(): void {
    if (!this.dataset || !this.pointCloud) return;
    const stats = this.pointCloud.cacheStats;
    if (!stats?.coverageSampling && (stats?.queuedTiles ?? 0) === 0) return;
    if (this.cameraTileRefreshTimer !== undefined) {
      window.clearTimeout(this.cameraTileRefreshTimer);
    }
    this.cameraTileRefreshTimer = window.setTimeout(() => {
      this.cameraTileRefreshTimer = undefined;
      if (this.dataset) {
        void this.loadDatasetTiles(this.dataset, "Refreshing visible tiles...", false);
      }
    }, 250);
  }

  private setStatus(message: string): void {
    this.layout.status.textContent = message;
    this.layout.status.classList.toggle("error", message.toLowerCase().includes("error") || message.toLowerCase().includes("unsupported"));
  }

  private onDrag(event: DragEvent): void {
    event.preventDefault();
    this.layout.viewport.classList.add("drag-active");
  }

  private updatePerformancePanel(timestamp: number, force = false): void {
    if (!force && timestamp - this.lastPanelUpdate < 500) return;
    this.lastPanelUpdate = timestamp;
    const recentlyPresented = timestamp - this.lastPresentedFrameTimestamp < 1000;
    const frameTimeMs = recentlyPresented ? this.smoothedPresentedFrameMs : 0;
    const stats = performanceStatsFromRenderer(
      this.renderer.stats(),
      this.pointCloud,
      frameTimeMs > 0 ? 1000 / Math.max(frameTimeMs, 1) : 0,
      frameTimeMs
    );
    renderPerformancePanel(this.layout.performancePanel, this.pointCloud ? stats : undefined);
  }

  private tileOptions(onProgress?: TileLoadOptions["onProgress"]): TileLoadOptions {
    const settings = this.settingsPanel.settings;
    this.decodedTileCache.resize(
      settings.maxResidentTiles,
      settings.lodMode === "full" ? Number.POSITIVE_INFINITY : settings.maxLoadedPoints
    );
    return {
      maxLoadedPoints: settings.maxLoadedPoints,
      maxResidentTiles: settings.maxResidentTiles,
      maxOverviewPayloadBytes: settings.maxOverviewPayloadBytes,
      lodMode: settings.lodMode,
      customAttribute: settings.customAttribute,
      colorMap: settings.colorMap,
      camera: { eye: this.camera.eye(), target: this.camera.target },
      tileCache: this.decodedTileCache,
      onProgress
    };
  }

  private resetDecodedTileCache(): void {
    this.tileLoadAbortController?.abort();
    this.decodedTileCache.clear();
  }

  private toggleLayer(layerId: string, visible: boolean): void {
    this.layers = this.layers.map((layer) => (layer.id === layerId ? { ...layer, visible } : layer));
    this.rebuildPointCloud(false);
  }

  private pick(event: MouseEvent): void {
    if (!this.pointCloud) return;
    const picked = pickPointCpu(this.pointCloud, this.camera, this.layout.canvas, event.clientX, event.clientY);
    this.inspectorPanel.render(picked);
    if (picked && this.measurementPanel.state.enabled) {
      this.measurementPanel.state.points.push(picked.local);
      this.measurementPanel.render();
    }
  }

  private onKey(event: KeyboardEvent): void {
    if (event.target instanceof HTMLInputElement || event.target instanceof HTMLSelectElement) return;
    if (event.key.toLowerCase() === "f") this.fitToDataset();
    if (event.key.toLowerCase() === "r") this.resetView();
    if (event.key === "1") {
      this.camera.viewTop(this.pointCloud?.bounds);
      this.requestRender();
    }
    if (event.key === "2") {
      this.camera.viewFront(this.pointCloud?.bounds);
      this.requestRender();
    }
    if (event.key === "3") {
      this.camera.viewSide(this.pointCloud?.bounds);
      this.requestRender();
    }
    if (event.key.toLowerCase() === "m") {
      this.measurementPanel.state.enabled = !this.measurementPanel.state.enabled;
      this.measurementPanel.render();
    }
    if (event.key.toLowerCase() === "c") {
      this.clippingPanel.setEnabled(!this.clippingPanel.state.enabled);
    }
  }

  private fitToDataset(): void {
    const bounds = this.viewBounds();
    if (bounds) {
      this.camera.frameBounds(bounds);
      this.onCameraChanged();
    }
  }

  private resetView(): void {
    this.camera.reset(this.viewBounds());
    this.onCameraChanged();
  }

  private viewBounds(): { min: [number, number, number]; max: [number, number, number] } | undefined {
    if (!this.dataset && !this.pointCloud) return undefined;
    return datasetBoundsForRender(this.dataset, this.pointCloud);
  }

  private exportScreenshot(): void {
    const link = document.createElement("a");
    link.download = "opx-viewer.png";
    link.href = this.layout.canvas.toDataURL("image/png");
    link.click();
  }
}

function formatError(error: unknown): string {
  if (error instanceof OpxParseError || error instanceof Error) {
    return error.message;
  }
  return String(error);
}

function formatTileLoadProgress(statusMessage: string, progress: Parameters<NonNullable<TileLoadOptions["onProgress"]>>[0]): string {
  if (progress.totalTiles === 0) return statusMessage;
  const prefix = progress.coverageSampling ? "Building overview" : "Loading tiles";
  const pointText = progress.sampledPoints > 0 ? `, ${progress.sampledPoints.toLocaleString()} point(s)` : "";
  const samplingText = progress.coverageSampling
    ? `, ${progress.totalTiles.toLocaleString()} of ${progress.sourceTileCount.toLocaleString()} tile(s), sampling every ${progress.sampleStride.toLocaleString()} point(s) from ${progress.selectedSourcePointCount.toLocaleString()} selected / ${progress.sourcePointCount.toLocaleString()} source point(s), ${formatBytes(progress.selectedPayloadBytes)} payload`
    : "";
  return `${prefix}: ${progress.loadedTiles.toLocaleString()} / ${progress.totalTiles.toLocaleString()} tile(s)${pointText}${samplingText}.`;
}

function formatBytes(bytes: number): string {
  if (!Number.isFinite(bytes) || bytes <= 0) return "0 bytes";
  if (bytes < 1024) return `${bytes.toLocaleString()} bytes`;
  if (bytes < 1024 * 1024) return `${(bytes / 1024).toFixed(1)} KiB`;
  return `${(bytes / (1024 * 1024)).toFixed(1)} MiB`;
}

function formatLoadedPointCloudStatus(pointCloud: LoadedPointCloud, dataset: OpxDataset): string {
  const stats = pointCloud.cacheStats;
  if (stats?.coverageSampling) {
    return (
      `Loaded ${pointCloud.pointCount.toLocaleString()} overview point(s) sampled every ` +
      `${stats.sampleStride.toLocaleString()} point(s) from ${stats.selectedSourcePointCount.toLocaleString()} selected / ` +
      `${stats.sourcePointCount.toLocaleString()} source point(s) across ${pointCloud.tiles.length.toLocaleString()} of ` +
      `${stats.coverageSourceTiles.toLocaleString()} spatial tile(s), reading ${formatBytes(stats.selectedPayloadBytes)} of ` +
      `${formatBytes(stats.overviewPayloadBudgetBytes)} overview I/O budget.`
    );
  }
  const totalTiles = dataset.pointTileDescriptors.length;
  if (pointCloud.tiles.length < totalTiles || (stats?.queuedTiles ?? 0) > 0 || (stats?.evictedTiles ?? 0) > 0) {
    return (
      `Loaded ${pointCloud.pointCount.toLocaleString()} resident detail point(s) from ` +
      `${pointCloud.tiles.length.toLocaleString()} of ${totalTiles.toLocaleString()} tile(s). ` +
      "This is the current viewer cache, not a partial conversion."
    );
  }
  return `Loaded ${pointCloud.pointCount.toLocaleString()} resident points from all ${totalTiles.toLocaleString()} tile(s).`;
}

function normalizedDatasetBounds(dataset: OpxDataset): { min: [number, number, number]; max: [number, number, number] } {
  const root = dataset.spatialIndex?.rootBounds;
  if (!root) return { min: [0, 0, 0], max: [1, 1, 1] };
  return {
    min: [0, 0, 0],
    max: [Number(root.max.x - root.min.x), Number(root.max.y - root.min.y), Number(root.max.z - root.min.z)]
  };
}

function datasetBoundsForRender(dataset?: OpxDataset, pointCloud?: LoadedPointCloud): { min: [number, number, number]; max: [number, number, number] } {
  if (dataset?.spatialIndex) {
    return normalizedDatasetBounds(dataset);
  }
  if (pointCloud) {
    return { min: pointCloud.bounds.min, max: pointCloud.bounds.max };
  }
  return { min: [0, 0, 0], max: [1, 1, 1] };
}

function makeDebugBoxes(pointCloud: LoadedPointCloud, dataset?: OpxDataset): DebugBox[] {
  const datasetBounds = datasetBoundsForRender(dataset, pointCloud);
  const boxes: DebugBox[] = [
    {
      min: datasetBounds.min,
      max: datasetBounds.max,
      color: [0.45, 0.9, 1, 0.95]
    }
  ];
  for (const tile of pointCloud.tileBounds) {
    boxes.push({ min: tile.min, max: tile.max, color: [1, 0.76, 0.28, 0.65] });
  }
  return boxes;
}

function sameDecodedTileSelection(left: DecodedPointTile[], right: DecodedPointTile[]): boolean {
  return left.length === right.length && left.every((tile, index) => tile === right[index]);
}
