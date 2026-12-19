import {
  BlockType,
  OPX_BLOCK_DESCRIPTOR_SIZE,
  OPX_ROOT_DIRECTORY_HEADER_SIZE,
  OPX_SUPERBLOCK_SIZE,
  blockTypeName,
  type BlockDescriptor,
  type CrsSummary,
  type MetadataEntry,
  type OpxDataset,
  type RootDirectory,
  type SpatialIndex,
  type SpatialNode,
  type Superblock
} from "./opxTypes";
import { OpxBinaryReader, OpxParseError, safeNumber, uuidToString } from "./opxBinaryReader";
import { OpxFileRangeReader, OpxMemoryRangeReader, type OpxRangeReader } from "./opxRangeReader";

export async function openOpxDataset(file: File): Promise<OpxDataset> {
  return openOpxDatasetFromRange(file.name, new OpxFileRangeReader(file));
}

export async function openOpxDatasetFromRange(fileName: string, reader: OpxRangeReader): Promise<OpxDataset> {
  const superblockBuffer = await reader.read(0, OPX_SUPERBLOCK_SIZE);
  const superblock = parseSuperblock(superblockBuffer);
  if (superblock.fileSize !== reader.size) {
    throw new OpxParseError(
      `OPX file size mismatch: superblock says ${superblock.fileSize} bytes, range reader reports ${reader.size} bytes.`
    );
  }

  const rootHeader = await reader.read(superblock.rootDirectoryOffset, OPX_ROOT_DIRECTORY_HEADER_SIZE);
  const descriptorCount = readRootDirectoryDescriptorCount(rootHeader);
  const rootSize = OPX_ROOT_DIRECTORY_HEADER_SIZE + descriptorCount * OPX_BLOCK_DESCRIPTOR_SIZE;
  const rootBuffer = await reader.read(superblock.rootDirectoryOffset, rootSize);
  const rootDirectory = parseRootDirectory(rootBuffer, 0, reader.size);
  const pointTileDescriptors = rootDirectory.descriptors.filter(
    (descriptor) => descriptor.blockType === BlockType.PointTile
  );
  const metadataDescriptor = rootDirectory.descriptors.find((descriptor) => descriptor.blockType === BlockType.Metadata);
  const crsDescriptor = rootDirectory.descriptors.find((descriptor) => descriptor.blockType === BlockType.Crs);
  const spatialDescriptor = rootDirectory.descriptors.find((descriptor) => descriptor.blockType === BlockType.SpatialIndex);

  return {
    fileName,
    fileSize: reader.size,
    readRange: (offset, size) => reader.read(offset, size),
    superblock,
    rootDirectory,
    metadata: metadataDescriptor ? parseMetadata(await reader.read(metadataDescriptor.payloadOffset, metadataDescriptor.payloadSize)) : [],
    crs: crsDescriptor ? parseCrs(await reader.read(crsDescriptor.payloadOffset, crsDescriptor.payloadSize)) : undefined,
    spatialIndex: spatialDescriptor ? parseSpatialIndex(await reader.read(spatialDescriptor.payloadOffset, spatialDescriptor.payloadSize)) : undefined,
    pointTileDescriptors
  };
}

export function parseOpxDataset(fileName: string, buffer: ArrayBuffer): OpxDataset {
  const superblock = parseSuperblock(buffer);
  if (superblock.fileSize !== buffer.byteLength) {
    throw new OpxParseError(
      `OPX file size mismatch: superblock says ${superblock.fileSize} bytes, browser loaded ${buffer.byteLength} bytes.`
    );
  }

  const rootDirectory = parseRootDirectory(buffer, superblock.rootDirectoryOffset, buffer.byteLength);
  const pointTileDescriptors = rootDirectory.descriptors.filter(
    (descriptor) => descriptor.blockType === BlockType.PointTile
  );
  const metadataDescriptor = rootDirectory.descriptors.find((descriptor) => descriptor.blockType === BlockType.Metadata);
  const crsDescriptor = rootDirectory.descriptors.find((descriptor) => descriptor.blockType === BlockType.Crs);
  const spatialDescriptor = rootDirectory.descriptors.find((descriptor) => descriptor.blockType === BlockType.SpatialIndex);

  return {
    fileName,
    fileSize: buffer.byteLength,
    buffer,
    readRange: (offset, size) => new OpxMemoryRangeReader(buffer).read(offset, size),
    superblock,
    rootDirectory,
    metadata: metadataDescriptor ? parseMetadata(buffer, metadataDescriptor.payloadOffset, metadataDescriptor.payloadSize) : [],
    crs: crsDescriptor ? parseCrs(buffer, crsDescriptor.payloadOffset, crsDescriptor.payloadSize) : undefined,
    spatialIndex: spatialDescriptor ? parseSpatialIndex(buffer, spatialDescriptor.payloadOffset, spatialDescriptor.payloadSize) : undefined,
    pointTileDescriptors
  };
}

function parseSuperblock(buffer: ArrayBuffer): Superblock {
  if (buffer.byteLength < OPX_SUPERBLOCK_SIZE) {
    throw new OpxParseError("File is too small to contain an OPX superblock.");
  }
  const reader = new OpxBinaryReader(buffer, 0, OPX_SUPERBLOCK_SIZE);
  reader.readMagic("OPX\0", "Superblock");
  const majorVersion = reader.readUint16();
  const minorVersion = reader.readUint16();
  const headerSize = reader.readUint32();
  const padding = reader.readUint32();
  if (majorVersion !== 1 || minorVersion !== 0) {
    throw new OpxParseError(`Unsupported OPX version ${majorVersion}.${minorVersion}.`);
  }
  if (headerSize !== OPX_SUPERBLOCK_SIZE) {
    throw new OpxParseError(`Unsupported OPX superblock size ${headerSize}; expected ${OPX_SUPERBLOCK_SIZE}.`);
  }
  if (padding !== 0) {
    throw new OpxParseError("Superblock alignment padding must be zero.");
  }
  const fileSize = safeNumber(reader.readUint64(), "file_size");
  const rootDirectoryOffset = safeNumber(reader.readUint64(), "root_directory_offset");
  const spatialIndexOffset = safeNumber(reader.readUint64(), "spatial_index_offset");
  const metadataOffset = safeNumber(reader.readUint64(), "metadata_offset");
  const featureFlags = reader.readUint64();
  const uuid = uuidToString(reader.readBytes(16));
  const reserved = reader.readBytes(64);
  if (reserved.some((byte) => byte !== 0)) {
    throw new OpxParseError("Superblock reserved bytes must be zero.");
  }
  if (rootDirectoryOffset === 0) {
    throw new OpxParseError("OPX Viewer requires a RootDirectory.");
  }
  return {
    majorVersion,
    minorVersion,
    headerSize,
    fileSize,
    rootDirectoryOffset,
    spatialIndexOffset,
    metadataOffset,
    featureFlags,
    uuid
  };
}

function readRootDirectoryDescriptorCount(buffer: ArrayBuffer): number {
  const reader = new OpxBinaryReader(buffer, 0, OPX_ROOT_DIRECTORY_HEADER_SIZE);
  reader.readMagic("OPXD", "RootDirectory");
  reader.readUint16();
  reader.readUint16();
  return reader.readUint32();
}

function parseRootDirectory(buffer: ArrayBuffer, offset: number, fileSize: number): RootDirectory {
  const reader = new OpxBinaryReader(buffer, offset);
  reader.readMagic("OPXD", "RootDirectory");
  const versionMajor = reader.readUint16();
  const versionMinor = reader.readUint16();
  const descriptorCount = reader.readUint32();
  const padding = reader.readUint32();
  if (versionMajor !== 1 || versionMinor !== 0) {
    throw new OpxParseError(`Unsupported RootDirectory version ${versionMajor}.${versionMinor}.`);
  }
  if (padding !== 0) {
    throw new OpxParseError("RootDirectory alignment padding must be zero.");
  }
  const expectedSize = OPX_ROOT_DIRECTORY_HEADER_SIZE + descriptorCount * OPX_BLOCK_DESCRIPTOR_SIZE;
  if (offset + expectedSize > buffer.byteLength) {
    throw new OpxParseError("Truncated RootDirectory descriptor array.");
  }
  const descriptors: BlockDescriptor[] = [];
  for (let i = 0; i < descriptorCount; i += 1) {
    const blockType = reader.readUint32();
    const versionMajorDescriptor = reader.readUint16();
    const versionMinorDescriptor = reader.readUint16();
    const payloadOffset = safeNumber(reader.readUint64(), "block payload_offset");
    const payloadSize = safeNumber(reader.readUint64(), "block payload_size");
    const flags = reader.readUint64();
    const uuid = uuidToString(reader.readBytes(16));
    if (payloadOffset + payloadSize > fileSize) {
      throw new OpxParseError(`${blockTypeName(blockType)} block range exceeds the file size.`);
    }
    descriptors.push({
      blockType,
      blockTypeName: blockTypeName(blockType),
      versionMajor: versionMajorDescriptor,
      versionMinor: versionMinorDescriptor,
      payloadOffset,
      payloadSize,
      flags,
      uuid
    });
  }
  return { versionMajor, versionMinor, descriptors };
}

function parseMetadata(buffer: ArrayBuffer, offset = 0, size = buffer.byteLength): MetadataEntry[] {
  const reader = new OpxBinaryReader(buffer, offset, size);
  reader.readMagic("OPXM", "Metadata");
  const versionMajor = reader.readUint16();
  const versionMinor = reader.readUint16();
  const flags = reader.readUint64();
  const entryCount = safeNumber(reader.readUint64(), "metadata entry_count");
  if (versionMajor !== 1 || versionMinor !== 0) {
    throw new OpxParseError(`Unsupported Metadata version ${versionMajor}.${versionMinor}.`);
  }
  if (flags !== 0n) {
    throw new OpxParseError("Unsupported Metadata flags are set.");
  }

  const entries: MetadataEntry[] = [];
  for (let i = 0; i < entryCount; i += 1) {
    const key = reader.readPaddedString("metadata.key");
    const valueType = reader.readUint8();
    const padding = reader.readBytes(7);
    if (padding.some((byte) => byte !== 0)) {
      throw new OpxParseError("Metadata value-type padding must be zero.");
    }
    switch (valueType) {
      case 0:
        entries.push({ key, value: null });
        break;
      case 1:
        entries.push({ key, value: reader.readPaddedString("metadata.string") });
        break;
      case 2:
        entries.push({ key, value: Number(reader.readInt64()) });
        break;
      case 3:
        entries.push({ key, value: Number(reader.readUint64()) });
        break;
      case 4:
        entries.push({ key, value: reader.readFloat64() });
        break;
      case 5: {
        const value = reader.readUint8();
        const boolPadding = reader.readBytes(7);
        if (boolPadding.some((byte) => byte !== 0)) {
          throw new OpxParseError("Metadata bool padding must be zero.");
        }
        entries.push({ key, value: value !== 0 });
        break;
      }
      default:
        throw new OpxParseError(`Unsupported Metadata value type ${valueType}.`);
    }
  }
  return entries;
}

function parseCrs(buffer: ArrayBuffer, offset = 0, size = buffer.byteLength): CrsSummary {
  const reader = new OpxBinaryReader(buffer, offset, size);
  reader.readMagic("OPXC", "CRS");
  const versionMajor = reader.readUint16();
  const versionMinor = reader.readUint16();
  const flags = reader.readUint64();
  const epsgCode = reader.readUint32();
  const epochPresent = reader.readUint8() !== 0;
  const reserved = reader.readBytes(3);
  const coordinateEpoch = reader.readFloat64();
  if (versionMajor !== 1 || versionMinor !== 0) {
    throw new OpxParseError(`Unsupported CRS version ${versionMajor}.${versionMinor}.`);
  }
  if (flags !== 0n) {
    throw new OpxParseError("Unsupported CRS flags are set.");
  }
  if (reserved.some((byte) => byte !== 0)) {
    throw new OpxParseError("CRS reserved bytes must be zero.");
  }

  for (let i = 0; i < 9; i += 1) {
    reader.readInt64();
  }
  const wkt2 = reader.readPaddedString("crs.wkt2");
  const projjson = reader.readPaddedString("crs.projjson");
  const verticalCrs = reader.readPaddedString("crs.vertical_crs");
  const localEngineeringCrsName = reader.readPaddedString("crs.local_engineering_crs_name");
  const unitName = reader.readPaddedString("crs.unit_name");

  return {
    versionMajor,
    versionMinor,
    epsgCode,
    coordinateEpoch: epochPresent ? coordinateEpoch : undefined,
    unitName,
    wkt2Present: wkt2.length > 0,
    projjsonPresent: projjson.length > 0,
    verticalCrsPresent: verticalCrs.length > 0,
    localEngineeringCrsName
  };
}

function parseSpatialIndex(buffer: ArrayBuffer, offset = 0, size = buffer.byteLength): SpatialIndex {
  const reader = new OpxBinaryReader(buffer, offset, size);
  reader.readMagic("OPXI", "SpatialIndex");
  const versionMajor = reader.readUint16();
  const versionMinor = reader.readUint16();
  const flags = reader.readUint64();
  const nodeCount = safeNumber(reader.readUint64(), "spatial node_count");
  if (versionMajor !== 1 || versionMinor !== 0) {
    throw new OpxParseError(`Unsupported SpatialIndex version ${versionMajor}.${versionMinor}.`);
  }
  if (flags !== 0n) {
    throw new OpxParseError("Unsupported SpatialIndex flags are set.");
  }
  const rootBounds = { min: readVec3Big(reader), max: readVec3Big(reader) };
  const nodes: SpatialNode[] = [];
  for (let i = 0; i < nodeCount; i += 1) {
    nodes.push({
      nodeId: reader.readUint64(),
      parentNodeId: reader.readUint64(),
      lodLevel: reader.readUint32(),
      childMask: reader.readUint32(),
      bounds: { min: readVec3Big(reader), max: readVec3Big(reader) },
      pointCount: safeNumber(reader.readUint64(), "spatial node point_count"),
      pointTileBlockUuid: uuidToString(reader.readBytes(16)),
      pointTilePayloadOffset: safeNumber(reader.readUint64(), "spatial node point_tile_payload_offset"),
      pointTilePayloadSize: safeNumber(reader.readUint64(), "spatial node point_tile_payload_size"),
      flags: reader.readUint64()
    });
  }
  return { versionMajor, versionMinor, flags, rootBounds, nodes };
}

function readVec3Big(reader: OpxBinaryReader): { x: bigint; y: bigint; z: bigint } {
  return { x: reader.readInt64(), y: reader.readInt64(), z: reader.readInt64() };
}
