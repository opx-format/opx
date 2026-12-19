import type { DecodedPointTile, LoadedPointCloud } from "./opxTypes";

export interface ViewerLayer {
  id: string;
  name: string;
  visible: boolean;
  pointCount: number;
  tileUuids: string[];
}

export function createLayerModel(tiles: DecodedPointTile[], existing?: ViewerLayer[]): ViewerLayer[] {
  const previous = new Map((existing ?? []).map((layer) => [layer.id, layer.visible]));
  const byScan = new Map<string, ViewerLayer>();
  for (const tile of tiles) {
    const scanId = scanIdForTile(tile);
    const id = scanId ? `scan:${scanId}` : "all";
    const name = scanId ? `Scan ${scanId}` : "All points";
    const layer = byScan.get(id) ?? { id, name, visible: previous.get(id) ?? true, pointCount: 0, tileUuids: [] };
    layer.pointCount += tile.header.pointCount;
    layer.tileUuids.push(tile.descriptor.uuid);
    byScan.set(id, layer);
  }
  return Array.from(byScan.values()).sort((left, right) => left.name.localeCompare(right.name));
}

export function filterTilesByLayers(tiles: DecodedPointTile[], layers: ViewerLayer[]): DecodedPointTile[] {
  const visible = new Set(layers.filter((layer) => layer.visible).flatMap((layer) => layer.tileUuids));
  return tiles.filter((tile) => visible.has(tile.descriptor.uuid));
}

export function layerSummary(pointCloud?: LoadedPointCloud, layers: ViewerLayer[] = []): string {
  if (!pointCloud) return "No point layers loaded.";
  const visibleCount = layers.filter((layer) => layer.visible).length;
  return `${visibleCount.toLocaleString()} of ${layers.length.toLocaleString()} layer(s) visible`;
}

function scanIdForTile(tile: DecodedPointTile): string | undefined {
  const stream = tile.attributes.find((attribute) => attribute.name === "scan_id" && attribute.componentIndex === 0);
  return stream ? String(Number(stream.values[0])) : undefined;
}
