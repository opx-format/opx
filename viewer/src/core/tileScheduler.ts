import type { BlockDescriptor, OpxDataset, SpatialNode, Vec3Big } from "./opxTypes";
import { boundsCenter, boundsRadius, dot, length, normalize, subtract, type Vec3 } from "../utils/math";

export interface TileSchedulerCamera {
  eye: Vec3;
  target: Vec3;
}

export interface TileSchedulerOptions {
  maxLoadedPoints?: number;
  maxResidentTiles?: number;
  lodMode?: "auto" | "full" | "coarse";
  camera?: TileSchedulerCamera;
  renderOrigin?: Vec3Big;
  generation?: number;
}

export interface TileRequest {
  descriptor: BlockDescriptor;
  node?: SpatialNode;
  distance: number;
  priority: number;
  visible: boolean;
  generation: number;
}

export interface TileRequestPlan {
  requests: TileRequest[];
  visibleTileCount: number;
  queuedTileCount: number;
  evictedTileCount: number;
  requestedPointCount: number;
}

export interface TileLruCacheStats {
  hits: number;
  misses: number;
  evictions: number;
  residentTiles: number;
  residentPoints: number;
}

export function planTileRequests(dataset: OpxDataset, options: TileSchedulerOptions = {}): TileRequestPlan {
  const maxLoadedPoints = options.lodMode === "full" ? Number.POSITIVE_INFINITY : options.maxLoadedPoints ?? Number.POSITIVE_INFINITY;
  const maxResidentTiles = options.maxResidentTiles ?? Number.POSITIVE_INFINITY;
  const renderOrigin = options.renderOrigin ?? dataset.spatialIndex?.rootBounds.min ?? { x: 0n, y: 0n, z: 0n };
  const byUuid = new Map(dataset.pointTileDescriptors.map((descriptor) => [descriptor.uuid, descriptor]));
  const candidates = candidateRequests(dataset, byUuid, renderOrigin, options);
  const visible = candidates.filter((request) => request.visible);
  const ordered = [...visible].sort((left, right) => left.priority - right.priority);
  const requests: TileRequest[] = [];
  const seen = new Set<string>();
  let requestedPointCount = 0;

  for (const request of ordered) {
    if (seen.has(request.descriptor.uuid)) continue;
    const pointCount = request.node?.pointCount ?? 1;
    if (requests.length >= maxResidentTiles) continue;
    if (requests.length > 0 && requestedPointCount + pointCount > maxLoadedPoints) continue;
    seen.add(request.descriptor.uuid);
    requests.push(request);
    requestedPointCount += pointCount;
  }

  if (requests.length === 0 && ordered.length > 0) {
    requests.push(ordered[0]);
    requestedPointCount = ordered[0].node?.pointCount ?? 1;
  }

  return {
    requests,
    visibleTileCount: visible.length,
    queuedTileCount: Math.max(0, visible.length - requests.length),
    evictedTileCount: Math.max(0, visible.length - requests.length),
    requestedPointCount
  };
}

export function isNodeVisible(center: Vec3, radius: number, camera?: TileSchedulerCamera): boolean {
  if (!camera) return true;
  const forward = normalize(subtract(camera.target, camera.eye));
  const toCenter = subtract(center, camera.eye);
  const along = dot(toCenter, forward);
  if (along < -radius) return false;
  const projected: Vec3 = [forward[0] * along, forward[1] * along, forward[2] * along];
  const perpendicular = length(subtract(toCenter, projected));
  return perpendicular <= Math.max(radius + Math.max(along, 0) * 1.15, radius * 4);
}

export function nodeBounds(node: SpatialNode, renderOrigin: Vec3Big): { min: Vec3; max: Vec3 } {
  return {
    min: [
      Number(node.bounds.min.x - renderOrigin.x),
      Number(node.bounds.min.y - renderOrigin.y),
      Number(node.bounds.min.z - renderOrigin.z)
    ],
    max: [
      Number(node.bounds.max.x - renderOrigin.x),
      Number(node.bounds.max.y - renderOrigin.y),
      Number(node.bounds.max.z - renderOrigin.z)
    ]
  };
}

export class TileLruCache<T> {
  private readonly entries = new Map<string, { value: T; points: number }>();
  private pointCount = 0;
  private hitCount = 0;
  private missCount = 0;
  private evictionCount = 0;

  constructor(
    private maxTiles: number,
    private maxPoints: number
  ) {}

  get size(): number {
    return this.entries.size;
  }

  get residentPoints(): number {
    return this.pointCount;
  }

  get(key: string): T | undefined {
    const entry = this.entries.get(key);
    if (!entry) {
      this.missCount += 1;
      return undefined;
    }
    this.hitCount += 1;
    this.entries.delete(key);
    this.entries.set(key, entry);
    return entry.value;
  }

  set(key: string, value: T, points: number): string[] {
    const existing = this.entries.get(key);
    if (existing) {
      this.pointCount -= existing.points;
      this.entries.delete(key);
    }
    this.entries.set(key, { value, points });
    this.pointCount += points;
    return this.evict();
  }

  values(): T[] {
    return Array.from(this.entries.values()).map((entry) => entry.value);
  }

  resize(maxTiles: number, maxPoints: number): string[] {
    this.maxTiles = normalizedCacheLimit(maxTiles);
    this.maxPoints = normalizedCacheLimit(maxPoints);
    return this.evict();
  }

  clear(resetStats = true): void {
    this.entries.clear();
    this.pointCount = 0;
    if (resetStats) {
      this.hitCount = 0;
      this.missCount = 0;
      this.evictionCount = 0;
    }
  }

  stats(): TileLruCacheStats {
    return {
      hits: this.hitCount,
      misses: this.missCount,
      evictions: this.evictionCount,
      residentTiles: this.entries.size,
      residentPoints: this.pointCount
    };
  }

  private evict(): string[] {
    const evicted: string[] = [];
    while (this.entries.size > this.maxTiles || this.pointCount > this.maxPoints) {
      const oldest = this.entries.keys().next().value as string | undefined;
      if (!oldest) break;
      const entry = this.entries.get(oldest);
      this.entries.delete(oldest);
      if (entry) this.pointCount -= entry.points;
      evicted.push(oldest);
    }
    this.evictionCount += evicted.length;
    return evicted;
  }
}

function normalizedCacheLimit(value: number): number {
  if (!Number.isFinite(value)) return Number.POSITIVE_INFINITY;
  return Math.max(0, Math.floor(value));
}

export class TileRequestQueue {
  private readonly queued = new Map<string, TileRequest>();

  enqueue(requests: TileRequest[]): void {
    for (const request of requests) {
      if (!this.queued.has(request.descriptor.uuid)) {
        this.queued.set(request.descriptor.uuid, request);
      }
    }
  }

  drain(currentGeneration: number): TileRequest[] {
    const ready = Array.from(this.queued.values())
      .filter((request) => request.generation === currentGeneration)
      .sort((left, right) => left.priority - right.priority);
    this.queued.clear();
    return ready;
  }

  get size(): number {
    return this.queued.size;
  }
}

function candidateRequests(
  dataset: OpxDataset,
  byUuid: Map<string, BlockDescriptor>,
  renderOrigin: Vec3Big,
  options: TileSchedulerOptions
): TileRequest[] {
  const nodes = dataset.spatialIndex?.nodes ?? [];
  if (!nodes.length) {
    return dataset.pointTileDescriptors.map((descriptor, index) => ({
      descriptor,
      distance: index,
      priority: index,
      visible: true,
      generation: options.generation ?? 0
    }));
  }

  return nodes.flatMap((node) => {
    const descriptor = byUuid.get(node.pointTileBlockUuid);
    if (!descriptor) return [];
    const bounds = nodeBounds(node, renderOrigin);
    const center = boundsCenter(bounds);
    const radius = boundsRadius(bounds);
    const distance = options.camera ? length(subtract(center, options.camera.eye)) : Number(node.nodeId);
    const visible = isNodeVisible(center, radius, options.camera);
    return [
      {
        descriptor,
        node,
        distance,
        priority: priorityFor(node, distance, options.lodMode ?? "auto"),
        visible,
        generation: options.generation ?? 0
      }
    ];
  });
}

function priorityFor(node: SpatialNode, distance: number, lodMode: "auto" | "full" | "coarse"): number {
  if (lodMode === "full") return node.lodLevel * 1_000_000 + distance;
  if (lodMode === "coarse") return -node.lodLevel * 1_000_000 + distance;
  return distance + node.lodLevel * 250;
}
