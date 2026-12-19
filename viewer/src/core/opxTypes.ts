export const OPX_SUPERBLOCK_SIZE = 136;
export const OPX_ROOT_DIRECTORY_HEADER_SIZE = 16;
export const OPX_BLOCK_DESCRIPTOR_SIZE = 48;

export enum BlockType {
  Superblock = 0x0001,
  Crs = 0x0002,
  SceneGraph = 0x0003,
  SpatialIndex = 0x0004,
  PointTile = 0x0005,
  Image = 0x0006,
  VectorLayer = 0x0007,
  ControlPoints = 0x0008,
  Grid = 0x0009,
  Metadata = 0x000a,
  LodSummary = 0x000b,
  Transform = 0x000c,
  Integrity = 0x000d,
  GeodeticMetadata = 0x000e,
  Quality = 0x000f,
  SensorObservation = 0x0010,
  Extension = 0x00ff
}

export enum AttributeType {
  Int8 = 1,
  UInt8 = 2,
  Int16 = 3,
  UInt16 = 4,
  Int32 = 5,
  UInt32 = 6,
  Int64 = 7,
  UInt64 = 8,
  Float32 = 9,
  Float64 = 10
}

export enum CompressionCodec {
  None = 0,
  RleUInt8 = 1,
  Zstd = 2
}

export enum PositionDeltaType {
  Int32 = 1,
  Int64 = 2
}

export type RenderMode = "rgb" | "intensity" | "classification" | "height" | "attribute";
export type ColorMapName = "grayscale" | "height";

export interface Vec3Big {
  x: bigint;
  y: bigint;
  z: bigint;
}

export interface Box3Big {
  min: Vec3Big;
  max: Vec3Big;
}

export interface Superblock {
  majorVersion: number;
  minorVersion: number;
  headerSize: number;
  fileSize: number;
  rootDirectoryOffset: number;
  spatialIndexOffset: number;
  metadataOffset: number;
  featureFlags: bigint;
  uuid: string;
}

export interface BlockDescriptor {
  blockType: number;
  blockTypeName: string;
  versionMajor: number;
  versionMinor: number;
  payloadOffset: number;
  payloadSize: number;
  flags: bigint;
  uuid: string;
}

export interface RootDirectory {
  versionMajor: number;
  versionMinor: number;
  descriptors: BlockDescriptor[];
}

export type MetadataValue = string | number | boolean | null;

export interface MetadataEntry {
  key: string;
  value: MetadataValue;
}

export interface CrsSummary {
  versionMajor: number;
  versionMinor: number;
  epsgCode: number;
  coordinateEpoch?: number;
  unitName: string;
  wkt2Present: boolean;
  projjsonPresent: boolean;
  verticalCrsPresent: boolean;
  localEngineeringCrsName: string;
}

export interface SpatialNode {
  nodeId: bigint;
  parentNodeId: bigint;
  lodLevel: number;
  childMask: number;
  bounds: Box3Big;
  pointCount: number;
  pointTileBlockUuid: string;
  pointTilePayloadOffset: number;
  pointTilePayloadSize: number;
  flags: bigint;
}

export interface SpatialIndex {
  versionMajor: number;
  versionMinor: number;
  flags: bigint;
  rootBounds: Box3Big;
  nodes: SpatialNode[];
}

export interface AttributeDescriptor {
  name: string;
  type: AttributeType;
  componentCount: number;
  unit: string;
  scale: { numerator: bigint; denominator: bigint };
  offset: bigint;
}

export interface AttributeSchema {
  schemaId: number;
  versionMajor: number;
  versionMinor: number;
  attributes: AttributeDescriptor[];
}

export interface CompressionDescriptor {
  codec: CompressionCodec;
  uncompressedSize: number;
  compressedSize: number;
  flags: bigint;
}

export interface PointTileHeader {
  versionMajor: number;
  versionMinor: number;
  flags: bigint;
  pointCount: number;
  schemaId: number;
  positionDeltaType: PositionDeltaType;
  streamCount: number;
  tileOrigin: Vec3Big;
  bboxMinDelta: Vec3Big;
  bboxMaxDelta: Vec3Big;
}

export interface DecodedAttributeStream {
  name: string;
  componentIndex: number;
  type: AttributeType;
  values:
    | Float64Array
    | Int32Array
    | Uint32Array
    | Int16Array
    | Uint16Array
    | Int8Array
    | Uint8Array
    | Float32Array;
}

export interface DecodedPointTile {
  descriptor: BlockDescriptor;
  header: PointTileHeader;
  schema: AttributeSchema;
  compression: CompressionDescriptor[];
  x: Float64Array | Int32Array;
  y: Float64Array | Int32Array;
  z: Float64Array | Int32Array;
  attributes: DecodedAttributeStream[];
}

export interface LoadedPointCloud {
  positions: Float32Array;
  colors: Uint32Array;
  pointCount: number;
  bounds: { min: [number, number, number]; max: [number, number, number] };
  renderOrigin: Vec3Big;
  tileBounds: Array<{
    uuid: string;
    pointCount: number;
    lodLevel?: number;
    min: [number, number, number];
    max: [number, number, number];
  }>;
  tiles: DecodedPointTile[];
  attributeNames: string[];
  customAttribute?: string;
  cacheStats?: TileCacheStats;
  colorRangeCache?: {
    height: [number, number];
    attributes: Map<string, [number, number]>;
    rgbScale?: number;
  };
}

export interface TileCacheStats {
  maxLoadedPoints: number;
  maxResidentTiles: number;
  visibleTiles: number;
  residentTiles: number;
  coverageSampling: boolean;
  coverageTiles: number;
  coverageSourceTiles: number;
  sampleStride: number;
  sourcePointCount: number;
  selectedSourcePointCount: number;
  selectedPayloadBytes: number;
  overviewPayloadBudgetBytes: number;
  queuedTiles: number;
  loadingTiles: number;
  evictedTiles: number;
  loadedPoints: number;
  lodMode: LodMode;
  decodedCacheHits: number;
  decodedCacheMisses: number;
  decodedCacheEvictions: number;
  decodedCacheTiles: number;
  decodedCachePoints: number;
}

export type LodMode = "auto" | "full" | "coarse";

export interface OpxDataset {
  fileName: string;
  fileSize: number;
  buffer?: ArrayBuffer;
  readRange(offset: number, size: number): Promise<ArrayBuffer>;
  superblock: Superblock;
  rootDirectory: RootDirectory;
  metadata: MetadataEntry[];
  crs?: CrsSummary;
  spatialIndex?: SpatialIndex;
  pointTileDescriptors: BlockDescriptor[];
}

export function blockTypeName(blockType: number): string {
  switch (blockType) {
    case BlockType.Superblock:
      return "Superblock";
    case BlockType.Crs:
      return "CRS";
    case BlockType.SceneGraph:
      return "SceneGraph";
    case BlockType.SpatialIndex:
      return "SpatialIndex";
    case BlockType.PointTile:
      return "PointTile";
    case BlockType.Image:
      return "Image";
    case BlockType.VectorLayer:
      return "VectorLayer";
    case BlockType.ControlPoints:
      return "ControlPoints";
    case BlockType.Grid:
      return "Grid";
    case BlockType.Metadata:
      return "Metadata";
    case BlockType.LodSummary:
      return "LodSummary";
    case BlockType.Transform:
      return "Transform";
    case BlockType.Integrity:
      return "Integrity";
    case BlockType.GeodeticMetadata:
      return "GeodeticMetadata";
    case BlockType.Quality:
      return "Quality";
    case BlockType.SensorObservation:
      return "SensorObservation";
    case BlockType.Extension:
      return "Extension";
    default:
      return `Unknown(0x${blockType.toString(16).padStart(4, "0")})`;
  }
}

export function attributeTypeSize(type: AttributeType): number {
  switch (type) {
    case AttributeType.Int8:
    case AttributeType.UInt8:
      return 1;
    case AttributeType.Int16:
    case AttributeType.UInt16:
      return 2;
    case AttributeType.Int32:
    case AttributeType.UInt32:
    case AttributeType.Float32:
      return 4;
    case AttributeType.Int64:
    case AttributeType.UInt64:
    case AttributeType.Float64:
      return 8;
    default:
      throw new Error(`Unsupported attribute type ${type}`);
  }
}

export function compressionCodecName(codec: CompressionCodec): string {
  switch (codec) {
    case CompressionCodec.None:
      return "None";
    case CompressionCodec.RleUInt8:
      return "RleUInt8";
    case CompressionCodec.Zstd:
      return "Zstd";
    default:
      return `Unknown(${codec})`;
  }
}
