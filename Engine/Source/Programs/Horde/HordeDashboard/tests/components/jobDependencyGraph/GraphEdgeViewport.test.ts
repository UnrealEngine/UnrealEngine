// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { describe, expect, it } from "vitest";
import { EDGE_VIEWPORT_MARGIN, graphEdgeViewport } from "../../../src/components/jobDependencyGraph/rendering/GraphEdgeViewport";

const viewport = { width: 1200, height: 800 };
const camera = { x: -400, y: 30, k: .5 };

describe("bounded graph edge viewport", () => {
   it("retains the committed window for small pans", () => {
      const window = graphEdgeViewport(camera, viewport);
      expect(graphEdgeViewport({ ...camera, x: camera.x + 200, y: camera.y - 200 }, viewport, window)).toBe(window);
      expect(graphEdgeViewport({ ...camera, x: camera.x + EDGE_VIEWPORT_MARGIN - 32 }, viewport, window)).toBe(window);
      expect(window).toMatchObject({
         ...camera,
         width: viewport.width + 2 * EDGE_VIEWPORT_MARGIN,
         height: viewport.height + 2 * EDGE_VIEWPORT_MARGIN,
      });
   });

   it.each([[481, 0], [-481, 0], [0, 481], [0, -481]])("rebases before a pan of (%s,%s) exhausts overscan", (x, y) => {
      const previous = graphEdgeViewport(camera, viewport);
      const next = graphEdgeViewport({ ...camera, x: camera.x + x, y: camera.y + y }, viewport, previous);
      expect(next).not.toBe(previous);
      expect(next.x).toBe(camera.x + x);
      expect(next.y).toBe(camera.y + y);
      expect(next.width).toBe(previous.width);
      expect(next.height).toBe(previous.height);
      // The previously committed result is immutable even if the next render aborts.
      expect(previous).toMatchObject(camera);
   });

   it("recomputes on zoom or resize but never grows with graph coordinates or scale", () => {
      const original = graphEdgeViewport(camera, viewport);
      for (const k of [.01, .15, .3, .7, 1, 2]) {
         const window = graphEdgeViewport({ x: -1e7, y: 1e7, k }, viewport, original);
         expect(window.k).toBe(k);
         expect(window.width).toBe(viewport.width + 2 * EDGE_VIEWPORT_MARGIN);
         expect(window.height).toBe(viewport.height + 2 * EDGE_VIEWPORT_MARGIN);
      }
      expect(graphEdgeViewport(camera, { width: 500, height: 300 }, original)).toMatchObject({
         width: 500 + 2 * EDGE_VIEWPORT_MARGIN,
         height: 300 + 2 * EDGE_VIEWPORT_MARGIN,
      });
   });

   it("does not rerasterize an already complete fitted layout on long pans", () => {
      const bounds = { x: 0, y: 0, width: 1000, height: 1000 };
      const previous = graphEdgeViewport(camera, viewport);
      const pan = { ...camera, x: -8000, y: 6000 };
      expect(graphEdgeViewport(pan, viewport, previous, bounds)).toBe(previous);
      expect(graphEdgeViewport(pan, viewport, previous, { ...bounds, width: 1e6 })).not.toBe(previous);
      expect(graphEdgeViewport({ ...pan, k: 2 }, viewport, previous, bounds)).not.toBe(previous);
      const tooCloseToClip = { x: (-camera.x - EDGE_VIEWPORT_MARGIN + 7) / camera.k, y: 0, width: 10, height: 10 };
      expect(graphEdgeViewport(pan, viewport, previous, tooCloseToClip)).not.toBe(previous);
   });

   it("preserves viewport coverage through long pans and repeated reversals", () => {
      let previous = graphEdgeViewport(camera, viewport);
      for (let index = 0; index < 2000; index++) {
         const current = { ...camera, x: 4000 * Math.sin(index / 100), y: 2000 * Math.cos(index / 100) };
         previous = graphEdgeViewport(current, viewport, previous);
         const left = current.x - previous.x - EDGE_VIEWPORT_MARGIN;
         const top = current.y - previous.y - EDGE_VIEWPORT_MARGIN;
         expect(left).toBeLessThanOrEqual(-32);
         expect(top).toBeLessThanOrEqual(-32);
         expect(left + previous.width).toBeGreaterThanOrEqual(viewport.width + 32);
         expect(top + previous.height).toBeGreaterThanOrEqual(viewport.height + 32);
      }
   });
});
