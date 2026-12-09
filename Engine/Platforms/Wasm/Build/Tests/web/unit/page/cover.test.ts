import { test } from "node:test";
import assert from "node:assert/strict";
import { coverNext, coverOpaque, stepSet, stepsBegin, stepsStop, took } from "../../../../Web/page/cover.ts";

const MOVES: [string, string, string, string][] = [
  ["forward", "loading", "engine", "engine"],
  ["never back", "level", "engine", "level"],
  ["a second ready changes nothing", "ready", "ready", "ready"],
  ["a stop from any state", "level", "failed", "failed"],
  ["nothing leaves failed", "failed", "lifted", "failed"],
  ["nothing leaves ended", "ended", "failed", "ended"],
];
for (const [name, from, to, next] of MOVES) {
  test(`cover: ${name}`, () => {
    assert.equal(coverNext(from as "loading", to as "loading"), next);
  });
}

test("the canvas is hidden only while the cover is opaque", () => {
  assert.equal(coverOpaque("level"), true);
  assert.equal(coverOpaque("click"), false);
  assert.equal(coverOpaque("lifted"), false);
});

test("a stop ends every active step, and a later byte count restarts none", () => {
  let steps = stepSet(stepsBegin(), { id: "download", state: "active", now: 1000, stopped: false });
  steps = stepsStop(steps);
  assert.equal(steps.download.state, "pending");
  assert.equal(stepSet(steps, { id: "download", state: "active", now: 2000, stopped: true }), steps);
});

test("a step's time runs from when it first went active", () => {
  let steps = stepSet(stepsBegin(), { id: "engine", state: "active", now: 1000, stopped: false });
  steps = stepSet(steps, { id: "engine", state: "active", detail: "x", now: 1500, stopped: false });
  assert.equal(took(steps.engine, 3100), "2.1 s");
  assert.equal(steps.engine.detail, "x");
});
