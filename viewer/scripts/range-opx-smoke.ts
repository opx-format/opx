import { open, stat, type FileHandle } from "node:fs/promises";
import { basename } from "node:path";

import { openOpxDatasetFromRange } from "../src/core/opxDataset";
import type { OpxRangeReader } from "../src/core/opxRangeReader";
import { buildPointCloud, loadPointTiles, recolorPointCloud } from "../src/core/opxTileLoader";
import type { DecodedPointTile, LodMode, RenderMode } from "../src/core/opxTypes";
import { TileLruCache } from "../src/core/tileScheduler";

class NodeFileRangeReader implements OpxRangeReader {
  readonly size: number;
  private activeReads = 0;
  private maximumConcurrentReads = 0;
  private rangeReadCount = 0;
  private rangeBytesRead = 0;

  private constructor(readonly path: string, private readonly handle: FileHandle, size: number) {
    this.size = size;
  }

  static async open(path: string): Promise<NodeFileRangeReader> {
    const [handle, fileStat] = await Promise.all([open(path, "r"), stat(path)]);
    return new NodeFileRangeReader(path, handle, fileStat.size);
  }

  async read(offset: number, size: number): Promise<ArrayBuffer> {
    if (!Number.isInteger(offset) || !Number.isInteger(size) || offset < 0 || size < 0) {
      throw new Error("OPX range smoke read offset and size must be non-negative integers.");
    }
    if (offset + size > this.size) {
      throw new Error(`OPX range smoke read ${offset}:${size} exceeds file size ${this.size}.`);
    }
    this.rangeReadCount += 1;
    this.rangeBytesRead += size;
    this.activeReads += 1;
    this.maximumConcurrentReads = Math.max(this.maximumConcurrentReads, this.activeReads);
    try {
      const buffer = Buffer.allocUnsafe(size);
      let bytesRead = 0;
      while (bytesRead < size) {
        const result = await this.handle.read(buffer, bytesRead, size - bytesRead, offset + bytesRead);
        if (result.bytesRead === 0) {
          throw new Error(`Unexpected EOF while reading ${this.path} at ${offset + bytesRead}.`);
        }
        bytesRead += result.bytesRead;
      }
      return buffer.buffer.slice(buffer.byteOffset, buffer.byteOffset + buffer.byteLength);
    } finally {
      this.activeReads -= 1;
    }
  }

  metrics(): { rangeReads: number; rangeBytes: number; maxConcurrentReads: number } {
    return {
      rangeReads: this.rangeReadCount,
      rangeBytes: this.rangeBytesRead,
      maxConcurrentReads: this.maximumConcurrentReads
    };
  }

  async close(): Promise<void> {
    await this.handle.close();
  }
}

const files = process.argv.slice(2);
if (files.length === 0 && process.env.OPX_VIEWER_SMOKE_FILE) {
  files.push(process.env.OPX_VIEWER_SMOKE_FILE);
}

if (files.length === 0) {
  throw new Error(
    "Usage: npm run smoke:opx-range -- <file.opx> [more.opx]. " +
      "Set OPX_VIEWER_SMOKE_FILE for local large-file checks."
  );
}

const maxResidentTiles = numberFromEnv("OPX_VIEWER_SMOKE_MAX_TILES", 64);
const maxLoadedPoints = numberFromEnv("OPX_VIEWER_SMOKE_MAX_POINTS", 500_000);
const maxOverviewPayloadBytes = numberFromEnv("OPX_VIEWER_SMOKE_MAX_PAYLOAD_MB", 128) * 1024 * 1024;
const lodMode = lodModeFromEnv("OPX_VIEWER_SMOKE_LOD_MODE", "auto");
const expectParallelReads = process.env.OPX_VIEWER_SMOKE_EXPECT_PARALLEL === "1";

for (const file of files) {
  const reader = await NodeFileRangeReader.open(file);
  try {
    const openStarted = performance.now();
    const dataset = await openOpxDatasetFromRange(basename(file), reader);
    const openedAt = performance.now();
    const tileCache = new TileLruCache<DecodedPointTile>(
      maxResidentTiles,
      lodMode === "full" ? Number.POSITIVE_INFINITY : maxLoadedPoints
    );
    const tileOptions = {
      lodMode,
      maxResidentTiles,
      maxLoadedPoints,
      maxOverviewPayloadBytes,
      tileCache
    };
    const tiles = await loadPointTiles(dataset, tileOptions);
    const tilesLoadedAt = performance.now();
    const readsBeforeCacheReload = reader.metrics().rangeReads;
    const cachedTiles = await loadPointTiles(dataset, tileOptions);
    const cacheReloadedAt = performance.now();
    const readsAfterCacheReload = reader.metrics().rangeReads;
    if (readsAfterCacheReload !== readsBeforeCacheReload) {
      throw new Error(
        `Decoded tile cache reload performed ${readsAfterCacheReload - readsBeforeCacheReload} unexpected range read(s).`
      );
    }
    if (cachedTiles.length !== tiles.length || cachedTiles.some((tile, index) => tile !== tiles[index])) {
      throw new Error("Decoded tile cache did not preserve the selected PointTile objects.");
    }
    const pointCloud = buildPointCloud(dataset, tiles, "rgb", tileOptions);
    const cloudBuiltAt = performance.now();

    const recolorDurations = new Map<RenderMode, number>();
    for (const mode of ["rgb", "intensity", "classification", "height"] satisfies RenderMode[]) {
      const modeStarted = performance.now();
      recolorPointCloud(pointCloud, mode);
      recolorDurations.set(mode, performance.now() - modeStarted);
    }
    const recoloredAt = performance.now();

    const metrics = reader.metrics();
    if (expectParallelReads && tiles.length > 1 && metrics.maxConcurrentReads < 2) {
      throw new Error(
        `Expected parallel PointTile range reads, but peak concurrency was ${metrics.maxConcurrentReads}.`
      );
    }

    console.log(
      `${basename(file)}: file_size=${dataset.fileSize} blocks=${dataset.rootDirectory.descriptors.length} ` +
        `tiles=${dataset.pointTileDescriptors.length} loaded_tiles=${tiles.length} ` +
        `loaded_points=${pointCloud.pointCount} metadata=${dataset.metadata.length} ` +
        `lod_mode=${lodMode} coverage=${pointCloud.cacheStats?.coverageSampling ? "yes" : "no"} ` +
        `coverage_tiles=${pointCloud.cacheStats?.coverageTiles ?? 0}/${pointCloud.cacheStats?.coverageSourceTiles ?? 0} ` +
        `sample_stride=${pointCloud.cacheStats?.sampleStride ?? 1} ` +
        `selected_source_points=${pointCloud.cacheStats?.selectedSourcePointCount ?? pointCloud.pointCount} ` +
        `source_points=${pointCloud.cacheStats?.sourcePointCount ?? pointCloud.pointCount} ` +
        `selected_payload_bytes=${pointCloud.cacheStats?.selectedPayloadBytes ?? 0} ` +
        `payload_budget_bytes=${pointCloud.cacheStats?.overviewPayloadBudgetBytes ?? maxOverviewPayloadBytes} ` +
        `range_reads=${metrics.rangeReads} range_bytes=${metrics.rangeBytes} ` +
        `max_concurrent_reads=${metrics.maxConcurrentReads} decoded_cache_hits=${tileCache.stats().hits} ` +
        `open_ms=${elapsed(openStarted, openedAt)} tile_load_ms=${elapsed(openedAt, tilesLoadedAt)} ` +
        `cache_reload_ms=${elapsed(tilesLoadedAt, cacheReloadedAt)} ` +
        `cloud_build_ms=${elapsed(cacheReloadedAt, cloudBuiltAt)} ` +
        `recolor_rgb_ms=${duration(recolorDurations, "rgb")} ` +
        `recolor_intensity_ms=${duration(recolorDurations, "intensity")} ` +
        `recolor_classification_ms=${duration(recolorDurations, "classification")} ` +
        `recolor_height_ms=${duration(recolorDurations, "height")} ` +
        `recolor_ms=${elapsed(cloudBuiltAt, recoloredAt)} ` +
        `total_ms=${elapsed(openStarted, recoloredAt)}`
    );
  } finally {
    await reader.close();
  }
}

function elapsed(start: number, end: number): string {
  return Math.max(0, end - start).toFixed(1);
}

function duration(durations: Map<RenderMode, number>, mode: RenderMode): string {
  return Math.max(0, durations.get(mode) ?? 0).toFixed(1);
}

function numberFromEnv(name: string, fallback: number): number {
  const raw = process.env[name];
  if (!raw) return fallback;
  const value = Number(raw);
  if (!Number.isFinite(value) || value <= 0) {
    throw new Error(`${name} must be a positive number.`);
  }
  return Math.floor(value);
}

function lodModeFromEnv(name: string, fallback: LodMode): LodMode {
  const value = process.env[name];
  if (!value) return fallback;
  if (value === "auto" || value === "full" || value === "coarse") return value;
  throw new Error(`${name} must be auto, full, or coarse.`);
}
