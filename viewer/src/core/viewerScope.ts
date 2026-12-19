import type { LoadedPointCloud, OpxDataset } from "./opxTypes";

export interface ViewerScopeSummary {
  mode: "overview" | "detail-cache" | "full";
  label: string;
  detail: string;
  isPartial: boolean;
}

export function summarizeViewerScope(dataset?: OpxDataset, pointCloud?: LoadedPointCloud): ViewerScopeSummary | undefined {
  if (!dataset || !pointCloud) {
    return undefined;
  }

  const stats = pointCloud.cacheStats;
  const totalTiles = stats?.coverageSourceTiles || dataset.pointTileDescriptors.length || pointCloud.tiles.length;
  const loadedTiles = stats?.coverageSampling ? stats.coverageTiles : pointCloud.tiles.length;
  const sourcePoints = stats?.sourcePointCount || pointCloud.pointCount;
  const selectedSourcePoints = stats?.selectedSourcePointCount || pointCloud.pointCount;

  if (stats?.coverageSampling) {
    const tileText =
      loadedTiles < totalTiles
        ? `${formatCount(loadedTiles)} of ${formatCount(totalTiles)} spatial tile(s)`
        : `all ${formatCount(totalTiles)} spatial tile(s)`;
    return {
      mode: "overview",
      label: "Budgeted overview",
      detail:
        `Showing ${formatCount(pointCloud.pointCount)} rendered overview point(s), sampled every ` +
        `${formatCount(stats.sampleStride)} point(s) from ${formatCount(selectedSourcePoints)} selected / ` +
        `${formatCount(sourcePoints)} source point(s) across ${tileText}. ` +
        "This is a fast preview, not a partial conversion. Nearby tiles refresh after camera movement; increase Point budget/Resident tiles or switch LOD mode to Full for more detail.",
      isPartial: true
    };
  }

  const partialTileSet =
    totalTiles > 0 &&
    (pointCloud.tiles.length < totalTiles || (stats?.queuedTiles ?? 0) > 0 || (stats?.evictedTiles ?? 0) > 0);
  if (partialTileSet) {
    return {
      mode: "detail-cache",
      label: "View-dependent detail cache",
      detail:
        `Showing ${formatCount(pointCloud.pointCount)} resident point(s) from ${formatCount(pointCloud.tiles.length)} of ` +
        `${formatCount(totalTiles)} tile(s). This cache follows the camera and current budgets; it does not mean the OPX file is incomplete. ` +
        "Move the camera, use Fit, raise Resident tiles/Point budget, or switch LOD mode to Full to inspect more tiles.",
      isPartial: true
    };
  }

  return {
    mode: "full",
    label: "Full selected detail",
    detail: `Showing ${formatCount(pointCloud.pointCount)} point(s) from all ${formatCount(pointCloud.tiles.length)} loaded tile(s).`,
    isPartial: false
  };
}

function formatCount(value: number): string {
  return Number.isFinite(value) ? Math.max(0, Math.floor(value)).toLocaleString() : "unknown";
}
