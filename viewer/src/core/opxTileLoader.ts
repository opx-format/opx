import {
  AttributeType,
  BlockType,
  CompressionCodec,
  PositionDeltaType,
  attributeTypeSize,
  compressionCodecName,
  type AttributeDescriptor,
  type AttributeSchema,
  type BlockDescriptor,
  type CompressionDescriptor,
  type DecodedAttributeStream,
  type DecodedPointTile,
  type LoadedPointCloud,
  type LodMode,
  type OpxDataset,
  type PointTileHeader,
  type RenderMode,
  type Vec3Big
} from "./opxTypes";
import { OpxBinaryReader, OpxParseError, safeNumber } from "./opxBinaryReader";
import { packedClassification, packedGrayscale, packedHeight, packedRgb } from "../utils/colorMaps";
import { planTileRequests, TileLruCache, type TileSchedulerCamera } from "./tileScheduler";

const DEFAULT_TILE_READ_CONCURRENCY = 4;
export const DEFAULT_OVERVIEW_PAYLOAD_BUDGET_BYTES = 128 * 1024 * 1024;
const HOST_IS_LITTLE_ENDIAN = new Uint8Array(new Uint16Array([1]).buffer)[0] === 1;

export interface TileLoadOptions {
  maxLoadedPoints?: number;
  maxResidentTiles?: number;
  maxConcurrentTileReads?: number;
  maxOverviewPayloadBytes?: number;
  lodMode?: LodMode;
  camera?: TileSchedulerCamera;
  customAttribute?: string;
  colorMap?: "grayscale" | "height";
  signal?: AbortSignal;
  onProgress?: (progress: TileLoadProgress) => void;
  onPartialTiles?: (tiles: DecodedPointTile[], progress: TileLoadProgress) => void;
  partialTileInterval?: number;
  tileCache?: TileLruCache<DecodedPointTile>;
}

export interface TileLoadProgress {
  loadedTiles: number;
  totalTiles: number;
  sourceTileCount: number;
  sampledPoints: number;
  sourcePointCount: number;
  selectedSourcePointCount: number;
  selectedPayloadBytes: number;
  payloadBudgetBytes: number;
  sampleStride: number;
  coverageSampling: boolean;
}

export interface CoverageSamplingPlan {
  descriptors: BlockDescriptor[];
  sampleStride: number;
  sampledPointCount: number;
  totalPoints: number;
  selectedSourcePoints: number;
  selectedPayloadBytes: number;
  payloadBudgetBytes: number;
  sourceTileCount: number;
}

export async function loadPointTiles(dataset: OpxDataset, options: TileLoadOptions = {}): Promise<DecodedPointTile[]> {
  if (dataset.pointTileDescriptors.length === 0) {
    throw new OpxParseError("This OPX file does not contain PointTile blocks.");
  }
  const coverage = planCoverageSampling(dataset, options);
  const selected = coverage ? coverage.descriptors : selectTileDescriptors(dataset, options);
  const tiles = new Array<DecodedPointTile | undefined>(selected.length);
  if (options.signal?.aborted) return [];
  const sampleStride = coverage?.sampleStride ?? 1;
  if (coverage && options.tileCache) {
    // Sampling restarts at index zero for each tile. Per-tile ceiling can put
    // the decoded selection a few points above the requested soft budget.
    // Keep exactly that bounded rounding allowance resident so an immediate
    // camera refresh does not evict and reread one of the selected tiles.
    options.tileCache.resize(
      options.maxResidentTiles ?? Number.POSITIVE_INFINITY,
      Math.max(options.maxLoadedPoints ?? 0, coverage.sampledPointCount)
    );
  }
  const concurrency = Math.max(1, Math.min(selected.length || 1, Math.floor(options.maxConcurrentTileReads ?? DEFAULT_TILE_READ_CONCURRENCY)));
  let nextTileIndex = 0;
  let loadedTiles = 0;
  let sampledPoints = 0;
  if (options.tileCache) {
    for (let index = 0; index < selected.length; index += 1) {
      const cached = options.tileCache.get(pointTileCacheKey(selected[index], sampleStride));
      if (!cached) continue;
      tiles[index] = cached;
      loadedTiles += 1;
      sampledPoints += cached.header.pointCount;
    }
  }
  reportTileProgress(options, loadedTiles, selected.length, sampledPoints, coverage);

  async function loadNextTile(): Promise<void> {
    while (nextTileIndex < selected.length) {
      if (options.signal?.aborted) return;
      const index = nextTileIndex;
      nextTileIndex += 1;
      if (tiles[index]) continue;
      const descriptor = selected[index];
      const payload = await dataset.readRange(descriptor.payloadOffset, descriptor.payloadSize);
      if (options.signal?.aborted) return;
      const tile = parsePointTilePayload(payload, descriptor, sampleStride);
      tiles[index] = tile;
      options.tileCache?.set(pointTileCacheKey(descriptor, sampleStride), tile, tile.header.pointCount);
      loadedTiles += 1;
      sampledPoints += tile.header.pointCount;
      const progress = makeTileProgress(loadedTiles, selected.length, sampledPoints, coverage);
      options.onProgress?.(progress);
      reportPartialTiles(options, tiles, progress);
      if (loadedTiles % 8 === 0) {
        await yieldToUi();
      }
    }
  }

  await Promise.all(Array.from({ length: concurrency }, () => loadNextTile()));
  return compactTiles(tiles);
}

export function pointTileCacheKey(descriptor: Pick<BlockDescriptor, "uuid">, sampleStride: number): string {
  return `${descriptor.uuid}@${Math.max(1, Math.floor(sampleStride))}`;
}

export function buildPointCloud(dataset: OpxDataset, tiles: DecodedPointTile[], renderMode: RenderMode, options: TileLoadOptions = {}): LoadedPointCloud {
  const totalPoints = tiles.reduce((sum, tile) => sum + tile.header.pointCount, 0);
  if (totalPoints === 0) {
    throw new OpxParseError("The selected OPX file has point tiles, but they contain zero points.");
  }

  const renderOrigin = chooseRenderOrigin(dataset, tiles);
  const positions = new Float32Array(totalPoints * 3);
  const colors = new Uint32Array(totalPoints);
  const bounds = {
    min: [Number.POSITIVE_INFINITY, Number.POSITIVE_INFINITY, Number.POSITIVE_INFINITY] as [number, number, number],
    max: [Number.NEGATIVE_INFINITY, Number.NEGATIVE_INFINITY, Number.NEGATIVE_INFINITY] as [number, number, number]
  };
  const tileBounds: LoadedPointCloud["tileBounds"] = [];
  const lodLevelByTileUuid = new Map(dataset.spatialIndex?.nodes.map((node) => [node.pointTileBlockUuid, node.lodLevel]) ?? []);

  let pointOffset = 0;
  for (const tile of tiles) {
    const baseX = Number(tile.header.tileOrigin.x - renderOrigin.x);
    const baseY = Number(tile.header.tileOrigin.y - renderOrigin.y);
    const baseZ = Number(tile.header.tileOrigin.z - renderOrigin.z);
    const tileMin: [number, number, number] = [
      baseX + Number(tile.header.bboxMinDelta.x),
      baseY + Number(tile.header.bboxMinDelta.y),
      baseZ + Number(tile.header.bboxMinDelta.z)
    ];
    const tileMax: [number, number, number] = [
      baseX + Number(tile.header.bboxMaxDelta.x),
      baseY + Number(tile.header.bboxMaxDelta.y),
      baseZ + Number(tile.header.bboxMaxDelta.z)
    ];
    tileBounds.push({
      uuid: tile.descriptor.uuid,
      pointCount: tile.header.pointCount,
      lodLevel: lodLevelByTileUuid.get(tile.descriptor.uuid),
      min: tileMin,
      max: tileMax
    });
    bounds.min[0] = Math.min(bounds.min[0], tileMin[0]);
    bounds.min[1] = Math.min(bounds.min[1], tileMin[1]);
    bounds.min[2] = Math.min(bounds.min[2], tileMin[2]);
    bounds.max[0] = Math.max(bounds.max[0], tileMax[0]);
    bounds.max[1] = Math.max(bounds.max[1], tileMax[1]);
    bounds.max[2] = Math.max(bounds.max[2], tileMax[2]);
    for (let i = 0; i < tile.header.pointCount; i += 1) {
      const x = baseX + tile.x[i];
      const y = baseY + tile.y[i];
      const z = baseZ + tile.z[i];
      const positionIndex = (pointOffset + i) * 3;
      positions[positionIndex] = x;
      positions[positionIndex + 1] = y;
      positions[positionIndex + 2] = z;
    }
    pointOffset += tile.header.pointCount;
  }

  const colorRangeCache: NonNullable<LoadedPointCloud["colorRangeCache"]> = {
    height: normalizeRange(bounds.min[2], bounds.max[2]),
    attributes: new Map()
  };
  applyRenderModeColors(colors, positions, tiles, renderMode, options, colorRangeCache);
  const attributeNames = Array.from(new Set(tiles.flatMap((tile) => tile.schema.attributes.map((attribute) => attribute.name)))).sort();
  return {
    positions,
    colors,
    pointCount: totalPoints,
    bounds,
    renderOrigin,
    tileBounds,
    tiles,
    attributeNames,
    customAttribute: options.customAttribute,
    cacheStats: makePointCloudCacheStats(dataset, tiles, options),
    colorRangeCache
  };
}

export function recolorPointCloud(pointCloud: LoadedPointCloud, renderMode: RenderMode, options: TileLoadOptions = {}): void {
  pointCloud.customAttribute = options.customAttribute;
  pointCloud.colorRangeCache ??= {
    height: findHeightRange(pointCloud.positions),
    attributes: new Map()
  };
  applyRenderModeColors(
    pointCloud.colors,
    pointCloud.positions,
    pointCloud.tiles,
    renderMode,
    options,
    pointCloud.colorRangeCache
  );
}

function selectTileDescriptors(dataset: OpxDataset, options: TileLoadOptions): BlockDescriptor[] {
  return planTileRequests(dataset, options).requests.map((request) => request.descriptor);
}

export function planCoverageSampling(dataset: OpxDataset, options: TileLoadOptions): CoverageSamplingPlan | undefined {
  const maxLoadedPoints = options.maxLoadedPoints ?? Number.POSITIVE_INFINITY;
  if (!Number.isFinite(maxLoadedPoints) || maxLoadedPoints <= 0 || options.lodMode === "full" || !dataset.spatialIndex?.nodes.length) {
    return undefined;
  }
  const byUuid = new Map(dataset.pointTileDescriptors.map((descriptor) => [descriptor.uuid, descriptor]));
  const orderedNodes = [...dataset.spatialIndex.nodes].sort((left, right) => Number(left.nodeId - right.nodeId));
  const totalPoints = orderedNodes.reduce((sum, node) => sum + node.pointCount, 0);
  if (totalPoints <= maxLoadedPoints) {
    return undefined;
  }
  const entries = orderedNodes.flatMap((node) => {
    const descriptor = byUuid.get(node.pointTileBlockUuid);
    return descriptor ? [{ descriptor, pointCount: node.pointCount }] : [];
  });
  if (entries.length <= 1) {
    return undefined;
  }
  const maxResidentTiles = options.maxResidentTiles ?? Number.POSITIVE_INFINITY;
  const tileBudget = Number.isFinite(maxResidentTiles) && maxResidentTiles > 0 ? Math.floor(maxResidentTiles) : entries.length;
  const payloadBudgetBytes = normalizedPayloadBudget(options.maxOverviewPayloadBytes);
  const prioritizedUuids = options.camera
    ? planTileRequests(dataset, {
        camera: options.camera,
        lodMode: options.lodMode,
        maxLoadedPoints: Number.POSITIVE_INFINITY,
        maxResidentTiles: entries.length
      }).requests.map((request) => request.descriptor.uuid)
    : undefined;
  const selectedEntries = prioritizedUuids
    ? selectCameraAwareCoverageEntries(entries, Math.max(1, tileBudget), payloadBudgetBytes, prioritizedUuids)
    : selectCoverageEntries(entries, Math.max(1, tileBudget), payloadBudgetBytes);
  const selectedSourcePoints = selectedEntries.reduce((sum, entry) => sum + entry.pointCount, 0);
  const selectedPayloadBytes = selectedEntries.reduce((sum, entry) => sum + entry.descriptor.payloadSize, 0);
  const sampleStride = Math.max(1, Math.ceil(selectedSourcePoints / maxLoadedPoints));
  return {
    descriptors: selectedEntries.map((entry) => entry.descriptor),
    sampleStride,
    sampledPointCount: selectedEntries.reduce(
      (sum, entry) => sum + sampledCount(entry.pointCount, sampleStride),
      0
    ),
    totalPoints,
    selectedSourcePoints,
    selectedPayloadBytes,
    payloadBudgetBytes,
    sourceTileCount: entries.length
  };
}

export function makePointCloudCacheStats(
  dataset: OpxDataset,
  tiles: DecodedPointTile[],
  options: TileLoadOptions
): NonNullable<LoadedPointCloud["cacheStats"]> {
  const loadedPoints = tiles.reduce((sum, tile) => sum + tile.header.pointCount, 0);
  const plan = planTileRequests(dataset, options);
  const coverage = planCoverageSampling(dataset, options);
  const decodedCache = options.tileCache?.stats();
  return {
    maxLoadedPoints: options.maxLoadedPoints ?? loadedPoints,
    maxResidentTiles: options.maxResidentTiles ?? dataset.pointTileDescriptors.length,
    visibleTiles: plan.visibleTileCount || dataset.spatialIndex?.nodes.length || dataset.pointTileDescriptors.length,
    residentTiles: tiles.length,
    coverageSampling: coverage !== undefined,
    coverageTiles: coverage?.descriptors.length ?? 0,
    coverageSourceTiles: coverage?.sourceTileCount ?? 0,
    sampleStride: coverage?.sampleStride ?? 1,
    sourcePointCount: coverage?.totalPoints ?? loadedPoints,
    selectedSourcePointCount: coverage?.selectedSourcePoints ?? loadedPoints,
    selectedPayloadBytes: coverage?.selectedPayloadBytes ?? 0,
    overviewPayloadBudgetBytes: coverage?.payloadBudgetBytes ?? normalizedPayloadBudget(options.maxOverviewPayloadBytes),
    queuedTiles: coverage ? 0 : plan.queuedTileCount,
    loadingTiles: 0,
    evictedTiles: coverage ? 0 : plan.evictedTileCount,
    loadedPoints,
    lodMode: options.lodMode ?? "auto",
    decodedCacheHits: decodedCache?.hits ?? 0,
    decodedCacheMisses: decodedCache?.misses ?? 0,
    decodedCacheEvictions: decodedCache?.evictions ?? 0,
    decodedCacheTiles: decodedCache?.residentTiles ?? 0,
    decodedCachePoints: decodedCache?.residentPoints ?? 0
  };
}

function reportTileProgress(
  options: TileLoadOptions,
  loadedTiles: number,
  totalTiles: number,
  sampledPoints: number,
  coverage?: CoverageSamplingPlan
): void {
  options.onProgress?.(makeTileProgress(loadedTiles, totalTiles, sampledPoints, coverage));
}

function makeTileProgress(
  loadedTiles: number,
  totalTiles: number,
  sampledPoints: number,
  coverage?: CoverageSamplingPlan
): TileLoadProgress {
  return {
    loadedTiles,
    totalTiles,
    sourceTileCount: coverage?.sourceTileCount ?? totalTiles,
    sampledPoints,
    sourcePointCount: coverage?.totalPoints ?? sampledPoints,
    selectedSourcePointCount: coverage?.selectedSourcePoints ?? sampledPoints,
    selectedPayloadBytes: coverage?.selectedPayloadBytes ?? 0,
    payloadBudgetBytes: coverage?.payloadBudgetBytes ?? DEFAULT_OVERVIEW_PAYLOAD_BUDGET_BYTES,
    sampleStride: coverage?.sampleStride ?? 1,
    coverageSampling: coverage !== undefined
  };
}

function reportPartialTiles(
  options: TileLoadOptions,
  tiles: Array<DecodedPointTile | undefined>,
  progress: TileLoadProgress
): void {
  const callback = options.onPartialTiles;
  if (!callback || progress.loadedTiles >= progress.totalTiles) return;
  const interval = Math.max(1, options.partialTileInterval ?? 16);
  const earlyPreviewTileCount = Math.min(4, progress.totalTiles);
  if (progress.loadedTiles === earlyPreviewTileCount || progress.loadedTiles % interval === 0) {
    callback(compactTiles(tiles), progress);
  }
}

function compactTiles(tiles: Array<DecodedPointTile | undefined>): DecodedPointTile[] {
  return tiles.filter((tile): tile is DecodedPointTile => tile !== undefined);
}

async function yieldToUi(): Promise<void> {
  await new Promise<void>((resolve) => globalThis.setTimeout(resolve, 0));
}

function parsePointTilePayload(buffer: ArrayBuffer, descriptor: BlockDescriptor, sampleStride = 1): DecodedPointTile {
  if (descriptor.blockType !== BlockType.PointTile) {
    throw new OpxParseError("Cannot parse a non-PointTile block as a point tile.");
  }

  const reader = new OpxBinaryReader(buffer, 0, descriptor.payloadSize);
  reader.readMagic("OPXT", "PointTile");
  const header: PointTileHeader = {
    versionMajor: reader.readUint16(),
    versionMinor: reader.readUint16(),
    flags: reader.readUint64(),
    pointCount: safeNumber(reader.readUint64(), "PointTile point_count"),
    schemaId: reader.readUint32(),
    positionDeltaType: reader.readUint32() as PositionDeltaType,
    streamCount: reader.readUint32(),
    tileOrigin: { x: 0n, y: 0n, z: 0n },
    bboxMinDelta: { x: 0n, y: 0n, z: 0n },
    bboxMaxDelta: { x: 0n, y: 0n, z: 0n }
  };
  const reserved = reader.readUint32();
  header.tileOrigin = readVec3(reader);
  header.bboxMinDelta = readVec3(reader);
  header.bboxMaxDelta = readVec3(reader);

  if (header.versionMajor !== 1 || header.versionMinor > 1) {
    throw new OpxParseError(`Unsupported PointTile version ${header.versionMajor}.${header.versionMinor}.`);
  }
  if (header.flags !== 0n) {
    throw new OpxParseError("Unsupported PointTile flags are set.");
  }
  if (reserved !== 0) {
    throw new OpxParseError("PointTile reserved header bytes must be zero.");
  }
  if (header.positionDeltaType !== PositionDeltaType.Int32 && header.positionDeltaType !== PositionDeltaType.Int64) {
    throw new OpxParseError(`Unsupported PointTile position delta type ${header.positionDeltaType}.`);
  }
  if (
    header.bboxMinDelta.x > header.bboxMaxDelta.x ||
    header.bboxMinDelta.y > header.bboxMaxDelta.y ||
    header.bboxMinDelta.z > header.bboxMaxDelta.z
  ) {
    throw new OpxParseError("PointTile bounding box minimum exceeds maximum.");
  }

  const schema = readAttributeSchema(reader);
  if (schema.schemaId !== header.schemaId) {
    throw new OpxParseError("PointTile schema_id does not match embedded AttributeSchema.");
  }
  const expectedStreamCount = 3 + schema.attributes.reduce((sum, attribute) => sum + attribute.componentCount, 0);
  if (header.streamCount !== expectedStreamCount) {
    throw new OpxParseError(`PointTile stream_count ${header.streamCount} does not match schema stream count ${expectedStreamCount}.`);
  }

  const sourcePointCount = header.pointCount;
  const sampledHeader = { ...header, pointCount: sampledCount(sourcePointCount, sampleStride) };
  const compression = header.versionMinor > 0 ? readCompressionDescriptors(reader, header.streamCount) : makeUncompressedDescriptors(header, schema);
  let streamIndex = 0;
  const positionByteSize = sourcePointCount * (header.positionDeltaType === PositionDeltaType.Int64 ? 8 : 4);
  const x = parsePositionStream(
    readStream(reader, compression[streamIndex++], positionByteSize, false, "x_delta"),
    sourcePointCount,
    header.positionDeltaType,
    "x_delta",
    sampleStride
  );
  const y = parsePositionStream(
    readStream(reader, compression[streamIndex++], positionByteSize, false, "y_delta"),
    sourcePointCount,
    header.positionDeltaType,
    "y_delta",
    sampleStride
  );
  const z = parsePositionStream(
    readStream(reader, compression[streamIndex++], positionByteSize, false, "z_delta"),
    sourcePointCount,
    header.positionDeltaType,
    "z_delta",
    sampleStride
  );

  const attributes: DecodedAttributeStream[] = [];
  for (const attribute of schema.attributes) {
    const expectedSize = sourcePointCount * attributeTypeSize(attribute.type);
    const oneByteAttribute = attributeTypeSize(attribute.type) === 1;
    for (let componentIndex = 0; componentIndex < attribute.componentCount; componentIndex += 1) {
      const bytes = readStream(reader, compression[streamIndex++], expectedSize, oneByteAttribute, attribute.name);
      attributes.push({
        name: attribute.name,
        componentIndex,
        type: attribute.type,
        values: parseAttributeStream(bytes, attribute, sourcePointCount, sampleStride)
      });
    }
  }

  reader.align8("PointTile payload");
  if (reader.remaining !== 0) {
    throw new OpxParseError("PointTile payload has trailing bytes.");
  }

  return { descriptor, header: sampledHeader, schema, compression, x, y, z, attributes };
}

function readAttributeSchema(reader: OpxBinaryReader): AttributeSchema {
  reader.readMagic("OPXA", "Embedded AttributeSchema");
  const versionMajor = reader.readUint16();
  const versionMinor = reader.readUint16();
  const schemaId = reader.readUint32();
  const attributeCount = reader.readUint32();
  const reserved = reader.readUint64();
  if (versionMajor !== 1 || versionMinor !== 0) {
    throw new OpxParseError(`Unsupported AttributeSchema version ${versionMajor}.${versionMinor}.`);
  }
  if (reserved !== 0n) {
    throw new OpxParseError("AttributeSchema reserved bytes must be zero.");
  }

  const attributes: AttributeDescriptor[] = [];
  for (let i = 0; i < attributeCount; i += 1) {
    const type = reader.readUint32() as AttributeType;
    const componentCount = reader.readUint16();
    const noDataPresent = reader.readUint8();
    const descriptorReserved = reader.readUint8();
    const flags = reader.readUint64();
    const scale = { numerator: reader.readInt64(), denominator: reader.readInt64() };
    const offset = reader.readInt64();
    reader.readInt64();
    reader.readUint64();
    reader.readFloat64();
    if (componentCount === 0) {
      throw new OpxParseError("AttributeDescriptor component_count must be positive.");
    }
    if (noDataPresent > 1 || descriptorReserved !== 0 || flags !== 0n) {
      throw new OpxParseError("Unsupported AttributeDescriptor flags, reserved bytes, or no-data marker.");
    }
    if (scale.denominator === 0n) {
      throw new OpxParseError("AttributeDescriptor scale denominator must not be zero.");
    }
    const name = reader.readPaddedString("attribute.name");
    const unit = reader.readPaddedString("attribute.unit");
    attributes.push({ name, type, componentCount, unit, scale, offset });
  }
  return { schemaId, versionMajor, versionMinor, attributes };
}

function readCompressionDescriptors(reader: OpxBinaryReader, streamCount: number): CompressionDescriptor[] {
  const descriptors: CompressionDescriptor[] = [];
  for (let i = 0; i < streamCount; i += 1) {
    const codec = reader.readUint32() as CompressionCodec;
    const reserved = reader.readUint32();
    const uncompressedSize = safeNumber(reader.readUint64(), "compression uncompressed_size");
    const compressedSize = safeNumber(reader.readUint64(), "compression compressed_size");
    const flags = reader.readUint64();
    if (reserved !== 0) {
      throw new OpxParseError("CompressionDescriptor reserved bytes must be zero.");
    }
    if (flags !== 0n) {
      throw new OpxParseError("CompressionDescriptor flags must be zero.");
    }
    descriptors.push({ codec, uncompressedSize, compressedSize, flags });
  }
  return descriptors;
}

function makeUncompressedDescriptors(header: PointTileHeader, schema: AttributeSchema): CompressionDescriptor[] {
  const descriptors: CompressionDescriptor[] = [];
  const positionSize = header.pointCount * (header.positionDeltaType === PositionDeltaType.Int64 ? 8 : 4);
  for (let i = 0; i < 3; i += 1) {
    descriptors.push({ codec: CompressionCodec.None, uncompressedSize: positionSize, compressedSize: positionSize, flags: 0n });
  }
  for (const attribute of schema.attributes) {
    const size = header.pointCount * attributeTypeSize(attribute.type);
    for (let i = 0; i < attribute.componentCount; i += 1) {
      descriptors.push({ codec: CompressionCodec.None, uncompressedSize: size, compressedSize: size, flags: 0n });
    }
  }
  return descriptors;
}

function readStream(
  reader: OpxBinaryReader,
  descriptor: CompressionDescriptor,
  expectedUncompressedSize: number,
  oneByteAttribute: boolean,
  streamName: string
): Uint8Array {
  reader.align8(streamName);
  if (descriptor.uncompressedSize !== expectedUncompressedSize) {
    throw new OpxParseError(`${streamName} uncompressed size does not match point count.`);
  }
  const compressed = reader.readBytes(descriptor.compressedSize);
  switch (descriptor.codec) {
    case CompressionCodec.None:
      if (descriptor.compressedSize !== expectedUncompressedSize) {
        throw new OpxParseError(`${streamName} raw byte size does not match point count.`);
      }
      return compressed;
    case CompressionCodec.RleUInt8:
      if (!oneByteAttribute) {
        throw new OpxParseError("RLE UInt8 compression is supported only for one-byte attribute streams.");
      }
      return decompressRleUInt8(compressed, expectedUncompressedSize, streamName);
    case CompressionCodec.Zstd:
      throw new OpxParseError("ZSTD-compressed OPX files are not supported by this viewer build yet.");
    default:
      throw new OpxParseError(`Unsupported compression codec ${compressionCodecName(descriptor.codec)}.`);
  }
}

function decompressRleUInt8(input: Uint8Array, expectedSize: number, streamName: string): Uint8Array {
  if (input.length % 2 !== 0) {
    throw new OpxParseError(`${streamName} RLE payload has an odd byte count.`);
  }
  const output = new Uint8Array(expectedSize);
  let offset = 0;
  for (let i = 0; i < input.length; i += 2) {
    const count = input[i];
    const value = input[i + 1];
    if (count === 0) {
      throw new OpxParseError(`${streamName} RLE payload contains a zero-length run.`);
    }
    if (offset + count > output.length) {
      throw new OpxParseError(`${streamName} RLE payload expands beyond the expected size.`);
    }
    output.fill(value, offset, offset + count);
    offset += count;
  }
  if (offset !== expectedSize) {
    throw new OpxParseError(`${streamName} RLE payload expands to ${offset} bytes, expected ${expectedSize}.`);
  }
  return output;
}

function parsePositionStream(
  bytes: Uint8Array,
  pointCount: number,
  type: PositionDeltaType,
  streamName: string,
  sampleStride = 1
): Float64Array | Int32Array {
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  if (type === PositionDeltaType.Int32) {
    if (sampleStride === 1 && HOST_IS_LITTLE_ENDIAN && bytes.byteOffset % Int32Array.BYTES_PER_ELEMENT === 0) {
      return new Int32Array(bytes.buffer, bytes.byteOffset, pointCount);
    }
    const output = new Float64Array(sampledCount(pointCount, sampleStride));
    let out = 0;
    for (let i = 0; i < pointCount; i += sampleStride) {
      output[out++] = view.getInt32(i * 4, true);
    }
    return output;
  }
  if (type === PositionDeltaType.Int64) {
    const output = new Float64Array(sampledCount(pointCount, sampleStride));
    let out = 0;
    for (let i = 0; i < pointCount; i += sampleStride) {
      output[out++] = Number(view.getBigInt64(i * 8, true));
    }
    return output;
  }
  throw new OpxParseError(`${streamName} has unsupported position delta type ${type}.`);
}

function parseAttributeStream(bytes: Uint8Array, attribute: AttributeDescriptor, pointCount: number, sampleStride = 1): DecodedAttributeStream["values"] {
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const outputCount = sampledCount(pointCount, sampleStride);
  switch (attribute.type) {
    case AttributeType.Int8: {
      if (sampleStride === 1) return new Int8Array(bytes.buffer, bytes.byteOffset, pointCount);
      const output = new Int8Array(outputCount);
      for (let i = 0, out = 0; i < pointCount; i += sampleStride) output[out++] = view.getInt8(i);
      return output;
    }
    case AttributeType.UInt8: {
      if (sampleStride === 1) return new Uint8Array(bytes.buffer, bytes.byteOffset, pointCount);
      const output = new Uint8Array(outputCount);
      for (let i = 0, out = 0; i < pointCount; i += sampleStride) output[out++] = view.getUint8(i);
      return output;
    }
    case AttributeType.Int16: {
      if (canUseTypedView(bytes, Int16Array.BYTES_PER_ELEMENT, sampleStride)) {
        return new Int16Array(bytes.buffer, bytes.byteOffset, pointCount);
      }
      const output = new Int16Array(outputCount);
      for (let i = 0, out = 0; i < pointCount; i += sampleStride) output[out++] = view.getInt16(i * 2, true);
      return output;
    }
    case AttributeType.UInt16: {
      if (canUseTypedView(bytes, Uint16Array.BYTES_PER_ELEMENT, sampleStride)) {
        return new Uint16Array(bytes.buffer, bytes.byteOffset, pointCount);
      }
      const output = new Uint16Array(outputCount);
      for (let i = 0, out = 0; i < pointCount; i += sampleStride) output[out++] = view.getUint16(i * 2, true);
      return output;
    }
    case AttributeType.Int32: {
      if (canUseTypedView(bytes, Int32Array.BYTES_PER_ELEMENT, sampleStride)) {
        return new Int32Array(bytes.buffer, bytes.byteOffset, pointCount);
      }
      const output = new Int32Array(outputCount);
      for (let i = 0, out = 0; i < pointCount; i += sampleStride) output[out++] = view.getInt32(i * 4, true);
      return output;
    }
    case AttributeType.UInt32: {
      if (canUseTypedView(bytes, Uint32Array.BYTES_PER_ELEMENT, sampleStride)) {
        return new Uint32Array(bytes.buffer, bytes.byteOffset, pointCount);
      }
      const output = new Uint32Array(outputCount);
      for (let i = 0, out = 0; i < pointCount; i += sampleStride) output[out++] = view.getUint32(i * 4, true);
      return output;
    }
    case AttributeType.Int64:
    case AttributeType.UInt64:
    case AttributeType.Float64: {
      if (
        attribute.type === AttributeType.Float64 &&
        canUseTypedView(bytes, Float64Array.BYTES_PER_ELEMENT, sampleStride)
      ) {
        return new Float64Array(bytes.buffer, bytes.byteOffset, pointCount);
      }
      const output = new Float64Array(outputCount);
      for (let i = 0, out = 0; i < pointCount; i += sampleStride) {
        output[out++] =
          attribute.type === AttributeType.Float64
            ? view.getFloat64(i * 8, true)
            : Number(attribute.type === AttributeType.Int64 ? view.getBigInt64(i * 8, true) : view.getBigUint64(i * 8, true));
      }
      return output;
    }
    case AttributeType.Float32: {
      if (canUseTypedView(bytes, Float32Array.BYTES_PER_ELEMENT, sampleStride)) {
        return new Float32Array(bytes.buffer, bytes.byteOffset, pointCount);
      }
      const output = new Float32Array(outputCount);
      for (let i = 0, out = 0; i < pointCount; i += sampleStride) output[out++] = view.getFloat32(i * 4, true);
      return output;
    }
    default:
      throw new OpxParseError(`Unsupported attribute type ${attribute.type}.`);
  }
}

function canUseTypedView(bytes: Uint8Array, elementSize: number, sampleStride: number): boolean {
  return sampleStride === 1 && HOST_IS_LITTLE_ENDIAN && bytes.byteOffset % elementSize === 0;
}

function sampledCount(pointCount: number, sampleStride: number): number {
  return Math.max(0, Math.ceil(pointCount / Math.max(1, sampleStride)));
}

function selectEvenlyDistributed<T>(items: T[], limit: number): T[] {
  if (limit >= items.length) return items;
  const selected: T[] = [];
  const used = new Set<number>();
  for (let i = 0; i < limit; i += 1) {
    let index = Math.floor((i * items.length) / limit);
    while (used.has(index) && index + 1 < items.length) index += 1;
    while (used.has(index) && index > 0) index -= 1;
    if (!used.has(index)) {
      used.add(index);
      selected.push(items[index]);
    }
  }
  return selected;
}

function normalizedPayloadBudget(value: number | undefined): number {
  if (value === undefined) return DEFAULT_OVERVIEW_PAYLOAD_BUDGET_BYTES;
  if (!Number.isFinite(value) || value <= 0) return Number.POSITIVE_INFINITY;
  return Math.floor(value);
}

function selectCoverageEntries<T extends { descriptor: BlockDescriptor }>(
  entries: T[],
  tileBudget: number,
  payloadBudgetBytes: number
): T[] {
  let limit = Math.max(1, Math.min(entries.length, tileBudget));
  while (limit > 1) {
    const selected = selectEvenlyDistributed(entries, limit);
    const payloadBytes = selected.reduce((sum, entry) => sum + entry.descriptor.payloadSize, 0);
    if (!Number.isFinite(payloadBudgetBytes) || payloadBytes <= payloadBudgetBytes) {
      return selected;
    }
    const proportionalLimit = Math.floor((limit * payloadBudgetBytes) / Math.max(1, payloadBytes));
    limit = Math.max(1, Math.min(limit - 1, proportionalLimit));
  }
  return selectEvenlyDistributed(entries, 1);
}

function selectCameraAwareCoverageEntries<T extends { descriptor: BlockDescriptor }>(
  entries: T[],
  tileBudget: number,
  payloadBudgetBytes: number,
  prioritizedUuids: string[]
): T[] {
  const byUuid = new Map(entries.map((entry) => [entry.descriptor.uuid, entry]));
  let limit = Math.max(1, Math.min(entries.length, tileBudget));
  while (limit > 1) {
    const selected = makeCameraAwareSelection(entries, byUuid, prioritizedUuids, limit);
    const payloadBytes = selected.reduce((sum, entry) => sum + entry.descriptor.payloadSize, 0);
    if (!Number.isFinite(payloadBudgetBytes) || payloadBytes <= payloadBudgetBytes) {
      return selected;
    }
    const proportionalLimit = Math.floor((limit * payloadBudgetBytes) / Math.max(1, payloadBytes));
    limit = Math.max(1, Math.min(limit - 1, proportionalLimit));
  }
  return makeCameraAwareSelection(entries, byUuid, prioritizedUuids, 1);
}

function makeCameraAwareSelection<T extends { descriptor: BlockDescriptor }>(
  entries: T[],
  byUuid: Map<string, T>,
  prioritizedUuids: string[],
  limit: number
): T[] {
  const coverageTarget = Math.max(1, Math.ceil(limit / 2));
  const selected = new Set(selectEvenlyDistributed(entries, coverageTarget).map((entry) => entry.descriptor.uuid));
  for (const uuid of prioritizedUuids) {
    if (selected.size >= limit) break;
    if (byUuid.has(uuid)) selected.add(uuid);
  }
  if (selected.size < limit) {
    for (const entry of selectEvenlyDistributed(entries, Math.min(entries.length, limit * 2))) {
      selected.add(entry.descriptor.uuid);
      if (selected.size >= limit) break;
    }
  }
  // Preserve file order for deterministic range requests and stable partial previews.
  return entries.filter((entry) => selected.has(entry.descriptor.uuid));
}

function applyRenderModeColors(
  colors: Uint32Array,
  positions: Float32Array,
  tiles: DecodedPointTile[],
  renderMode: RenderMode,
  options: TileLoadOptions = {},
  rangeCache?: NonNullable<LoadedPointCloud["colorRangeCache"]>
): void {
  const heightRange = needsHeightRange(tiles, renderMode)
    ? rangeCache?.height ?? findHeightRange(positions)
    : [0, 1] as [number, number];
  const scalarRange = renderMode === "attribute" && options.customAttribute
    ? findAttributeRangeCached(tiles, options.customAttribute, rangeCache)
    : [0, 1] as [number, number];
  const rgbScale = renderMode === "rgb" ? inferRgbScale(tiles, rangeCache) : 255;
  const intensityRange = renderMode === "intensity"
    ? findAttributeRangeCached(tiles, "intensity", rangeCache)
    : [0, 1] as [number, number];
  let globalOffset = 0;
  for (const tile of tiles) {
    const red = renderMode === "rgb" ? findAttribute(tile, "red") : undefined;
    const green = renderMode === "rgb" ? findAttribute(tile, "green") : undefined;
    const blue = renderMode === "rgb" ? findAttribute(tile, "blue") : undefined;
    const intensity = renderMode === "intensity" ? findAttribute(tile, "intensity") : undefined;
    const classification = renderMode === "classification" ? findAttribute(tile, "classification") : undefined;
    const custom = renderMode === "attribute" && options.customAttribute
      ? findAttribute(tile, options.customAttribute)
      : undefined;

    for (let i = 0; i < tile.header.pointCount; i += 1) {
      let color: number;
      if (renderMode === "rgb" && red && green && blue) {
        color = packedRgb(valueAt(red.values, i), valueAt(green.values, i), valueAt(blue.values, i), rgbScale);
      } else if (renderMode === "intensity" && intensity) {
        color = packedScalarRange(valueAt(intensity.values, i), intensityRange);
      } else if (renderMode === "classification" && classification) {
        color = packedClassification(valueAt(classification.values, i));
      } else if (renderMode === "attribute" && options.customAttribute) {
        const value = custom ? valueAt(custom.values, i) : 0;
        color = options.colorMap === "height"
          ? packedHeight(value, scalarRange[0], scalarRange[1])
          : packedGrayscale(value - scalarRange[0], scalarRange[1] - scalarRange[0]);
      } else {
        const z = positions[(globalOffset + i) * 3 + 2];
        color = packedHeight(z, heightRange[0], heightRange[1]);
      }
      colors[globalOffset + i] = color;
    }
    globalOffset += tile.header.pointCount;
  }
}

function needsHeightRange(tiles: DecodedPointTile[], renderMode: RenderMode): boolean {
  if (renderMode === "height") return true;
  if (renderMode === "rgb") {
    return tiles.some((tile) =>
      !findAttribute(tile, "red") || !findAttribute(tile, "green") || !findAttribute(tile, "blue")
    );
  }
  if (renderMode === "intensity") {
    return tiles.some((tile) => !findAttribute(tile, "intensity"));
  }
  if (renderMode === "classification") {
    return tiles.some((tile) => !findAttribute(tile, "classification"));
  }
  return false;
}

function inferRgbScale(
  tiles: DecodedPointTile[],
  rangeCache?: NonNullable<LoadedPointCloud["colorRangeCache"]>
): number {
  if (rangeCache?.rgbScale !== undefined) return rangeCache.rgbScale;
  const redRange = findAttributeRangeCached(tiles, "red", rangeCache);
  const greenRange = findAttributeRangeCached(tiles, "green", rangeCache);
  const blueRange = findAttributeRangeCached(tiles, "blue", rangeCache);
  const max = Math.max(redRange[1], greenRange[1], blueRange[1]);
  const scale = max <= 255 ? 255 : 65535;
  if (rangeCache) rangeCache.rgbScale = scale;
  return scale;
}

function findAttributeRangeCached(
  tiles: DecodedPointTile[],
  name: string,
  rangeCache?: NonNullable<LoadedPointCloud["colorRangeCache"]>
): [number, number] {
  const cached = rangeCache?.attributes.get(name);
  if (cached) return cached;
  const range = findAttributeRange(tiles, name);
  rangeCache?.attributes.set(name, range);
  return range;
}

function packedScalarRange(value: number, range: [number, number]): number {
  if (range[1] > range[0]) {
    return packedGrayscale(value - range[0], range[1] - range[0]);
  }
  const scale = range[1] <= 255 ? 255 : 65535;
  return packedGrayscale(value, scale);
}

function findAttributeRange(tiles: DecodedPointTile[], name: string): [number, number] {
  let min = Number.POSITIVE_INFINITY;
  let max = Number.NEGATIVE_INFINITY;
  for (const tile of tiles) {
    const attribute = findAttribute(tile, name);
    if (!attribute) continue;
    for (let i = 0; i < attribute.values.length; i += 1) {
      const value = Number(attribute.values[i]);
      min = Math.min(min, value);
      max = Math.max(max, value);
    }
  }
  return Number.isFinite(min) && Number.isFinite(max) && min !== max ? [min, max] : [0, 1];
}

function findAttribute(tile: DecodedPointTile, name: string): DecodedAttributeStream | undefined {
  return tile.attributes.find((stream) => stream.name === name && stream.componentIndex === 0);
}

function valueAt(values: DecodedAttributeStream["values"], index: number): number {
  return Number(values[index]);
}

function findHeightRange(positions: Float32Array): [number, number] {
  let min = Number.POSITIVE_INFINITY;
  let max = Number.NEGATIVE_INFINITY;
  for (let i = 2; i < positions.length; i += 3) {
    min = Math.min(min, positions[i]);
    max = Math.max(max, positions[i]);
  }
  return normalizeRange(min, max);
}

function normalizeRange(min: number, max: number): [number, number] {
  return Number.isFinite(min) && Number.isFinite(max) && min !== max ? [min, max] : [0, 1];
}

function chooseRenderOrigin(dataset: OpxDataset, tiles: DecodedPointTile[]): Vec3Big {
  if (dataset.spatialIndex) {
    return dataset.spatialIndex.rootBounds.min;
  }
  return tiles[0]?.header.tileOrigin ?? { x: 0n, y: 0n, z: 0n };
}

function readVec3(reader: OpxBinaryReader): Vec3Big {
  return { x: reader.readInt64(), y: reader.readInt64(), z: reader.readInt64() };
}
