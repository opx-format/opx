import { expect, test } from "@playwright/test";

import { filterTilesByLayers, type ViewerLayer } from "../src/core/layerModel";
import { buildPointCloud, recolorPointCloud } from "../src/core/opxTileLoader";
import { AttributeType, BlockType, PositionDeltaType, type DecodedPointTile, type LoadedPointCloud, type OpxDataset } from "../src/core/opxTypes";
import { pointInfo } from "../src/interaction/picking";
import { pointPassesClipping } from "../src/interaction/clipping";
import { distanceBetween, polylineLength } from "../src/interaction/measurements";
import { Camera } from "../src/interaction/camera";
import { normalizeWheelDelta } from "../src/interaction/orbitControls";
import { pointDrawStride, renderPixelRatio, softwarePointDrawStride, softwareRenderPixelRatio } from "../src/render/pointSampling";
import { packedClassification, packedGrayscale, packedHeight, packedRgb } from "../src/utils/colorMaps";

test.describe("viewer interaction helpers", () => {
  test("returns point inspector metadata", () => {
    const cloud = mockPointCloud();
    const picked = pointInfo(cloud, 1);
    expect(picked.world).toEqual([101, 200, 300]);
    expect(picked.classification).toBe(6);
    expect(picked.intensity).toBe(20);
    expect(picked.rgb).toEqual([300, 400, 500]);
  });

  test("calculates distance and polyline length", () => {
    expect(distanceBetween([0, 0, 0], [3, 4, 0])).toBe(5);
    expect(polylineLength([[0, 0, 0], [3, 4, 0], [3, 4, 12]])).toBe(17);
  });

  test("applies clipping bounds and invert mode", () => {
    const clipping = { enabled: true, invert: false, min: [0, 0, 0] as [number, number, number], max: [10, 10, 10] as [number, number, number] };
    expect(pointPassesClipping([5, 5, 5], clipping)).toBe(true);
    expect(pointPassesClipping([20, 5, 5], clipping)).toBe(false);
    expect(pointPassesClipping([20, 5, 5], { ...clipping, invert: true })).toBe(true);
  });

  test("layer visibility filters tiles", () => {
    const tile = mockTile();
    const layers: ViewerLayer[] = [{ id: "all", name: "All points", visible: false, pointCount: 2, tileUuids: [tile.descriptor.uuid] }];
    expect(filterTilesByLayers([tile], layers)).toHaveLength(0);
    layers[0].visible = true;
    expect(filterTilesByLayers([tile], layers)).toHaveLength(1);
  });

  test("fits camera to bounds", () => {
    const camera = new Camera();
    camera.frameBounds({ min: [0, 0, 0], max: [10, 10, 10] });
    expect(camera.target).toEqual([5, 5, 5]);
    expect(camera.distance).toBeGreaterThan(10);
  });

  test("point cloud bounds keep spatial index lod levels", () => {
    const tile = mockTile();
    const dataset = mockDataset(tile.descriptor.uuid);
    const cloud = buildPointCloud(dataset, [tile], "rgb");
    expect(cloud.tileBounds[0].lodLevel).toBe(3);
    expect(cloud.colors).toBeInstanceOf(Uint32Array);
    expect(cloud.colors.byteLength).toBe(cloud.pointCount * 4);
  });

  test("reuses resident color ranges across render modes", () => {
    const tile = mockTile();
    const cloud = buildPointCloud(mockDataset(tile.descriptor.uuid), [tile], "rgb");
    expect(cloud.colorRangeCache?.rgbScale).toBe(65535);
    expect(Array.from(cloud.colorRangeCache?.attributes.keys() ?? [])).toEqual(["red", "green", "blue"]);

    recolorPointCloud(cloud, "intensity");
    expect(cloud.colorRangeCache?.attributes.get("intensity")).toEqual([10, 20]);
    const cacheSize = cloud.colorRangeCache?.attributes.size;
    recolorPointCloud(cloud, "rgb");
    expect(cloud.colorRangeCache?.attributes.size).toBe(cacheSize);
  });

  test("normalizes and clamps mouse and trackpad wheel input", () => {
    expect(normalizeWheelDelta({ deltaY: 3, deltaMode: 1 })).toBe(48);
    expect(normalizeWheelDelta({ deltaY: -2, deltaMode: 2 })).toBe(-240);
    expect(normalizeWheelDelta({ deltaY: 1200, deltaMode: 0 })).toBe(240);
  });

  test("limits point draw density only while the camera is moving", () => {
    expect(pointDrawStride(1_000_000, false)).toBe(1);
    expect(pointDrawStride(1_000_000, true)).toBe(5);
    expect(pointDrawStride(100_000, true)).toBe(1);
    expect(pointDrawStride(1_000_000, true, 125_000)).toBe(8);
  });

  test("uses a smaller software point budget while interacting", () => {
    expect(softwarePointDrawStride(1_000_000, false)).toBe(9);
    expect(softwarePointDrawStride(1_000_000, true)).toBe(25);
    expect(softwarePointDrawStride(30_000, true)).toBe(1);
    expect(softwarePointDrawStride(1_000_000, false, 100_000, 20_000)).toBe(10);
    expect(softwarePointDrawStride(1_000_000, true, 100_000, 20_000)).toBe(50);
  });

  test("reduces high-DPI render resolution only while interacting", () => {
    expect(renderPixelRatio(2.5, false)).toBe(2);
    expect(renderPixelRatio(2.5, true)).toBe(1);
    expect(renderPixelRatio(0.75, true)).toBe(0.75);
    expect(renderPixelRatio(Number.NaN, false)).toBe(1);
    expect(softwareRenderPixelRatio(2.5)).toBe(1);
    expect(softwareRenderPixelRatio(0.75)).toBe(0.75);
    expect(softwareRenderPixelRatio(Number.NaN)).toBe(1);
  });

  test("packs render colors directly as RGBA8", () => {
    const red = packedRgb(65535, 0, 0, 65535);
    expect(red & 0xff).toBe(255);
    expect((red >>> 8) & 0xff).toBe(0);
    expect((red >>> 24) & 0xff).toBe(255);
    expect(packedRgb(255, 128, 0, 255)).toBe(0xff0080ff);
    expect(packedClassification(2)).not.toBe(packedClassification(6));
    expect(packedClassification(999)).toBe(packedClassification(-1));
    expect(packedGrayscale(0.5, 1)).toBe(0xff808080);
    expect(packedHeight(0, 0, 10)).not.toBe(packedHeight(10, 0, 10));
  });
});

function mockPointCloud(): LoadedPointCloud {
  const tile = mockTile();
  return {
    positions: new Float32Array([0, 0, 0, 1, 0, 0]),
    colors: new Uint32Array(2),
    pointCount: 2,
    bounds: { min: [0, 0, 0], max: [1, 0, 0] },
    renderOrigin: { x: 100n, y: 200n, z: 300n },
    tileBounds: [{ uuid: tile.descriptor.uuid, pointCount: 2, min: [0, 0, 0], max: [1, 0, 0] }],
    tiles: [tile],
    attributeNames: ["classification", "intensity", "red", "green", "blue"]
  };
}

function mockTile(): DecodedPointTile {
  return {
    descriptor: {
      blockType: BlockType.PointTile,
      blockTypeName: "PointTile",
      versionMajor: 1,
      versionMinor: 1,
      payloadOffset: 0,
      payloadSize: 128,
      flags: 0n,
      uuid: "tile-1"
    },
    header: {
      versionMajor: 1,
      versionMinor: 1,
      flags: 0n,
      pointCount: 2,
      schemaId: 1,
      positionDeltaType: PositionDeltaType.Int32,
      streamCount: 8,
      tileOrigin: { x: 100n, y: 200n, z: 300n },
      bboxMinDelta: { x: 0n, y: 0n, z: 0n },
      bboxMaxDelta: { x: 1n, y: 0n, z: 0n }
    },
    schema: {
      schemaId: 1,
      versionMajor: 1,
      versionMinor: 0,
      attributes: [
        { name: "classification", type: AttributeType.UInt8, componentCount: 1, unit: "", scale: { numerator: 1n, denominator: 1n }, offset: 0n },
        { name: "intensity", type: AttributeType.UInt16, componentCount: 1, unit: "", scale: { numerator: 1n, denominator: 1n }, offset: 0n },
        { name: "red", type: AttributeType.UInt16, componentCount: 1, unit: "", scale: { numerator: 1n, denominator: 1n }, offset: 0n },
        { name: "green", type: AttributeType.UInt16, componentCount: 1, unit: "", scale: { numerator: 1n, denominator: 1n }, offset: 0n },
        { name: "blue", type: AttributeType.UInt16, componentCount: 1, unit: "", scale: { numerator: 1n, denominator: 1n }, offset: 0n }
      ]
    },
    compression: [],
    x: new Float64Array([0, 1]),
    y: new Float64Array([0, 0]),
    z: new Float64Array([0, 0]),
    attributes: [
      { name: "classification", componentIndex: 0, type: AttributeType.UInt8, values: new Uint8Array([2, 6]) },
      { name: "intensity", componentIndex: 0, type: AttributeType.UInt16, values: new Uint16Array([10, 20]) },
      { name: "red", componentIndex: 0, type: AttributeType.UInt16, values: new Uint16Array([100, 300]) },
      { name: "green", componentIndex: 0, type: AttributeType.UInt16, values: new Uint16Array([200, 400]) },
      { name: "blue", componentIndex: 0, type: AttributeType.UInt16, values: new Uint16Array([250, 500]) }
    ]
  };
}

function mockDataset(tileUuid: string): OpxDataset {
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
    pointTileDescriptors: [],
    spatialIndex: {
      versionMajor: 1,
      versionMinor: 0,
      flags: 0n,
      rootBounds: { min: { x: 0n, y: 0n, z: 0n }, max: { x: 1n, y: 1n, z: 1n } },
      nodes: [
        {
          nodeId: 1n,
          parentNodeId: 0n,
          lodLevel: 3,
          childMask: 0,
          bounds: { min: { x: 0n, y: 0n, z: 0n }, max: { x: 1n, y: 1n, z: 1n } },
          pointCount: 2,
          pointTileBlockUuid: tileUuid,
          pointTilePayloadOffset: 0,
          pointTilePayloadSize: 128,
          flags: 0n
        }
      ]
    }
  };
}
