// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { describe, expect, it } from "vitest";
import {
   centerCamera,
   NAME_HIDE_SCALE,
   NAME_SHOW_SCALE,
   namesVisibleForScale,
   zoomCamera,
} from "../../../src/components/jobDependencyGraph/hooks/useGraphCamera";
import { GRAPH_MAX_ZOOM } from "../../../src/components/jobDependencyGraph/layout/GraphLayoutTypes";

describe("graph camera", () => {
   it("holds node-name visibility in the deadband and flips only at the thresholds", () => {
      expect(namesVisibleForScale(false, NAME_SHOW_SCALE)).toBe(true);
      expect(namesVisibleForScale(true, NAME_HIDE_SCALE)).toBe(false);
      const between = (NAME_SHOW_SCALE + NAME_HIDE_SCALE) / 2;
      expect(namesVisibleForScale(true, between)).toBe(true);
      expect(namesVisibleForScale(false, between)).toBe(false);
   });

   it("zooms around a point and keeps that point fixed on screen", () => {
      const camera = { x: 100, y: 50, k: 1 };
      const point = { x: 300, y: 200 };
      const zoomed = zoomCamera(camera, 2, point, .15);
      expect(zoomed.k).toBe(2);
      const world = { x: (point.x - camera.x) / camera.k, y: (point.y - camera.y) / camera.k };
      expect(zoomed.x + world.x * zoomed.k).toBeCloseTo(point.x);
      expect(zoomed.y + world.y * zoomed.k).toBeCloseTo(point.y);
   });

   it("clamps zoom between the minimum and the maximum scale", () => {
      expect(zoomCamera({ x: 0, y: 0, k: 1.8 }, 2, { x: 0, y: 0 }, .15).k).toBe(GRAPH_MAX_ZOOM);
      expect(zoomCamera({ x: 0, y: 0, k: .2 }, .1, { x: 0, y: 0 }, .15).k).toBe(.15);
      const atMaximum = { x: 0, y: 0, k: GRAPH_MAX_ZOOM };
      expect(zoomCamera(atMaximum, 2, { x: 0, y: 0 }, .15)).toBe(atMaximum);
   });

   it("never raises a scale that is already below the minimum when zooming out", () => {
      // A fitted huge graph can sit below the usual minimum; zooming out must not jump the camera in.
      expect(zoomCamera({ x: 0, y: 0, k: .05 }, .5, { x: 0, y: 0 }, .15).k).toBe(.05);
      expect(zoomCamera({ x: 0, y: 0, k: .05 }, 2, { x: 0, y: 0 }, .15).k).toBe(.15);
   });

   it("centers a rectangle in the viewport", () => {
      const camera = centerCamera({ x: 100, y: 100, width: 200, height: 40 }, { width: 800, height: 600 }, .5);
      expect(camera.x + 200 * camera.k).toBe(400);
      expect(camera.y + 120 * camera.k).toBe(300);
   });
});
