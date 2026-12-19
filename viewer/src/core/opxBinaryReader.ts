const textDecoder = new TextDecoder("utf-8", { fatal: false });

export class OpxParseError extends Error {
  constructor(message: string) {
    super(message);
    this.name = "OpxParseError";
  }
}

export class OpxBinaryReader {
  private readonly view: DataView;
  private cursor: number;
  readonly start: number;
  readonly end: number;

  constructor(buffer: ArrayBuffer, start = 0, length = buffer.byteLength - start) {
    if (start < 0 || length < 0 || start + length > buffer.byteLength) {
      throw new OpxParseError("Reader range is outside the OPX buffer.");
    }
    this.view = new DataView(buffer);
    this.start = start;
    this.cursor = start;
    this.end = start + length;
  }

  get offset(): number {
    return this.cursor;
  }

  get remaining(): number {
    return this.end - this.cursor;
  }

  align8(context = "payload"): void {
    const aligned = alignTo8(this.cursor);
    if (aligned > this.end) {
      throw new OpxParseError(`Truncated ${context} alignment padding.`);
    }
    this.cursor = aligned;
  }

  readMagic(expected: string, context: string): void {
    const magic = this.readAscii(expected.length);
    if (magic !== expected) {
      throw new OpxParseError(`${context} magic must be ${JSON.stringify(expected)}.`);
    }
  }

  readAscii(byteCount: number): string {
    const bytes = this.readBytes(byteCount);
    return Array.from(bytes, (byte) => String.fromCharCode(byte)).join("");
  }

  readUint8(): number {
    this.ensure(1, "uint8");
    const value = this.view.getUint8(this.cursor);
    this.cursor += 1;
    return value;
  }

  readUint16(): number {
    this.ensure(2, "uint16");
    const value = this.view.getUint16(this.cursor, true);
    this.cursor += 2;
    return value;
  }

  readUint32(): number {
    this.ensure(4, "uint32");
    const value = this.view.getUint32(this.cursor, true);
    this.cursor += 4;
    return value;
  }

  readInt32(): number {
    this.ensure(4, "int32");
    const value = this.view.getInt32(this.cursor, true);
    this.cursor += 4;
    return value;
  }

  readUint64(): bigint {
    this.ensure(8, "uint64");
    const value = this.view.getBigUint64(this.cursor, true);
    this.cursor += 8;
    return value;
  }

  readInt64(): bigint {
    this.ensure(8, "int64");
    const value = this.view.getBigInt64(this.cursor, true);
    this.cursor += 8;
    return value;
  }

  readFloat64(): number {
    this.ensure(8, "float64");
    const value = this.view.getFloat64(this.cursor, true);
    this.cursor += 8;
    return value;
  }

  readBytes(byteCount: number): Uint8Array {
    this.ensure(byteCount, "bytes");
    const bytes = new Uint8Array(this.view.buffer, this.cursor, byteCount);
    this.cursor += byteCount;
    // Parsing is read-only and the source ArrayBuffer outlives this reader.
    // Returning a view avoids copying every PointTile stream before decoding.
    return bytes;
  }

  readPaddedString(context: string): string {
    const length = safeNumber(this.readUint64(), `${context} string length`);
    const bytes = this.readBytes(length);
    this.align8(`${context} string`);
    return textDecoder.decode(bytes);
  }

  private ensure(byteCount: number, context: string): void {
    if (byteCount < 0 || this.cursor + byteCount > this.end) {
      throw new OpxParseError(`Truncated OPX ${context}.`);
    }
  }
}

export function alignTo8(value: number): number {
  return Math.ceil(value / 8) * 8;
}

export function safeNumber(value: bigint, context: string): number {
  if (value > BigInt(Number.MAX_SAFE_INTEGER)) {
    throw new OpxParseError(`${context} exceeds JavaScript's safe integer range.`);
  }
  return Number(value);
}

export function uuidToString(bytes: Uint8Array): string {
  if (bytes.length !== 16) {
    throw new OpxParseError("UUID must contain 16 bytes.");
  }
  const hex = Array.from(bytes, (byte) => byte.toString(16).padStart(2, "0")).join("");
  return `${hex.slice(0, 8)}-${hex.slice(8, 12)}-${hex.slice(12, 16)}-${hex.slice(16, 20)}-${hex.slice(20)}`;
}

export function bigintVectorToLabel(vector: { x: bigint; y: bigint; z: bigint }): string {
  return `${vector.x.toString()}, ${vector.y.toString()}, ${vector.z.toString()}`;
}
