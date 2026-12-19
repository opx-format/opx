import type { LoadedPointCloud } from "../core/opxTypes";
import type { RendererStats } from "../render/webgpuRenderer";

export interface PerformanceStats {
  fps: number;
  frameTimeMs: number;
  loadedTiles: number;
  visibleTiles: number;
  queuedTiles: number;
  loadingTiles: number;
  residentTiles: number;
  coverageSampling: boolean;
  coverageTiles: number;
  coverageSourceTiles: number;
  sampleStride: number;
  sourcePointCount: number;
  selectedSourcePointCount: number;
  selectedPayloadBytes: number;
  overviewPayloadBudgetBytes: number;
  evictedTiles: number;
  cacheBudgetPoints: number;
  cacheBudgetTiles: number;
  renderedPoints: number;
  gpuBufferCount: number;
  gpuMemoryEstimateBytes: number;
  rendererMode: string;
  adapterInfo: string;
  pointDrawMode: string;
  canvasSize: string;
  framesPresented: number;
  lastRenderError?: string;
  maxStorageBufferBindingSize: number;
  decodedCacheHits: number;
  decodedCacheMisses: number;
  decodedCacheEvictions: number;
  decodedCacheTiles: number;
  decodedCachePoints: number;
  drawStride: number;
  interactionActive: boolean;
  renderPixelRatio: number;
}

export function performanceStatsFromRenderer(
  renderer: RendererStats,
  pointCloud?: LoadedPointCloud,
  fps = 0,
  frameTimeMs = 0
): PerformanceStats {
  return {
    fps,
    frameTimeMs,
    loadedTiles: pointCloud?.tiles.length ?? 0,
    visibleTiles: pointCloud?.cacheStats?.visibleTiles ?? pointCloud?.tiles.length ?? 0,
    queuedTiles: pointCloud?.cacheStats?.queuedTiles ?? 0,
    loadingTiles: pointCloud?.cacheStats?.loadingTiles ?? 0,
    residentTiles: pointCloud?.cacheStats?.residentTiles ?? pointCloud?.tiles.length ?? 0,
    coverageSampling: pointCloud?.cacheStats?.coverageSampling ?? false,
    coverageTiles: pointCloud?.cacheStats?.coverageTiles ?? 0,
    coverageSourceTiles: pointCloud?.cacheStats?.coverageSourceTiles ?? 0,
    sampleStride: pointCloud?.cacheStats?.sampleStride ?? 1,
    sourcePointCount: pointCloud?.cacheStats?.sourcePointCount ?? pointCloud?.pointCount ?? 0,
    selectedSourcePointCount: pointCloud?.cacheStats?.selectedSourcePointCount ?? pointCloud?.pointCount ?? 0,
    selectedPayloadBytes: pointCloud?.cacheStats?.selectedPayloadBytes ?? 0,
    overviewPayloadBudgetBytes: pointCloud?.cacheStats?.overviewPayloadBudgetBytes ?? 0,
    evictedTiles: pointCloud?.cacheStats?.evictedTiles ?? 0,
    cacheBudgetPoints: pointCloud?.cacheStats?.maxLoadedPoints ?? 0,
    cacheBudgetTiles: pointCloud?.cacheStats?.maxResidentTiles ?? 0,
    renderedPoints: renderer.drawnPointCount || renderer.pointCount || pointCloud?.pointCount || 0,
    gpuBufferCount: renderer.gpuBufferCount,
    gpuMemoryEstimateBytes: renderer.gpuMemoryEstimateBytes,
    rendererMode: renderer.rendererMode,
    adapterInfo: renderer.adapterInfo,
    pointDrawMode: renderer.pointDrawMode,
    canvasSize: `${renderer.canvasWidth.toLocaleString()} x ${renderer.canvasHeight.toLocaleString()}`,
    framesPresented: renderer.framesPresented,
    lastRenderError: renderer.lastRenderError,
    maxStorageBufferBindingSize: renderer.maxStorageBufferBindingSize,
    decodedCacheHits: pointCloud?.cacheStats?.decodedCacheHits ?? 0,
    decodedCacheMisses: pointCloud?.cacheStats?.decodedCacheMisses ?? 0,
    decodedCacheEvictions: pointCloud?.cacheStats?.decodedCacheEvictions ?? 0,
    decodedCacheTiles: pointCloud?.cacheStats?.decodedCacheTiles ?? 0,
    decodedCachePoints: pointCloud?.cacheStats?.decodedCachePoints ?? 0,
    drawStride: renderer.drawStride,
    interactionActive: renderer.interactionActive,
    renderPixelRatio: renderer.renderPixelRatio
  };
}

export function renderPerformancePanel(panel: HTMLElement, stats?: PerformanceStats): void {
  const heading = panel.querySelector("h2");
  panel.innerHTML = "";
  if (heading) panel.append(heading);
  if (!stats) {
    panel.append(empty("Open a dataset to see live renderer diagnostics."));
    return;
  }
  const notice = performanceNotice(stats);
  if (notice) {
    panel.append(notice);
  }
  panel.append(
    definitionList([
      ["Presented FPS", stats.fps.toFixed(1)],
      ["Presented frame time", `${stats.frameTimeMs.toFixed(1)} ms`],
      ["Loaded tiles", stats.loadedTiles.toLocaleString()],
      ["Visible tiles", stats.visibleTiles.toLocaleString()],
      ["Queued tiles", stats.queuedTiles.toLocaleString()],
      ["Loading tiles", stats.loadingTiles.toLocaleString()],
      ["Resident tiles", stats.residentTiles.toLocaleString()],
      ["Overview sampling", stats.coverageSampling ? `every ${stats.sampleStride.toLocaleString()} point(s)` : "off"],
      ["Overview tiles", stats.coverageSampling ? `${stats.coverageTiles.toLocaleString()} / ${stats.coverageSourceTiles.toLocaleString()}` : "off"],
      ["Selected source points", stats.selectedSourcePointCount.toLocaleString()],
      ["Dataset source points", stats.sourcePointCount.toLocaleString()],
      ["Overview payload", stats.coverageSampling ? formatBytes(stats.selectedPayloadBytes) : "off"],
      ["Overview I/O budget", formatBytes(stats.overviewPayloadBudgetBytes)],
      ["Evicted tiles", stats.evictedTiles.toLocaleString()],
      ["Point budget", stats.cacheBudgetPoints ? stats.cacheBudgetPoints.toLocaleString() : "unlimited"],
      ["Tile budget", stats.cacheBudgetTiles ? stats.cacheBudgetTiles.toLocaleString() : "unlimited"],
      ["Decoded cache hits", stats.decodedCacheHits.toLocaleString()],
      ["Decoded cache misses", stats.decodedCacheMisses.toLocaleString()],
      ["Decoded cache evictions", stats.decodedCacheEvictions.toLocaleString()],
      ["Decoded cache resident", `${stats.decodedCacheTiles.toLocaleString()} tile(s), ${stats.decodedCachePoints.toLocaleString()} point(s)`],
      ["Rendered points", stats.renderedPoints.toLocaleString()],
      ["Interaction sampling", stats.interactionActive ? `every ${stats.drawStride.toLocaleString()} point(s)` : "off"],
      ["Render pixel ratio", `${stats.renderPixelRatio.toFixed(2)}x${stats.interactionActive ? " (interactive)" : ""}`],
      ["Renderer", stats.rendererMode],
      ["Adapter", stats.adapterInfo],
      ["Point draw mode", stats.pointDrawMode],
      ["Canvas", stats.canvasSize],
      ["Presented frames", stats.framesPresented.toLocaleString()],
      ["Last render error", stats.lastRenderError ?? "none"],
      ["GPU buffers", stats.gpuBufferCount.toString()],
      ["GPU memory", formatBytes(stats.gpuMemoryEstimateBytes)],
      ["Max storage buffer", stats.maxStorageBufferBindingSize ? formatBytes(stats.maxStorageBufferBindingSize) : "n/a"]
    ])
  );
}

function performanceNotice(stats: PerformanceStats): HTMLElement | undefined {
  const partialTiles = stats.coverageSampling || stats.loadedTiles < stats.visibleTiles || stats.queuedTiles > 0 || stats.evictedTiles > 0;
  if (!partialTiles) {
    return undefined;
  }
  const p = document.createElement("p");
  p.className = "notice compact";
  if (stats.coverageSampling) {
    p.textContent =
      `Overview mode: rendering ${stats.renderedPoints.toLocaleString()} sampled point(s) from ` +
      `${stats.selectedSourcePointCount.toLocaleString()} selected / ${stats.sourcePointCount.toLocaleString()} source point(s).`;
  } else {
    p.textContent =
      `Detail cache: ${stats.loadedTiles.toLocaleString()} of ${stats.visibleTiles.toLocaleString()} visible tile(s) are resident. ` +
      "Camera movement and cache budgets control which tiles are loaded.";
  }
  return p;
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

function formatBytes(bytes: number): string {
  if (bytes < 1024) return `${bytes} B`;
  if (bytes < 1024 * 1024) return `${(bytes / 1024).toFixed(1)} KiB`;
  return `${(bytes / (1024 * 1024)).toFixed(1)} MiB`;
}
