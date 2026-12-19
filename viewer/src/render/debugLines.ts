import type { Vec3 } from "../utils/math";

export interface DebugBox {
  min: Vec3;
  max: Vec3;
  color: [number, number, number, number];
}

export interface DebugLineGpuBuffer {
  buffer: GPUBuffer;
  vertexCount: number;
  byteLength: number;
}

export function createDebugLineBuffer(device: GPUDevice, boxes: DebugBox[]): DebugLineGpuBuffer | undefined {
  if (boxes.length === 0) return undefined;
  const storage = packBoxes(boxes);
  const buffer = device.createBuffer({
    label: "OPX debug line storage",
    size: storage.byteLength,
    usage: GPUBufferUsage.STORAGE | GPUBufferUsage.COPY_DST
  });
  device.queue.writeBuffer(buffer, 0, storage.buffer as ArrayBuffer, storage.byteOffset, storage.byteLength);
  return { buffer, vertexCount: storage.length / 8, byteLength: storage.byteLength };
}

function packBoxes(boxes: DebugBox[]): Float32Array {
  const segmentsPerBox = 12;
  const floatsPerVertex = 8;
  const verticesPerSegment = 2;
  const storage = new Float32Array(boxes.length * segmentsPerBox * verticesPerSegment * floatsPerVertex);
  let offset = 0;
  for (const box of boxes) {
    const [minX, minY, minZ] = box.min;
    const [maxX, maxY, maxZ] = box.max;
    const corners: Vec3[] = [
      [minX, minY, minZ],
      [maxX, minY, minZ],
      [maxX, maxY, minZ],
      [minX, maxY, minZ],
      [minX, minY, maxZ],
      [maxX, minY, maxZ],
      [maxX, maxY, maxZ],
      [minX, maxY, maxZ]
    ];
    for (const [a, b] of [
      [0, 1],
      [1, 2],
      [2, 3],
      [3, 0],
      [4, 5],
      [5, 6],
      [6, 7],
      [7, 4],
      [0, 4],
      [1, 5],
      [2, 6],
      [3, 7]
    ] satisfies Array<[number, number]>) {
      offset = writeVertex(storage, offset, corners[a], box.color);
      offset = writeVertex(storage, offset, corners[b], box.color);
    }
  }
  return storage;
}

function writeVertex(storage: Float32Array, offset: number, position: Vec3, color: DebugBox["color"]): number {
  storage[offset] = position[0];
  storage[offset + 1] = position[1];
  storage[offset + 2] = position[2];
  storage[offset + 3] = 1;
  storage[offset + 4] = color[0];
  storage[offset + 5] = color[1];
  storage[offset + 6] = color[2];
  storage[offset + 7] = color[3];
  return offset + 8;
}
