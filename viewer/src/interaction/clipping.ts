import type { Vec3 } from "../utils/math";

export interface ClippingState {
  enabled: boolean;
  invert: boolean;
  min: Vec3;
  max: Vec3;
}

export function defaultClippingState(bounds?: { min: Vec3; max: Vec3 }): ClippingState {
  return {
    enabled: false,
    invert: false,
    min: bounds?.min ?? [0, 0, 0],
    max: bounds?.max ?? [0, 0, 0]
  };
}

export function pointPassesClipping(point: Vec3, clipping: ClippingState): boolean {
  if (!clipping.enabled) return true;
  const inside =
    point[0] >= clipping.min[0] &&
    point[0] <= clipping.max[0] &&
    point[1] >= clipping.min[1] &&
    point[1] <= clipping.max[1] &&
    point[2] >= clipping.min[2] &&
    point[2] <= clipping.max[2];
  return clipping.invert ? !inside : inside;
}
