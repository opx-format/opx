import type { LoadedPointCloud } from "../core/opxTypes";

export interface PointGpuBuffers {
  positionBuffer: GPUBuffer;
  colorBuffer: GPUBuffer;
  pointCount: number;
  byteLength: number;
}

export function createPointBuffer(device: GPUDevice, pointCloud: LoadedPointCloud): PointGpuBuffers {
  const positions = pointCloud.positions;
  const colors = pointCloud.colors;
  const positionBuffer = device.createBuffer({
    label: "OPX point position storage",
    size: positions.byteLength,
    usage: GPUBufferUsage.STORAGE | GPUBufferUsage.COPY_DST
  });
  const colorBuffer = device.createBuffer({
    label: "OPX point color storage",
    size: colors.byteLength,
    usage: GPUBufferUsage.STORAGE | GPUBufferUsage.COPY_DST
  });
  device.queue.writeBuffer(positionBuffer, 0, positions.buffer as ArrayBuffer, positions.byteOffset, positions.byteLength);
  device.queue.writeBuffer(colorBuffer, 0, colors.buffer as ArrayBuffer, colors.byteOffset, colors.byteLength);
  return {
    positionBuffer,
    colorBuffer,
    pointCount: pointCloud.pointCount,
    byteLength: positions.byteLength + colors.byteLength
  };
}

export function updatePointColors(device: GPUDevice, buffer: GPUBuffer, pointCloud: LoadedPointCloud): void {
  const colors = pointCloud.colors;
  device.queue.writeBuffer(buffer, 0, colors.buffer as ArrayBuffer, colors.byteOffset, colors.byteLength);
}
