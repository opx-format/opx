import { length, subtract, type Vec3 } from "../utils/math";

export interface MeasurementState {
  enabled: boolean;
  points: Vec3[];
}

export function distanceBetween(a: Vec3, b: Vec3): number {
  return length(subtract(b, a));
}

export function polylineLength(points: Vec3[]): number {
  let total = 0;
  for (let i = 1; i < points.length; i += 1) {
    total += distanceBetween(points[i - 1], points[i]);
  }
  return total;
}

export function formatDistance(value: number, unit = "units"): string {
  return `${value.toLocaleString(undefined, { maximumFractionDigits: 3 })} ${unit}`;
}
