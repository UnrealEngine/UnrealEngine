// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import type { GraphCamera, GraphRect, GraphViewport } from "../layout/GraphLayoutTypes";

/** Screen-space overscan, independent of graph size, camera scale and DPR. */
export const EDGE_VIEWPORT_MARGIN = 512;
const EDGE_VIEWPORT_GUARD = 32;

export type GraphEdgeViewport = {
   /** Camera at the last raster-window rebase; not an independently controlled camera. */
   x: number;
   y: number;
   k: number;
   viewportWidth: number;
   viewportHeight: number;
   width: number;
   height: number;
};

/**
 * Keep a bounded SVG raster window stationary in graph space on small pans.
 * Rebase before its clipped edge reaches the screen, unless the complete layout
 * already fits inside it (then panning can only reveal empty space beyond it).
 * Zoom/resize always refresh it; surface size never grows with graph bounds.
 * The caller retains only the committed result, not speculative React renders.
 */
export function graphEdgeViewport(
   camera: GraphCamera,
   viewport: GraphViewport,
   previous?: GraphEdgeViewport,
   bounds?: GraphRect,
): GraphEdgeViewport {
   if (previous && previous.k === camera.k
      && previous.viewportWidth === viewport.width && previous.viewportHeight === viewport.height
      && (containsLayout(previous, bounds)
         || (Math.abs(camera.x - previous.x) <= EDGE_VIEWPORT_MARGIN - EDGE_VIEWPORT_GUARD
            && Math.abs(camera.y - previous.y) <= EDGE_VIEWPORT_MARGIN - EDGE_VIEWPORT_GUARD))) {
      return previous;
   }
   return { x: camera.x, y: camera.y, k: camera.k,
      viewportWidth: viewport.width, viewportHeight: viewport.height,
      width: viewport.width + 2 * EDGE_VIEWPORT_MARGIN, height: viewport.height + 2 * EDGE_VIEWPORT_MARGIN };
}

function containsLayout(window: GraphEdgeViewport, bounds?: GraphRect): boolean {
   if (!bounds) {
      return false;
   }
   // Leave room for the largest CSS-pixel casing/outline and antialiasing.
   const padding = 8;
   const left = window.x + bounds.x * window.k + EDGE_VIEWPORT_MARGIN;
   const top = window.y + bounds.y * window.k + EDGE_VIEWPORT_MARGIN;
   return left >= padding && top >= padding
      && left + bounds.width * window.k <= window.width - padding
      && top + bounds.height * window.k <= window.height - padding;
}
