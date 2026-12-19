import { expect, test } from "@playwright/test";

import type { DecodedPointTile, LoadedPointCloud, OpxDataset } from "../src/core/opxTypes";
import { BlockType } from "../src/core/opxTypes";
import { summarizeViewerScope } from "../src/core/viewerScope";

test.describe("viewer scope messaging", () => {
  test("explains budgeted overview sampling", () => {
    const scope = summarizeViewerScope(mockDataset(64), mockPointCloud(4, 1_000_000, {
      coverageSampling: true,
      coverageTiles: 4,
      visibleTiles: 64,
      coverageSourceTiles: 64,
      sampleStride: 4,
      sourcePointCount: 16_000_000,
      selectedSourcePointCount: 4_000_000
    }));

    expect(scope?.label).toBe("Budgeted overview");
    expect(scope?.isPartial).toBe(true);
    expect(scope?.detail).toContain("not a partial conversion");
    expect(scope?.detail).toContain("refresh after camera movement");
    expect(scope?.detail).toContain("Full");
  });

  test("explains view-dependent detail caches", () => {
    const scope = summarizeViewerScope(mockDataset(64), mockPointCloud(4, 1_000_000, {
      coverageSampling: false,
      coverageTiles: 0,
      coverageSourceTiles: 0,
      sampleStride: 1,
      sourcePointCount: 1_000_000,
      selectedSourcePointCount: 1_000_000,
      visibleTiles: 64,
      queuedTiles: 60
    }));

    expect(scope?.label).toBe("View-dependent detail cache");
    expect(scope?.isPartial).toBe(true);
    expect(scope?.detail).toContain("does not mean the OPX file is incomplete");
  });

  test("reports full selected detail when all tiles are loaded", () => {
    const scope = summarizeViewerScope(mockDataset(4), mockPointCloud(4, 20_000));
    expect(scope?.label).toBe("Full selected detail");
    expect(scope?.isPartial).toBe(false);
  });
});

function mockDataset(tileCount: number): OpxDataset {
  return {
    fileName: "mock.opx",
    fileSize: 1024,
    readRange: async () => new ArrayBuffer(0),
    superblock: {
      majorVersion: 1,
      minorVersion: 0,
      headerSize: 136,
      fileSize: 1024,
      rootDirectoryOffset: 136,
      spatialIndexOffset: 256,
      metadataOffset: 0,
      featureFlags: 0n,
      uuid: "dataset"
    },
    rootDirectory: { versionMajor: 1, versionMinor: 0, descriptors: [] },
    metadata: [],
    pointTileDescriptors: Array.from({ length: tileCount }, (_, index) => ({
      blockType: BlockType.PointTile,
      blockTypeName: "PointTile",
      versionMajor: 1,
      versionMinor: 1,
      payloadOffset: 0,
      payloadSize: 128,
      flags: 0n,
      uuid: `tile-${index}`
    }))
  };
}

function mockPointCloud(tileCount: number, pointCount: number, stats: Partial<LoadedPointCloud["cacheStats"]> = {}): LoadedPointCloud {
  const tiles = Array.from({ length: tileCount }, (_, index) => ({ descriptor: { uuid: `tile-${index}` } }) as DecodedPointTile);
  return {
    positions: new Float32Array(0),
    colors: new Uint32Array(0),
    pointCount,
    bounds: { min: [0, 0, 0], max: [1, 1, 1] },
    renderOrigin: { x: 0n, y: 0n, z: 0n },
    tileBounds: [],
    tiles,
    attributeNames: [],
    cacheStats: {
      maxLoadedPoints: 500_000,
      maxResidentTiles: 64,
      visibleTiles: tileCount,
      residentTiles: tileCount,
      coverageSampling: false,
      coverageTiles: 0,
      coverageSourceTiles: 0,
      sampleStride: 1,
      sourcePointCount: pointCount,
      selectedSourcePointCount: pointCount,
      selectedPayloadBytes: 0,
      overviewPayloadBudgetBytes: 128 * 1024 * 1024,
      queuedTiles: 0,
      loadingTiles: 0,
      evictedTiles: 0,
      loadedPoints: pointCount,
      lodMode: "auto",
      decodedCacheHits: 0,
      decodedCacheMisses: 0,
      decodedCacheEvictions: 0,
      decodedCacheTiles: tileCount,
      decodedCachePoints: pointCount,
      ...stats
    }
  };
}
