import { Camera } from "./camera";

export class FlyControls {
  private readonly keys = new Set<string>();
  private lastTime = performance.now();

  constructor(private readonly camera: Camera) {
    window.addEventListener("keydown", (event) => this.keys.add(event.key.toLowerCase()));
    window.addEventListener("keyup", (event) => this.keys.delete(event.key.toLowerCase()));
  }

  update(): boolean {
    const now = performance.now();
    const dt = Math.min(0.1, (now - this.lastTime) / 1000);
    this.lastTime = now;
    const speed = Math.max(this.camera.distance * 0.65, 1) * dt;
    let forward = 0;
    let right = 0;
    let up = 0;
    if (this.keys.has("w")) forward += speed;
    if (this.keys.has("s")) forward -= speed;
    if (this.keys.has("d")) right += speed;
    if (this.keys.has("a")) right -= speed;
    if (this.keys.has("e")) up += speed;
    if (this.keys.has("q")) up -= speed;
    if (forward !== 0 || right !== 0 || up !== 0) {
      this.camera.moveLocal(forward, right, up);
      return true;
    }
    return false;
  }
}
