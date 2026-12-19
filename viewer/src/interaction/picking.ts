import type { LoadedPointCloud } from "../core/opxTypes";
import { multiplyMat4Vec4, type Vec3 } from "../utils/math";
import type { Camera } from "./camera";

export interface PickedPoint {
  pointIndex: number;
  tileId: string;
  tilePointIndex: number;
  local: Vec3;
  world: Vec3;
  rgb?: [number, number, number];
  intensity?: number;
  classification?: number;
}

export function pickPointCpu(
  pointCloud: LoadedPointCloud,
  camera: Camera,
  canvas: HTMLCanvasElement,
  clientX: number,
  clientY: number,
  radiusPixels = 10
): PickedPoint | undefined {
  const rect = canvas.getBoundingClientRect();
  const x = clientX - rect.left;
  const y = clientY - rect.top;
  const matrix = camera.viewProjection(rect.width / Math.max(rect.height, 1));
  let bestIndex = -1;
  let bestDistance = radiusPixels * radiusPixels;

  for (let i = 0; i < pointCloud.pointCount; i += 1) {
    const p = i * 3;
    const clip = multiplyMat4Vec4(matrix, [pointCloud.positions[p], pointCloud.positions[p + 1], pointCloud.positions[p + 2], 1]);
    if (clip[3] <= 0) continue;
    const ndcX = clip[0] / clip[3];
    const ndcY = clip[1] / clip[3];
    if (ndcX < -1 || ndcX > 1 || ndcY < -1 || ndcY > 1) continue;
    const screenX = ((ndcX + 1) / 2) * rect.width;
    const screenY = ((1 - ndcY) / 2) * rect.height;
    const dx = screenX - x;
    const dy = screenY - y;
    const distance = dx * dx + dy * dy;
    if (distance < bestDistance) {
      bestDistance = distance;
      bestIndex = i;
    }
  }

  return bestIndex >= 0 ? pointInfo(pointCloud, bestIndex) : undefined;
}

export function pointInfo(pointCloud: LoadedPointCloud, pointIndex: number): PickedPoint {
  let offset = 0;
  for (const tile of pointCloud.tiles) {
    const next = offset + tile.header.pointCount;
    if (pointIndex < next) {
      const tilePointIndex = pointIndex - offset;
      const positionIndex = pointIndex * 3;
      const local: Vec3 = [
        pointCloud.positions[positionIndex],
        pointCloud.positions[positionIndex + 1],
        pointCloud.positions[positionIndex + 2]
      ];
      const rgb = attributeTriplet(tile, "red", "green", "blue", tilePointIndex);
      return {
        pointIndex,
        tileId: tile.descriptor.uuid,
        tilePointIndex,
        local,
        world: [
          Number(pointCloud.renderOrigin.x) + local[0],
          Number(pointCloud.renderOrigin.y) + local[1],
          Number(pointCloud.renderOrigin.z) + local[2]
        ],
        rgb,
        intensity: attributeValue(tile, "intensity", tilePointIndex),
        classification: attributeValue(tile, "classification", tilePointIndex)
      };
    }
    offset = next;
  }
  throw new Error(`Point index ${pointIndex} is outside the resident point cloud.`);
}

function attributeValue(tile: LoadedPointCloud["tiles"][number], name: string, index: number): number | undefined {
  const stream = tile.attributes.find((attribute) => attribute.name === name && attribute.componentIndex === 0);
  return stream ? Number(stream.values[index]) : undefined;
}

function attributeTriplet(
  tile: LoadedPointCloud["tiles"][number],
  red: string,
  green: string,
  blue: string,
  index: number
): [number, number, number] | undefined {
  const r = attributeValue(tile, red, index);
  const g = attributeValue(tile, green, index);
  const b = attributeValue(tile, blue, index);
  return r === undefined || g === undefined || b === undefined ? undefined : [r, g, b];
}
