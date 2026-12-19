export interface OpxRangeReader {
  readonly size: number;
  read(offset: number, size: number): Promise<ArrayBuffer>;
}

export class OpxFileRangeReader implements OpxRangeReader {
  readonly size: number;

  constructor(private readonly file: File) {
    this.size = file.size;
  }

  async read(offset: number, size: number): Promise<ArrayBuffer> {
    validateRange(offset, size, this.size);
    return this.file.slice(offset, offset + size).arrayBuffer();
  }
}

export class OpxMemoryRangeReader implements OpxRangeReader {
  readonly size: number;

  constructor(private readonly buffer: ArrayBuffer) {
    this.size = buffer.byteLength;
  }

  async read(offset: number, size: number): Promise<ArrayBuffer> {
    validateRange(offset, size, this.size);
    return this.buffer.slice(offset, offset + size);
  }
}

export class OpxDesktopRangeReader implements OpxRangeReader {
  readonly size: number;

  constructor(
    private readonly fileId: string,
    size: number
  ) {
    this.size = size;
  }

  async read(offset: number, size: number): Promise<ArrayBuffer> {
    validateRange(offset, size, this.size);
    if (!window.opxDesktop) {
      throw new Error("OPX desktop range reader is unavailable.");
    }
    return window.opxDesktop.readRange(this.fileId, offset, size);
  }
}

export function validateRange(offset: number, size: number, fileSize: number): void {
  if (!Number.isInteger(offset) || !Number.isInteger(size) || offset < 0 || size < 0) {
    throw new Error("OPX range read offset and size must be non-negative integers.");
  }
  if (offset + size > fileSize) {
    throw new Error(`OPX range read ${offset}:${size} exceeds file size ${fileSize}.`);
  }
}
