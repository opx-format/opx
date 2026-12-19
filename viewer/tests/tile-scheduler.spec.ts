import { expect, test } from "@playwright/test";

import { loadPointTiles, planCoverageSampling, pointTileCacheKey } from "../src/core/opxTileLoader";
import { planTileRequests, TileLruCache, isNodeVisible } from "../src/core/tileScheduler";
import {
  BlockType,
  PositionDeltaType,
  type BlockDescriptor,
  type DecodedPointTile,
  type OpxDataset,
  type SpatialNode
} from "../src/core/opxTypes";

test.describe("viewer tile scheduler", () => {
  test("prioritizes visible tiles by camera distance", () => {
    const dataset = mockDataset([
      node("far", 1000, 1100, 100),
      node("near", 10, 20, 100)
    ]);
    const plan = planTileRequests(dataset, { camera: { eye: [0, 0, 0], target: [1, 0, 0] }, maxResidentTiles: 2 });
    expect(plan.requests.map((request) => request.descriptor.uuid)).toEqual(["near", "far"]);
  });

  test("evicts least recently used tiles", () => {
    const cache = new TileLruCache<string>(2, 100);
    cache.set("a", "A", 10);
    cache.set("b", "B", 10);
    expect(cache.get("a")).toBe("A");
    const evicted = cache.set("c", "C", 10);
    expect(evicted).toEqual(["b"]);
    expect(cache.values()).toEqual(["A", "C"]);
    expect(cache.stats()).toEqual({ hits: 1, misses: 0, evictions: 1, residentTiles: 2, residentPoints: 20 });
    expect(cache.resize(1, 100)).toEqual(["a"]);
    expect(cache.values()).toEqual(["C"]);
    expect(cache.get("missing")).toBeUndefined();
    expect(cache.stats()).toEqual({ hits: 1, misses: 1, evictions: 2, residentTiles: 1, residentPoints: 10 });
  });

  test("reuses decoded tiles without another range read", async () => {
    const dataset = mockDataset([node("cached", 0, 1, 3)]);
    const cache = new TileLruCache<DecodedPointTile>(4, 100);
    const tile = decodedTile(dataset.pointTileDescriptors[0], 3);
    cache.set(pointTileCacheKey(tile.descriptor, 1), tile, tile.header.pointCount);
    let rangeReads = 0;
    dataset.readRange = async () => {
      rangeReads += 1;
      throw new Error("A decoded cache hit must not read the PointTile payload again.");
    };

    await expect(loadPointTiles(dataset, { tileCache: cache, lodMode: "full", maxResidentTiles: 1 })).resolves.toEqual([tile]);
    expect(rangeReads).toBe(0);
    expect(cache.stats().hits).toBe(1);
  });

  test("culls nodes behind the camera", () => {
    expect(isNodeVisible([10, 0, 0], 1, { eye: [0, 0, 0], target: [1, 0, 0] })).toBe(true);
    expect(isNodeVisible([-10, 0, 0], 1, { eye: [0, 0, 0], target: [1, 0, 0] })).toBe(false);
  });

  test("limits resident tiles without reading every tile", () => {
    const dataset = mockDataset([node("a", 0, 1, 100), node("b", 2, 3, 100), node("c", 4, 5, 100)]);
    const plan = planTileRequests(dataset, { maxResidentTiles: 1, maxLoadedPoints: 100 });
    expect(plan.requests).toHaveLength(1);
    expect(plan.queuedTileCount).toBe(2);
  });

  test("coverage sampling respects the resident tile budget for large datasets", () => {
    const dataset = mockDataset([
      node("a", 0, 1, 1_000_000),
      node("b", 2, 3, 1_000_000),
      node("c", 4, 5, 1_000_000),
      node("d", 6, 7, 1_000_000)
    ]);
    const coverage = planCoverageSampling(dataset, { maxLoadedPoints: 1_000_000, lodMode: "auto", maxResidentTiles: 2 });
    expect(coverage?.descriptors.map((descriptor) => descriptor.uuid)).toEqual(["a", "c"]);
    expect(coverage?.sampleStride).toBe(2);
    expect(coverage?.totalPoints).toBe(4_000_000);
    expect(coverage?.selectedSourcePoints).toBe(2_000_000);
    expect(coverage?.sourceTileCount).toBe(4);
  });

  test("coverage sampling keeps every tile when the tile budget allows it", () => {
    const dataset = mockDataset([
      node("a", 0, 1, 1_000_000),
      node("b", 2, 3, 1_000_000),
      node("c", 4, 5, 1_000_000),
      node("d", 6, 7, 1_000_000)
    ]);
    const coverage = planCoverageSampling(dataset, { maxLoadedPoints: 1_000_000, lodMode: "auto", maxResidentTiles: 8 });
    expect(coverage?.descriptors.map((descriptor) => descriptor.uuid)).toEqual(["a", "b", "c", "d"]);
    expect(coverage?.sampleStride).toBe(4);
  });

  test("camera-aware overview keeps project coverage and prioritizes nearby tiles", () => {
    const dataset = mockDataset([
      node("a", 0, 1, 1_000_000),
      node("b", 2, 3, 1_000_000),
      node("c", 4, 5, 1_000_000),
      node("d", 6, 7, 1_000_000),
      node("e", 8, 9, 1_000_000),
      node("f", 10, 11, 1_000_000),
      node("g", 12, 13, 1_000_000),
      node("h", 14, 15, 1_000_000)
    ]);
    const coverage = planCoverageSampling(dataset, {
      maxLoadedPoints: 1_000_000,
      lodMode: "auto",
      maxResidentTiles: 4,
      camera: { eye: [20, 0, 0], target: [0, 0, 0] }
    });
    expect(coverage?.descriptors.map((descriptor) => descriptor.uuid)).toEqual(["a", "e", "g", "h"]);
    expect(coverage?.sampleStride).toBe(4);

    const oppositeCoverage = planCoverageSampling(dataset, {
      maxLoadedPoints: 1_000_000,
      lodMode: "auto",
      maxResidentTiles: 4,
      camera: { eye: [-5, 0, 0], target: [15, 0, 0] }
    });
    expect(oppositeCoverage?.descriptors.map((descriptor) => descriptor.uuid)).toEqual(["a", "b", "c", "e"]);
  });

  test("coverage sampling reports bounded per-tile rounding allowance", () => {
    const dataset = mockDataset([
      node("a", 0, 1, 3),
      node("b", 2, 3, 3),
      node("c", 4, 5, 3)
    ]);
    const coverage = planCoverageSampling(dataset, {
      maxLoadedPoints: 5,
      lodMode: "auto",
      maxResidentTiles: 3
    });
    expect(coverage?.sampleStride).toBe(2);
    expect(coverage?.sampledPointCount).toBe(6);
    expect((coverage?.sampledPointCount ?? 0) - 5).toBeLessThan(3);
  });

  test("coverage sampling respects the overview payload budget", () => {
    const payloadSize = 40 * 1024 * 1024;
    const dataset = mockDataset([
      node("a", 0, 1, 1_000_000, payloadSize),
      node("b", 2, 3, 1_000_000, payloadSize),
      node("c", 4, 5, 1_000_000, payloadSize),
      node("d", 6, 7, 1_000_000, payloadSize)
    ]);
    const coverage = planCoverageSampling(dataset, {
      maxLoadedPoints: 1_000_000,
      lodMode: "auto",
      maxResidentTiles: 8,
      maxOverviewPayloadBytes: 80 * 1024 * 1024
    });
    expect(coverage?.descriptors.map((descriptor) => descriptor.uuid)).toEqual(["a", "c"]);
    expect(coverage?.selectedPayloadBytes).toBe(80 * 1024 * 1024);
    expect(coverage?.payloadBudgetBytes).toBe(80 * 1024 * 1024);
    expect(coverage?.sampleStride).toBe(2);
  });

  test("coverage sampling keeps one oversized tile for a usable overview", () => {
    const dataset = mockDataset([
      node("a", 0, 1, 1_000_000, 200 * 1024 * 1024),
      node("b", 2, 3, 1_000_000, 200 * 1024 * 1024)
    ]);
    const coverage = planCoverageSampling(dataset, {
      maxLoadedPoints: 100_000,
      lodMode: "auto",
      maxResidentTiles: 8,
      maxOverviewPayloadBytes: 64 * 1024 * 1024
    });
    expect(coverage?.descriptors).toHaveLength(1);
    expect(coverage?.selectedPayloadBytes).toBe(200 * 1024 * 1024);
  });

  test("full LOD mode disables coverage sampling for detailed tile inspection", () => {
    const dataset = mockDataset([node("a", 0, 1, 1_000_000), node("b", 2, 3, 1_000_000)]);
    expect(planCoverageSampling(dataset, { maxLoadedPoints: 100_000, lodMode: "full" })).toBeUndefined();
  });

  test("full LOD mode ignores point budget but keeps resident tile budget", () => {
    const dataset = mockDataset([
      node("a", 0, 1, 1_000_000),
      node("b", 2, 3, 1_000_000),
      node("c", 4, 5, 1_000_000)
    ]);
    const plan = planTileRequests(dataset, { maxLoadedPoints: 100_000, maxResidentTiles: 2, lodMode: "full" });
    expect(plan.requests.map((request) => request.descriptor.uuid)).toEqual(["a", "b"]);
    expect(plan.requestedPointCount).toBe(2_000_000);
    expect(plan.queuedTileCount).toBe(1);
  });

  test("does not start range reads for a cancelled tile load", async () => {
    const dataset = mockDataset([node("a", 0, 1, 100), node("b", 2, 3, 100)]);
    let rangeReads = 0;
    dataset.readRange = async () => {
      rangeReads += 1;
      throw new Error("Cancelled loads must not read tile payloads.");
    };
    const controller = new AbortController();
    controller.abort();
    await expect(loadPointTiles(dataset, { signal: controller.signal })).resolves.toEqual([]);
    expect(rangeReads).toBe(0);
  });

  test("stops scheduling ranges when an in-flight tile load is cancelled", async () => {
    const dataset = mockDataset(Array.from({ length: 12 }, (_, index) => node(`tile-${index}`, index * 2, index * 2 + 1, 100)));
    let rangeReads = 0;
    let releaseReads = () => {};
    const readGate = new Promise<void>((resolve) => {
      releaseReads = resolve;
    });
    dataset.readRange = async () => {
      rangeReads += 1;
      await readGate;
      return new ArrayBuffer(0);
    };
    const controller = new AbortController();
    const load = loadPointTiles(dataset, {
      signal: controller.signal,
      lodMode: "full",
      maxResidentTiles: 12,
      maxConcurrentTileReads: 4
    });
    await waitUntil(() => rangeReads === 4);
    controller.abort();
    releaseReads();
    await expect(load).resolves.toEqual([]);
    expect(rangeReads).toBe(4);
  });
});

function descriptor(uuid: string, payloadSize = 128): BlockDescriptor {
  return {
    blockType: BlockType.PointTile,
    blockTypeName: "PointTile",
    versionMajor: 1,
    versionMinor: 1,
    payloadOffset: 0,
    payloadSize,
    flags: 0n,
    uuid
  };
}

async function waitUntil(predicate: () => boolean): Promise<void> {
  const deadline = Date.now() + 1000;
  while (!predicate()) {
    if (Date.now() >= deadline) throw new Error("Timed out waiting for tile reads.");
    await new Promise((resolve) => setTimeout(resolve, 0));
  }
}

function node(uuid: string, minX: number, maxX: number, points: number, payloadSize = 128): SpatialNode {
  return {
    nodeId: BigInt(minX + 1),
    parentNodeId: 0n,
    lodLevel: 0,
    childMask: 0,
    bounds: {
      min: { x: BigInt(minX), y: 0n, z: 0n },
      max: { x: BigInt(maxX), y: 1n, z: 1n }
    },
    pointCount: points,
    pointTileBlockUuid: uuid,
    pointTilePayloadOffset: 0,
    pointTilePayloadSize: payloadSize,
    flags: 0n
  };
}

function mockDataset(nodes: SpatialNode[]): OpxDataset {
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
    rootDirectory: { versionMajor: 1, versionMinor: 0, descriptors: nodes.map((item) => descriptor(item.pointTileBlockUuid, item.pointTilePayloadSize)) },
    metadata: [],
    pointTileDescriptors: nodes.map((item) => descriptor(item.pointTileBlockUuid, item.pointTilePayloadSize)),
    spatialIndex: {
      versionMajor: 1,
      versionMinor: 0,
      flags: 0n,
      rootBounds: { min: { x: 0n, y: 0n, z: 0n }, max: { x: 2000n, y: 1n, z: 1n } },
      nodes
    }
  };
}

function decodedTile(block: BlockDescriptor, pointCount: number): DecodedPointTile {
  return {
    descriptor: block,
    header: {
      versionMajor: 1,
      versionMinor: 1,
      flags: 0n,
      pointCount,
      schemaId: 1,
      positionDeltaType: PositionDeltaType.Int32,
      streamCount: 3,
      tileOrigin: { x: 0n, y: 0n, z: 0n },
      bboxMinDelta: { x: 0n, y: 0n, z: 0n },
      bboxMaxDelta: { x: 1n, y: 1n, z: 1n }
    },
    schema: { schemaId: 1, versionMajor: 1, versionMinor: 0, attributes: [] },
    compression: [],
    x: new Float64Array(pointCount),
    y: new Float64Array(pointCount),
    z: new Float64Array(pointCount),
    attributes: []
  };
}
