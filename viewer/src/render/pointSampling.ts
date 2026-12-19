export const DEFAULT_INTERACTIVE_POINT_BUDGET = 200_000;
export const DEFAULT_SOFTWARE_POINT_BUDGET = 120_000;
export const INTERACTIVE_SOFTWARE_POINT_BUDGET = 40_000;
export const DEFAULT_RENDER_PIXEL_RATIO_CAP = 2;
export const INTERACTIVE_RENDER_PIXEL_RATIO_CAP = 1;

export function pointDrawStride(
  pointCount: number,
  interactionActive: boolean,
  budget = DEFAULT_INTERACTIVE_POINT_BUDGET
): number {
  if (!interactionActive || !Number.isFinite(pointCount) || pointCount <= 0) return 1;
  const normalizedBudget =
    Number.isFinite(budget) && budget > 0
      ? Math.max(1, Math.floor(budget))
      : DEFAULT_INTERACTIVE_POINT_BUDGET;
  return Math.max(1, Math.ceil(pointCount / normalizedBudget));
}

export function softwarePointDrawStride(
  pointCount: number,
  interactionActive: boolean,
  idleBudget = DEFAULT_SOFTWARE_POINT_BUDGET,
  interactiveBudget = INTERACTIVE_SOFTWARE_POINT_BUDGET
): number {
  if (!Number.isFinite(pointCount) || pointCount <= 0) return 1;
  const requestedBudget = interactionActive ? interactiveBudget : idleBudget;
  const fallbackBudget = interactionActive
    ? INTERACTIVE_SOFTWARE_POINT_BUDGET
    : DEFAULT_SOFTWARE_POINT_BUDGET;
  const normalizedBudget = Number.isFinite(requestedBudget) && requestedBudget > 0
    ? Math.max(1, Math.floor(requestedBudget))
    : fallbackBudget;
  return Math.max(1, Math.ceil(pointCount / normalizedBudget));
}

export function renderPixelRatio(
  devicePixelRatio: number,
  interactionActive: boolean
): number {
  const normalized = Number.isFinite(devicePixelRatio) && devicePixelRatio > 0
    ? devicePixelRatio
    : 1;
  return Math.min(
    normalized,
    interactionActive
      ? INTERACTIVE_RENDER_PIXEL_RATIO_CAP
      : DEFAULT_RENDER_PIXEL_RATIO_CAP
  );
}

export function softwareRenderPixelRatio(devicePixelRatio: number): number {
  const normalized = Number.isFinite(devicePixelRatio) && devicePixelRatio > 0
    ? devicePixelRatio
    : 1;
  return Math.min(normalized, INTERACTIVE_RENDER_PIXEL_RATIO_CAP);
}
