// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import type { DependencyGraphLayout, GraphCamera, GraphLayoutNode, GraphRect, GraphViewport } from "./GraphLayoutTypes";

/** Layouts with more nodes than this only render the nodes near the viewport. */
const NODE_CULLING_THRESHOLD = 500;

/** Fits bounds into the viewport, centered, without zooming in beyond maxScale. */
export function fitGraph(bounds: GraphRect, viewport: GraphViewport, padding = 24, maxScale = 1): GraphCamera {
   const scale = Math.min(
      maxScale,
      Math.max(1, viewport.width - padding * 2) / Math.max(1, bounds.width),
      Math.max(1, viewport.height - padding * 2) / Math.max(1, bounds.height),
   );

   return {
      x: (viewport.width - bounds.width * scale) / 2 - bounds.x * scale,
      y: (viewport.height - bounds.height * scale) / 2 - bounds.y * scale,
      k: scale,
   };
}

/** The world-space rectangle a camera shows. */
export function visibleWorldRect(camera: GraphCamera, viewport: GraphViewport): GraphRect {
   return { x: -camera.x / camera.k, y: -camera.y / camera.k, width: viewport.width / camera.k, height: viewport.height / camera.k };
}

/**
 * Returns the nodes to render. Large layouts are culled to the visible rectangle plus a world-space margin;
 * edges are never culled. Nodes in `keep` (selection, keyboard focus) are always rendered so focus survives panning.
 */
export function visibleGraphNodes(
   layout: DependencyGraphLayout,
   visible: GraphRect,
   margin: number,
   keep: ReadonlyArray<string | undefined> = [],
   threshold = NODE_CULLING_THRESHOLD,
): GraphLayoutNode[] {
   const nodes = [...layout.nodes.values()];
   if (nodes.length <= threshold) {
      return nodes;
   }

   return nodes.filter(node => keep.includes(node.id)
      || (node.x < visible.x + visible.width + margin
         && node.x + node.width > visible.x - margin
         && node.y < visible.y + visible.height + margin
         && node.y + node.height > visible.y - margin));
}
