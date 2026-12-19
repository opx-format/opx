import type { LoadedPointCloud } from "../core/opxTypes";
import type { ClippingState } from "../interaction/clipping";
import type { Camera } from "../interaction/camera";
import { multiplyMat4Vec4, type Mat4, type Vec3 } from "../utils/math";
import { createDebugLineBuffer, type DebugBox, type DebugLineGpuBuffer } from "./debugLines";
import { createPointBuffer, updatePointColors, type PointGpuBuffers } from "./gpuBuffers";
import { createLinePipeline } from "./linePipeline";
import { createFastPointCloudPipeline } from "./pointCloudFastPipeline";
import { createPointCloudPipeline } from "./pointCloudPipeline";
import { pointDrawStride, renderPixelRatio, softwarePointDrawStride, softwareRenderPixelRatio } from "./pointSampling";

const UNIFORM_BUFFER_SIZE = 128;
const FAST_POINT_AUTO_THRESHOLD = 500_000;
const GPU_POSITION_BYTES_PER_POINT = 12;
const GPU_COLOR_BYTES_PER_POINT = 4;

export type PointRenderMode = "auto" | "fast" | "quality";
type EffectivePointDrawMode = "fast" | "quality" | "software";

export interface RendererStats {
  pointCount: number;
  boxLineVertexCount: number;
  gpuBufferCount: number;
  gpuMemoryEstimateBytes: number;
  pointDrawMode: EffectivePointDrawMode;
  rendererMode: string;
  adapterInfo: string;
  canvasWidth: number;
  canvasHeight: number;
  framesPresented: number;
  lastRenderError?: string;
  maxStorageBufferBindingSize: number;
  drawnPointCount: number;
  drawStride: number;
  interactionActive: boolean;
  renderPixelRatio: number;
}

export class WebGpuRenderer {
  private device?: GPUDevice;
  private context?: GPUCanvasContext;
  private softwareContext?: CanvasRenderingContext2D;
  private softwarePointCloud?: LoadedPointCloud;
  private softwareBoxes: DebugBox[] = [];
  private softwareFrame?: ImageData;
  private pipeline?: GPURenderPipeline;
  private fastPipeline?: GPURenderPipeline;
  private linePipeline?: GPURenderPipeline;
  private uniformBuffer?: GPUBuffer;
  private bindGroup?: GPUBindGroup;
  private lineBindGroup?: GPUBindGroup;
  private pointBuffers?: PointGpuBuffers;
  private lineBuffer?: DebugLineGpuBuffer;
  private pointSize = 2;
  private pointRenderMode: PointRenderMode = "auto";
  private lastPointDrawMode: EffectivePointDrawMode = "quality";
  private darkBackground = true;
  private showBoundingBoxes = false;
  private rendererMode = "WebGPU";
  private adapterInfo = "unknown adapter";
  private maxStorageBufferBindingSize = 0;
  private framesPresented = 0;
  private lastRenderError: string | undefined;
  private interactionActive = false;
  private lastDrawnPointCount = 0;
  private lastDrawStride = 1;
  private clipping: ClippingState = { enabled: false, invert: false, min: [0, 0, 0], max: [0, 0, 0] };

  constructor(private readonly canvas: HTMLCanvasElement) {}

  async initialize(): Promise<void> {
    if (new URLSearchParams(window.location.search).get("renderer") === "software") {
      this.initializeSoftware("Software renderer forced by URL option.");
      return;
    }
    if (!navigator.gpu) {
      this.initializeSoftware("WebGPU is not available in this browser.");
      return;
    }
    const adapter = await navigator.gpu.requestAdapter();
    if (!adapter) {
      this.initializeSoftware("No WebGPU adapter is available.");
      return;
    }
    this.adapterInfo = describeAdapter(adapter);
    try {
      this.device = await adapter.requestDevice();
      this.context = (this.canvas.getContext("webgpu") as GPUCanvasContext | null) ?? undefined;
      if (!this.context) {
        this.initializeSoftware("Unable to create a WebGPU canvas context.");
        return;
      }
      const format = navigator.gpu.getPreferredCanvasFormat();
      this.context.configure({ device: this.device, format, alphaMode: "opaque" });
      this.pipeline = createPointCloudPipeline(this.device, format);
      this.fastPipeline = createFastPointCloudPipeline(this.device, format);
      this.linePipeline = createLinePipeline(this.device, format);
      this.maxStorageBufferBindingSize = this.device.limits.maxStorageBufferBindingSize;
      this.device.addEventListener("uncapturederror", (event) => {
        this.lastRenderError = event.error.message;
        console.warn(`OPX WebGPU uncaptured error: ${event.error.message}`);
      });
      void this.device.lost.then((info) => {
        this.lastRenderError = `${info.reason} ${info.message}`.trim();
        console.warn(`OPX WebGPU device lost: ${info.reason} ${info.message}`);
      });
      this.uniformBuffer = this.device.createBuffer({
        label: "OPX camera uniforms",
        size: UNIFORM_BUFFER_SIZE,
        usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST
      });
    } catch (error) {
      this.device = undefined;
      this.context = undefined;
      this.pipeline = undefined;
      this.fastPipeline = undefined;
      this.linePipeline = undefined;
      this.uniformBuffer = undefined;
      this.initializeSoftware(`WebGPU initialization failed: ${error instanceof Error ? error.message : String(error)}`);
    }
  }

  setPointCloud(pointCloud: LoadedPointCloud): void {
    if (this.softwareContext) {
      this.softwarePointCloud = pointCloud;
      return;
    }
    const requiredPositionBufferBytes = pointCloud.pointCount * GPU_POSITION_BYTES_PER_POINT;
    const requiredColorBufferBytes = pointCloud.pointCount * GPU_COLOR_BYTES_PER_POINT;
    const requiredLargestBufferBytes = Math.max(requiredPositionBufferBytes, requiredColorBufferBytes);
    if (this.maxStorageBufferBindingSize > 0 && requiredLargestBufferBytes > this.maxStorageBufferBindingSize) {
      throw new Error(
        `Point cloud upload needs ${formatBytes(requiredLargestBufferBytes)} for the largest point buffer, ` +
          `but this GPU reports a ${formatBytes(this.maxStorageBufferBindingSize)} WebGPU storage buffer limit. ` +
          "Lower the viewer point budget or resident tile count."
      );
    }
    const device = this.requireDevice();
    this.pointBuffers?.positionBuffer.destroy();
    this.pointBuffers?.colorBuffer.destroy();
    this.pointBuffers = createPointBuffer(device, pointCloud);
    this.bindGroup = device.createBindGroup({
      label: "OPX point cloud bind group",
      layout: this.requirePipeline().getBindGroupLayout(0),
      entries: [
        { binding: 0, resource: { buffer: this.requireUniformBuffer() } },
        { binding: 1, resource: { buffer: this.pointBuffers.positionBuffer } },
        { binding: 2, resource: { buffer: this.pointBuffers.colorBuffer } }
      ]
    });
  }

  clearPointCloud(): void {
    this.softwarePointCloud = undefined;
    this.pointBuffers?.positionBuffer.destroy();
    this.pointBuffers?.colorBuffer.destroy();
    this.pointBuffers = undefined;
    this.bindGroup = undefined;
  }

  setDebugBoxes(boxes: DebugBox[]): void {
    if (this.softwareContext) {
      this.softwareBoxes = boxes;
      return;
    }
    const device = this.requireDevice();
    this.lineBuffer?.buffer.destroy();
    this.lineBuffer = createDebugLineBuffer(device, boxes);
    this.lineBindGroup = this.lineBuffer
      ? device.createBindGroup({
          label: "OPX debug line bind group",
          layout: this.requireLinePipeline().getBindGroupLayout(0),
          entries: [
            { binding: 0, resource: { buffer: this.requireUniformBuffer() } },
            { binding: 1, resource: { buffer: this.lineBuffer.buffer } }
          ]
        })
      : undefined;
  }

  updateColors(pointCloud: LoadedPointCloud): void {
    if (this.softwareContext) {
      this.softwarePointCloud = pointCloud;
      return;
    }
    if (this.pointBuffers) {
      updatePointColors(this.requireDevice(), this.pointBuffers.colorBuffer, pointCloud);
    }
  }

  setPointSize(pointSize: number): void {
    this.pointSize = Math.max(1, pointSize);
  }

  setPointRenderMode(mode: PointRenderMode): void {
    this.pointRenderMode = mode;
  }

  setInteractionActive(active: boolean): void {
    this.interactionActive = active;
  }

  setDarkBackground(enabled: boolean): void {
    this.darkBackground = enabled;
  }

  isSoftwareMode(): boolean {
    return this.softwareContext !== undefined;
  }

  rendererModeDescription(): string {
    return this.rendererMode;
  }

  setShowBoundingBoxes(enabled: boolean): void {
    this.showBoundingBoxes = enabled;
  }

  setClipping(clipping: ClippingState): void {
    this.clipping = { enabled: clipping.enabled, invert: clipping.invert, min: [...clipping.min], max: [...clipping.max] };
  }

  stats(): RendererStats {
    if (this.softwareContext) {
      const pointCount = this.softwarePointCloud?.pointCount ?? 0;
      return {
        pointCount,
        boxLineVertexCount: this.softwareBoxes.length * 24,
        gpuBufferCount: 0,
        gpuMemoryEstimateBytes: pointCount * (3 * 4 + 4),
        pointDrawMode: "software",
        rendererMode: this.rendererMode,
        adapterInfo: this.adapterInfo,
        canvasWidth: this.canvas.width,
        canvasHeight: this.canvas.height,
        framesPresented: this.framesPresented,
        lastRenderError: this.lastRenderError,
        maxStorageBufferBindingSize: 0,
        drawnPointCount: this.lastDrawnPointCount,
        drawStride: this.lastDrawStride,
        interactionActive: this.interactionActive,
        renderPixelRatio: this.currentRenderPixelRatio()
      };
    }
    const gpuBufferCount = (this.pointBuffers ? 1 : 0) + (this.lineBuffer ? 1 : 0) + (this.uniformBuffer ? 1 : 0);
    const gpuMemoryEstimateBytes = (this.pointBuffers?.byteLength ?? 0) + (this.lineBuffer?.byteLength ?? 0) + (this.uniformBuffer ? UNIFORM_BUFFER_SIZE : 0);
    return {
      pointCount: this.pointBuffers?.pointCount ?? 0,
      boxLineVertexCount: this.lineBuffer?.vertexCount ?? 0,
      gpuBufferCount,
      gpuMemoryEstimateBytes,
      pointDrawMode: this.lastPointDrawMode,
      rendererMode: this.rendererMode,
      adapterInfo: this.adapterInfo,
      canvasWidth: this.canvas.width,
      canvasHeight: this.canvas.height,
      framesPresented: this.framesPresented,
      lastRenderError: this.lastRenderError,
      maxStorageBufferBindingSize: this.maxStorageBufferBindingSize,
      drawnPointCount: this.lastDrawnPointCount,
      drawStride: this.lastDrawStride,
      interactionActive: this.interactionActive,
      renderPixelRatio: this.currentRenderPixelRatio()
    };
  }

  render(camera: Camera): void {
    if (this.softwareContext) {
      this.renderSoftware(camera);
      return;
    }
    this.resizeCanvasToDisplaySize();
    try {
      const device = this.requireDevice();
      const context = this.requireContext();
      const pointCount = this.pointBuffers?.pointCount ?? 0;
      const drawStride = pointDrawStride(pointCount, this.interactionActive);
      const drawnPointCount = pointCount > 0 ? Math.ceil(pointCount / drawStride) : 0;
      this.lastDrawStride = drawStride;
      this.lastDrawnPointCount = drawnPointCount;
      this.writeUniforms(camera, drawStride);
      const encoder = device.createCommandEncoder({ label: "OPX render encoder" });
      const clear = this.darkBackground ? { r: 0.035, g: 0.04, b: 0.05, a: 1 } : { r: 0.94, g: 0.95, b: 0.96, a: 1 };
      const pass = encoder.beginRenderPass({
        colorAttachments: [
          {
            view: context.getCurrentTexture().createView(),
            clearValue: clear,
            loadOp: "clear",
            storeOp: "store"
          }
        ]
      });
      if (this.pointBuffers && this.bindGroup) {
        const drawMode = this.effectivePointDrawMode();
        this.lastPointDrawMode = drawMode;
        pass.setPipeline(drawMode === "fast" ? this.requireFastPipeline() : this.requirePipeline());
        pass.setBindGroup(0, this.bindGroup);
        pass.draw(drawMode === "fast" ? drawnPointCount : drawnPointCount * 6);
      }
      if (this.showBoundingBoxes && this.lineBuffer && this.lineBindGroup) {
        pass.setPipeline(this.requireLinePipeline());
        pass.setBindGroup(0, this.lineBindGroup);
        pass.draw(this.lineBuffer.vertexCount);
      }
      pass.end();
      device.queue.submit([encoder.finish()]);
      this.framesPresented += 1;
      this.lastRenderError = undefined;
    } catch (error) {
      this.lastRenderError = error instanceof Error ? error.message : String(error);
      throw error;
    }
  }

  private writeUniforms(camera: Camera, drawStride: number): void {
    const data = new Float32Array(UNIFORM_BUFFER_SIZE / 4);
    const integers = new Uint32Array(data.buffer);
    data.set(camera.viewProjection(this.canvas.width / Math.max(this.canvas.height, 1)), 0);
    data[16] = this.pointSize;
    integers[17] = drawStride;
    data[18] = this.canvas.width;
    data[19] = this.canvas.height;
    data[20] = this.clipping.enabled ? (this.clipping.invert ? 2 : 1) : 0;
    data[21] = 0;
    data[22] = 0;
    data[23] = 0;
    data.set([this.clipping.min[0], this.clipping.min[1], this.clipping.min[2], 0], 24);
    data.set([this.clipping.max[0], this.clipping.max[1], this.clipping.max[2], 0], 28);
    this.requireDevice().queue.writeBuffer(this.requireUniformBuffer(), 0, data);
  }

  private resizeCanvasToDisplaySize(): void {
    const dpr = this.currentRenderPixelRatio();
    const width = Math.max(1, Math.floor(this.canvas.clientWidth * dpr));
    const height = Math.max(1, Math.floor(this.canvas.clientHeight * dpr));
    if (this.canvas.width !== width || this.canvas.height !== height) {
      this.canvas.width = width;
      this.canvas.height = height;
    }
  }

  private renderSoftware(camera: Camera): void {
    const context = this.softwareContext;
    const pointCloud = this.softwarePointCloud;
    if (!context) return;
    this.resizeCanvasToDisplaySize();
    const width = this.canvas.width;
    const height = this.canvas.height;
    const background = this.darkBackground ? 0xff110c09 : 0xfff6f3f1;
    const frame = this.softwareImageData(width, height);
    const pixels = new Uint32Array(frame.data.buffer);
    pixels.fill(background);
    if (!pointCloud) {
      context.putImageData(frame, 0, 0);
      this.lastDrawStride = 1;
      this.lastDrawnPointCount = 0;
      this.framesPresented += 1;
      this.lastRenderError = undefined;
      return;
    }
    const viewProjection = camera.viewProjection(this.canvas.width / Math.max(this.canvas.height, 1));
    const diameter = Math.max(1, Math.round(this.pointSize * this.currentRenderPixelRatio()));
    const step = softwarePointDrawStride(pointCloud.pointCount, this.interactionActive);
    const clippingEnabled = this.clipping.enabled;
    const clippingInvert = this.clipping.invert;
    const clippingMin = this.clipping.min;
    const clippingMax = this.clipping.max;
    this.lastDrawStride = step;
    this.lastDrawnPointCount = Math.ceil(pointCloud.pointCount / step);
    for (let i = 0; i < pointCloud.pointCount; i += step) {
      const positionIndex = i * 3;
      const x = pointCloud.positions[positionIndex];
      const y = pointCloud.positions[positionIndex + 1];
      const z = pointCloud.positions[positionIndex + 2];
      if (clippingEnabled) {
        const inside =
          x >= clippingMin[0] && x <= clippingMax[0] &&
          y >= clippingMin[1] && y <= clippingMax[1] &&
          z >= clippingMin[2] && z <= clippingMax[2];
        if (clippingInvert ? inside : !inside) continue;
      }
      // Keep this hot loop allocation-free. Creating a Vec3, clip vector, and
      // screen object for every sampled point caused visible GC stalls on
      // integrated-GPU systems that use the software fallback.
      const clipX = viewProjection[0] * x + viewProjection[4] * y + viewProjection[8] * z + viewProjection[12];
      const clipY = viewProjection[1] * x + viewProjection[5] * y + viewProjection[9] * z + viewProjection[13];
      const clipZ = viewProjection[2] * x + viewProjection[6] * y + viewProjection[10] * z + viewProjection[14];
      const clipW = viewProjection[3] * x + viewProjection[7] * y + viewProjection[11] * z + viewProjection[15];
      if (!Number.isFinite(clipW) || clipW <= 0.000001) continue;
      const ndcX = clipX / clipW;
      const ndcY = clipY / clipW;
      const ndcZ = clipZ / clipW;
      if (!Number.isFinite(ndcX) || !Number.isFinite(ndcY) || !Number.isFinite(ndcZ)) continue;
      if (ndcX < -1.1 || ndcX > 1.1 || ndcY < -1.1 || ndcY > 1.1 || ndcZ < -0.1 || ndcZ > 1.1) continue;
      const screenX = (ndcX * 0.5 + 0.5) * width;
      const screenY = (0.5 - ndcY * 0.5) * height;
      stampSoftwarePoint(
        pixels,
        width,
        height,
        Math.floor(screenX - diameter / 2),
        Math.floor(screenY - diameter / 2),
        diameter,
        pointCloud.colors[i],
        background
      );
    }
    context.putImageData(frame, 0, 0);
    if (this.showBoundingBoxes) {
      context.lineWidth = Math.max(1, window.devicePixelRatio || 1);
      for (const box of this.softwareBoxes) {
        context.strokeStyle = `rgba(${Math.round(box.color[0] * 255)}, ${Math.round(box.color[1] * 255)}, ${Math.round(box.color[2] * 255)}, ${box.color[3]})`;
        drawProjectedBox(context, viewProjection, box, this.canvas.width, this.canvas.height);
      }
    }
    this.framesPresented += 1;
    this.lastRenderError = undefined;
  }

  private softwareImageData(width: number, height: number): ImageData {
    if (!this.softwareFrame || this.softwareFrame.width !== width || this.softwareFrame.height !== height) {
      const context = this.softwareContext;
      if (!context) throw new Error("Software renderer is not initialized.");
      this.softwareFrame = context.createImageData(width, height);
    }
    return this.softwareFrame;
  }

  private requireDevice(): GPUDevice {
    if (!this.device) throw new Error("WebGPU renderer is not initialized.");
    return this.device;
  }

  private requireContext(): GPUCanvasContext {
    if (!this.context) throw new Error("WebGPU canvas context is not initialized.");
    return this.context;
  }

  private requirePipeline(): GPURenderPipeline {
    if (!this.pipeline) throw new Error("WebGPU point pipeline is not initialized.");
    return this.pipeline;
  }

  private requireFastPipeline(): GPURenderPipeline {
    if (!this.fastPipeline) throw new Error("WebGPU fast point pipeline is not initialized.");
    return this.fastPipeline;
  }

  private requireLinePipeline(): GPURenderPipeline {
    if (!this.linePipeline) throw new Error("WebGPU debug line pipeline is not initialized.");
    return this.linePipeline;
  }

  private requireUniformBuffer(): GPUBuffer {
    if (!this.uniformBuffer) throw new Error("WebGPU uniform buffer is not initialized.");
    return this.uniformBuffer;
  }

  private initializeSoftware(reason: string): void {
    const context = this.canvas.getContext("2d");
    if (!context) {
      throw new Error(`${reason} Unable to create a software canvas context.`);
    }
    console.warn(`OPX viewer using software renderer: ${reason}`);
    this.rendererMode = `Software renderer (${reason})`;
    this.adapterInfo = "2D canvas";
    this.lastPointDrawMode = "software";
    this.softwareContext = context;
  }

  private effectivePointDrawMode(): EffectivePointDrawMode {
    if (this.pointRenderMode === "fast") return "fast";
    if (this.pointRenderMode === "quality") return "quality";
    const pointCount = this.pointBuffers?.pointCount ?? 0;
    if (this.pointSize <= 1 || pointCount >= FAST_POINT_AUTO_THRESHOLD) {
      return "fast";
    }
    return "quality";
  }

  private currentRenderPixelRatio(): number {
    if (this.softwareContext) {
      return softwareRenderPixelRatio(window.devicePixelRatio || 1);
    }
    return renderPixelRatio(window.devicePixelRatio || 1, this.interactionActive);
  }
}

function stampSoftwarePoint(
  pixels: Uint32Array,
  width: number,
  height: number,
  startX: number,
  startY: number,
  diameter: number,
  color: number,
  background: number
): void {
  const minX = Math.max(0, startX);
  const minY = Math.max(0, startY);
  const maxX = Math.min(width, startX + diameter);
  const maxY = Math.min(height, startY + diameter);
  if (minX >= maxX || minY >= maxY) return;
  const alpha = color >>> 24;
  const output = alpha === 0xff ? color : blendPackedColor(color, background, alpha);
  for (let y = minY; y < maxY; ++y) {
    const row = y * width;
    for (let x = minX; x < maxX; ++x) {
      pixels[row + x] = output;
    }
  }
}

function blendPackedColor(foreground: number, background: number, alpha: number): number {
  const inverse = 255 - alpha;
  const red = Math.round(((foreground & 0xff) * alpha + (background & 0xff) * inverse) / 255);
  const green = Math.round((((foreground >>> 8) & 0xff) * alpha + ((background >>> 8) & 0xff) * inverse) / 255);
  const blue = Math.round((((foreground >>> 16) & 0xff) * alpha + ((background >>> 16) & 0xff) * inverse) / 255);
  return (0xff000000 | (blue << 16) | (green << 8) | red) >>> 0;
}

function projectToScreen(matrix: Mat4, point: Vec3, width: number, height: number): { x: number; y: number } | undefined {
  const clip = multiplyMat4Vec4(matrix, [point[0], point[1], point[2], 1]);
  const w = clip[3];
  if (!Number.isFinite(w) || w <= 0.000001) return undefined;
  const ndcX = clip[0] / w;
  const ndcY = clip[1] / w;
  const ndcZ = clip[2] / w;
  if (!Number.isFinite(ndcX) || !Number.isFinite(ndcY) || !Number.isFinite(ndcZ)) return undefined;
  if (ndcX < -1.1 || ndcX > 1.1 || ndcY < -1.1 || ndcY > 1.1 || ndcZ < -0.1 || ndcZ > 1.1) return undefined;
  return {
    x: (ndcX * 0.5 + 0.5) * width,
    y: (0.5 - ndcY * 0.5) * height
  };
}

function drawProjectedBox(context: CanvasRenderingContext2D, matrix: Mat4, box: DebugBox, width: number, height: number): void {
  const corners: Vec3[] = [
    [box.min[0], box.min[1], box.min[2]],
    [box.max[0], box.min[1], box.min[2]],
    [box.max[0], box.max[1], box.min[2]],
    [box.min[0], box.max[1], box.min[2]],
    [box.min[0], box.min[1], box.max[2]],
    [box.max[0], box.min[1], box.max[2]],
    [box.max[0], box.max[1], box.max[2]],
    [box.min[0], box.max[1], box.max[2]]
  ];
  const edges: Array<[number, number]> = [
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
  ];
  context.beginPath();
  let hasLine = false;
  for (const [a, b] of edges) {
    const p0 = projectToScreen(matrix, corners[a], width, height);
    const p1 = projectToScreen(matrix, corners[b], width, height);
    if (!p0 || !p1) continue;
    context.moveTo(p0.x, p0.y);
    context.lineTo(p1.x, p1.y);
    hasLine = true;
  }
  if (hasLine) {
    context.stroke();
  }
}

function describeAdapter(adapter: GPUAdapter): string {
  const info = (adapter as GPUAdapter & { info?: Record<string, unknown> }).info;
  if (!info) return "WebGPU adapter";
  const parts = [
    stringField(info.vendor),
    stringField(info.architecture),
    stringField(info.device),
    stringField(info.description),
    stringField(info.adapterType),
    stringField(info.backend)
  ].filter((part): part is string => Boolean(part));
  return parts.length > 0 ? Array.from(new Set(parts)).join(" / ") : "WebGPU adapter";
}

function stringField(value: unknown): string | undefined {
  return typeof value === "string" && value.trim().length > 0 ? value.trim() : undefined;
}

function formatBytes(bytes: number): string {
  if (!Number.isFinite(bytes) || bytes <= 0) return "0 bytes";
  if (bytes < 1024) return `${bytes.toLocaleString()} bytes`;
  if (bytes < 1024 * 1024) return `${(bytes / 1024).toFixed(1)} KiB`;
  return `${(bytes / (1024 * 1024)).toFixed(1)} MiB`;
}
