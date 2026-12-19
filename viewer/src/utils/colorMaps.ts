const CLASSIFICATION_COLORS: Readonly<Record<number, readonly [number, number, number]>> = {
  0: [0.65, 0.65, 0.65],
  1: [0.85, 0.85, 0.85],
  2: [0.47, 0.76, 0.34],
  3: [0.45, 0.62, 0.33],
  4: [0.3, 0.52, 0.26],
  5: [0.17, 0.42, 0.2],
  6: [0.78, 0.28, 0.22],
  7: [0.9, 0.85, 0.3],
  8: [0.62, 0.74, 0.93],
  9: [0.24, 0.48, 0.9],
  17: [0.72, 0.58, 0.42],
  18: [0.62, 0.42, 0.26]
};

const DEFAULT_CLASSIFICATION_COLOR: readonly [number, number, number] = [0.85, 0.58, 0.25];
const PACKED_DEFAULT_CLASSIFICATION_COLOR = packRgba8(
  DEFAULT_CLASSIFICATION_COLOR[0],
  DEFAULT_CLASSIFICATION_COLOR[1],
  DEFAULT_CLASSIFICATION_COLOR[2]
);
const PACKED_CLASSIFICATION_COLORS = makePackedClassificationColors();
const UINT16_TO_UINT8 = makeUint16ToUint8();
const PACKED_HEIGHT_COLORS = makePackedHeightColors(4096);

export function rgb16ToFloat(red: number, green: number, blue: number): [number, number, number] {
  return [clamp01(red / 65535), clamp01(green / 65535), clamp01(blue / 65535)];
}

export function grayscale(value: number, maxValue: number): [number, number, number] {
  const level = clamp01(value / Math.max(maxValue, 1));
  return [level, level, level];
}

export function colorForClassification(classification: number): [number, number, number] {
  const color = CLASSIFICATION_COLORS[Math.trunc(classification)] ?? DEFAULT_CLASSIFICATION_COLOR;
  return [color[0], color[1], color[2]];
}

export function packedRgb(red: number, green: number, blue: number, scale: number): number {
  if (scale === 65535 && Number.isInteger(red) && Number.isInteger(green) && Number.isInteger(blue)) {
    return packRgbaBytes(
      UINT16_TO_UINT8[Math.max(0, Math.min(65535, red))],
      UINT16_TO_UINT8[Math.max(0, Math.min(65535, green))],
      UINT16_TO_UINT8[Math.max(0, Math.min(65535, blue))]
    );
  }
  if (scale === 255 && Number.isInteger(red) && Number.isInteger(green) && Number.isInteger(blue)) {
    return packRgbaBytes(
      Math.max(0, Math.min(255, red)),
      Math.max(0, Math.min(255, green)),
      Math.max(0, Math.min(255, blue))
    );
  }
  const divisor = Math.max(scale, 1);
  return packRgba8(red / divisor, green / divisor, blue / divisor);
}

export function packedGrayscale(value: number, maxValue: number): number {
  const level = clamp01(value / Math.max(maxValue, 1));
  const packedLevel = packUnorm8(level);
  return packRgbaBytes(packedLevel, packedLevel, packedLevel);
}

export function packedClassification(classification: number): number {
  const index = Math.trunc(classification);
  return index >= 0 && index < PACKED_CLASSIFICATION_COLORS.length
    ? PACKED_CLASSIFICATION_COLORS[index]
    : PACKED_DEFAULT_CLASSIFICATION_COLOR;
}

export function packedHeight(value: number, min: number, max: number): number {
  const t = clamp01((value - min) / Math.max(max - min, 1e-6));
  return PACKED_HEIGHT_COLORS[Math.round(t * (PACKED_HEIGHT_COLORS.length - 1))];
}

function packedHeightNormalized(t: number): number {
  if (t < 0.25) return packedLerp(0.09, 0.27, 0.54, 0.0, 0.62, 0.74, t / 0.25);
  if (t < 0.5) return packedLerp(0.0, 0.62, 0.74, 0.42, 0.78, 0.36, (t - 0.25) / 0.25);
  if (t < 0.75) return packedLerp(0.42, 0.78, 0.36, 0.96, 0.76, 0.26, (t - 0.5) / 0.25);
  return packedLerp(0.96, 0.76, 0.26, 0.88, 0.26, 0.2, (t - 0.75) / 0.25);
}

function packedLerp(
  ar: number,
  ag: number,
  ab: number,
  br: number,
  bg: number,
  bb: number,
  t: number
): number {
  return packRgba8(ar + (br - ar) * t, ag + (bg - ag) * t, ab + (bb - ab) * t);
}

function packRgba8(red: number, green: number, blue: number): number {
  const r = packUnorm8(red);
  const g = packUnorm8(green);
  const b = packUnorm8(blue);
  return packRgbaBytes(r, g, b);
}

function packRgbaBytes(red: number, green: number, blue: number): number {
  return (red | (green << 8) | (blue << 16) | (255 << 24)) >>> 0;
}

function makePackedClassificationColors(): Uint32Array {
  const colors = new Uint32Array(256);
  colors.fill(PACKED_DEFAULT_CLASSIFICATION_COLOR);
  for (const [classification, color] of Object.entries(CLASSIFICATION_COLORS)) {
    colors[Number(classification)] = packRgba8(color[0], color[1], color[2]);
  }
  return colors;
}

function makeUint16ToUint8(): Uint8Array {
  const values = new Uint8Array(65536);
  for (let value = 0; value < values.length; value += 1) {
    values[value] = Math.round((value / 65535) * 255);
  }
  return values;
}

function makePackedHeightColors(size: number): Uint32Array {
  const colors = new Uint32Array(Math.max(2, size));
  for (let index = 0; index < colors.length; index += 1) {
    colors[index] = packedHeightNormalized(index / (colors.length - 1));
  }
  return colors;
}

function packUnorm8(value: number): number {
  if (!Number.isFinite(value)) return 255;
  return Math.max(0, Math.min(255, Math.round(clamp01(value) * 255)));
}

export function colorFromHeight(value: number, min: number, max: number): [number, number, number] {
  const t = clamp01((value - min) / Math.max(max - min, 1e-6));
  if (t < 0.25) return lerpColor([0.09, 0.27, 0.54], [0.0, 0.62, 0.74], t / 0.25);
  if (t < 0.5) return lerpColor([0.0, 0.62, 0.74], [0.42, 0.78, 0.36], (t - 0.25) / 0.25);
  if (t < 0.75) return lerpColor([0.42, 0.78, 0.36], [0.96, 0.76, 0.26], (t - 0.5) / 0.25);
  return lerpColor([0.96, 0.76, 0.26], [0.88, 0.26, 0.2], (t - 0.75) / 0.25);
}

function lerpColor(a: [number, number, number], b: [number, number, number], t: number): [number, number, number] {
  return [a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t];
}

function clamp01(value: number): number {
  return Math.min(1, Math.max(0, value));
}
