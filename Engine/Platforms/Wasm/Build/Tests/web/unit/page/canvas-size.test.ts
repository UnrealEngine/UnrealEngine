import { test } from "node:test";
import assert from "node:assert/strict";
import { canvasSize, type CanvasInputs } from "../../../../Web/page/cmdline.ts";

const base: CanvasInputs = { devicePixelRatio: 2, maxDpr: 1, touchScreen: false, cssWidth: 800, cssHeight: 400 };
const ROWS: [string, Partial<CanvasInputs>, number, number, number | null][] = [
  ["DPR 2 renders at 1x by default", {}, 800, 1, null],
  ["a touch screen gets 2x and the scene keeps 1x", { touchScreen: true }, 1600, 2, 0.5],
  ["a canvas with no CSS size keeps the scene's density", { touchScreen: true, cssWidth: 0 }, 0, 1, null],
  ["ue-max-dpr above the device is capped by it", { maxDpr: 3 }, 1600, 2, null],
];
for (const [name, change, width, scale, scene] of ROWS) {
  test(`canvas: ${name}`, () => {
    const c = canvasSize({ ...base, ...change });
    assert.deepEqual([c.width, c.canvasScale, c.sceneScale], [width, scale, scene]);
  });
}
