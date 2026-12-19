import { add, boundsCenter, boundsRadius, lookAt, multiplyMat4, normalize, perspective, scale, subtract, type Mat4, type Vec3 } from "../utils/math";

export class Camera {
  target: Vec3 = [0, 0, 0];
  yaw = Math.PI / 4;
  pitch = Math.PI / 5;
  distance = 100;
  fovRadians = Math.PI / 4;
  near = 0.1;
  far = 1000000;

  frameBounds(bounds: { min: Vec3; max: Vec3 }): void {
    this.target = boundsCenter(bounds);
    this.distance = Math.max(boundsRadius(bounds) * 2.6, 10);
    this.near = Math.max(this.distance / 10000, 0.01);
    this.far = Math.max(this.distance * 100, 1000);
  }

  reset(bounds?: { min: Vec3; max: Vec3 }): void {
    this.yaw = Math.PI / 4;
    this.pitch = Math.PI / 5;
    if (bounds) {
      this.frameBounds(bounds);
    }
  }

  viewTop(bounds?: { min: Vec3; max: Vec3 }): void {
    this.yaw = 0;
    this.pitch = Math.PI / 2 - 0.001;
    if (bounds) this.frameBounds(bounds);
  }

  viewFront(bounds?: { min: Vec3; max: Vec3 }): void {
    this.yaw = -Math.PI / 2;
    this.pitch = 0;
    if (bounds) this.frameBounds(bounds);
  }

  viewSide(bounds?: { min: Vec3; max: Vec3 }): void {
    this.yaw = 0;
    this.pitch = 0;
    if (bounds) this.frameBounds(bounds);
  }

  eye(): Vec3 {
    const cosPitch = Math.cos(this.pitch);
    return [
      this.target[0] + this.distance * cosPitch * Math.cos(this.yaw),
      this.target[1] + this.distance * cosPitch * Math.sin(this.yaw),
      this.target[2] + this.distance * Math.sin(this.pitch)
    ];
  }

  viewProjection(aspect: number): Mat4 {
    return multiplyMat4(perspective(this.fovRadians, Math.max(aspect, 0.01), this.near, this.far), lookAt(this.eye(), this.target, [0, 0, 1]));
  }

  orbit(deltaX: number, deltaY: number): void {
    this.yaw += deltaX * 0.006;
    this.pitch = clamp(this.pitch + deltaY * 0.006, -Math.PI * 0.48, Math.PI * 0.48);
  }

  dolly(delta: number): void {
    this.distance = Math.max(0.01, this.distance * Math.exp(delta * 0.0015));
  }

  pan(deltaX: number, deltaY: number): void {
    const eye = this.eye();
    const forward = normalize(subtract(this.target, eye));
    const right = normalize([forward[1], -forward[0], 0]);
    const up: Vec3 = [0, 0, 1];
    const amount = this.distance * 0.0015;
    this.target = add(this.target, add(scale(right, deltaX * amount), scale(up, deltaY * amount)));
  }

  moveLocal(forwardAmount: number, rightAmount: number, upAmount: number): void {
    const eye = this.eye();
    const forward = normalize(subtract(this.target, eye));
    const right = normalize([forward[1], -forward[0], 0]);
    const up: Vec3 = [0, 0, 1];
    this.target = add(this.target, add(add(scale(forward, forwardAmount), scale(right, rightAmount)), scale(up, upAmount)));
  }
}

function clamp(value: number, min: number, max: number): number {
  return Math.min(max, Math.max(min, value));
}
