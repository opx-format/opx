import { Camera } from "./camera";

export class OrbitControls {
  private dragging = false;
  private pointerId: number | undefined;
  private lastX = 0;
  private lastY = 0;
  private dragDistance = 0;
  private suppressNextClick = false;

  constructor(
    private readonly canvas: HTMLCanvasElement,
    private readonly camera: Camera,
    private readonly onChange: () => void = () => {}
  ) {
    canvas.addEventListener("pointerdown", (event) => this.onPointerDown(event));
    canvas.addEventListener("pointermove", (event) => this.onPointerMove(event));
    canvas.addEventListener("pointerup", (event) => this.onPointerUp(event));
    canvas.addEventListener("pointercancel", (event) => this.onPointerUp(event));
    canvas.addEventListener("lostpointercapture", () => this.onPointerLost());
    canvas.addEventListener("wheel", (event) => this.onWheel(event), { passive: false });
    canvas.addEventListener("click", (event) => this.onClick(event), true);
    canvas.addEventListener("contextmenu", (event) => event.preventDefault());
  }

  private onPointerDown(event: PointerEvent): void {
    if (this.pointerId !== undefined) return;
    event.preventDefault();
    this.canvas.focus();
    this.dragging = true;
    this.pointerId = event.pointerId;
    this.lastX = event.clientX;
    this.lastY = event.clientY;
    this.dragDistance = 0;
    this.canvas.setPointerCapture(event.pointerId);
  }

  private onPointerMove(event: PointerEvent): void {
    if (!this.dragging || event.pointerId !== this.pointerId) return;
    const dx = event.clientX - this.lastX;
    const dy = event.clientY - this.lastY;
    this.lastX = event.clientX;
    this.lastY = event.clientY;
    this.dragDistance += Math.hypot(dx, dy);
    if (event.shiftKey || (event.buttons & 2) !== 0 || (event.buttons & 4) !== 0) {
      this.camera.pan(-dx, dy);
    } else {
      this.camera.orbit(dx, dy);
    }
    this.onChange();
  }

  private onPointerUp(event: PointerEvent): void {
    if (event.pointerId !== this.pointerId) return;
    this.suppressNextClick = this.dragDistance >= 4;
    this.dragging = false;
    this.pointerId = undefined;
    if (this.canvas.hasPointerCapture(event.pointerId)) {
      this.canvas.releasePointerCapture(event.pointerId);
    }
  }

  private onPointerLost(): void {
    this.dragging = false;
    this.pointerId = undefined;
  }

  private onWheel(event: WheelEvent): void {
    event.preventDefault();
    this.camera.dolly(normalizeWheelDelta(event));
    this.onChange();
  }

  private onClick(event: MouseEvent): void {
    if (!this.suppressNextClick) return;
    this.suppressNextClick = false;
    event.preventDefault();
    event.stopImmediatePropagation();
  }
}

export function normalizeWheelDelta(event: Pick<WheelEvent, "deltaY" | "deltaMode">): number {
  const pixels = event.deltaMode === 1
    ? event.deltaY * 16
    : event.deltaMode === 2
      ? event.deltaY * 240
      : event.deltaY;
  return Math.max(-240, Math.min(240, pixels));
}
