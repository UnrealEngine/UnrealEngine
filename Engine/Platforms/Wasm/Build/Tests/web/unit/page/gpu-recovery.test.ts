import { test } from "node:test";
import assert from "node:assert/strict";
import {
  fallbackOnLoss,
  fallbackWhy,
  isRestartMarker,
  onPipelineFailed,
  parseFallback,
  type PipelineFailure,
  type RecoveryState,
} from "../../../../Web/page/gpu-recovery.ts";

const fresh: RecoveryState = { fellBack: false, over: false, harness: false };
const failure = (change: Partial<PipelineFailure>): PipelineFailure => ({
  kind: "compute",
  entry: "Other",
  fallback: true,
  limit: false,
  tier: "desktop",
  count: 1,
  ...change,
});

const PIPELINES: [string, Partial<PipelineFailure>, Partial<RecoveryState>, string][] = [
  ["a desktop compute failure reloads on forward", {}, {}, "reload"],
  ["one deferred render failure is only logged", { kind: "render", tier: "deferred" }, {}, "log"],
  ["a device-limit compute failure on deferred is only logged", { tier: "deferred", limit: true }, {}, "log"],
  ["a device-limit failure on desktop still reloads", { limit: true }, {}, "reload"],
  [
    "a frame-critical failure on deferred reloads",
    { entry: "InstanceCullBuildInstanceIdBufferCS", tier: "deferred", limit: true },
    {},
    "reload",
  ],
  ["the third base-pass failure is frame-critical", { kind: "render", count: 3, tier: "deferred" }, {}, "reload"],
  [
    "a frame-critical failure on forward stops",
    { entry: "LightGridInjectionCS", fallback: false, tier: "forward" },
    {},
    "stop",
  ],
  ["no second fallback in the same tab", {}, { fellBack: true }, "log"],
  ["a harness run never reloads", {}, { harness: true }, "log"],
  ["nothing after the stop", { entry: "GPUSceneUpdate" }, { over: true }, "log"],
];
for (const [name, change, state, action] of PIPELINES) {
  test(`pipeline: ${name}`, () => {
    assert.equal(onPipelineFailed(failure(change), { ...fresh, ...state }, 0).type, action);
  });
}

test("the fallback record names its origin and the restart marker its tier", () => {
  const a = onPipelineFailed(failure({ tier: "deferred", entry: "InstanceCull" }), fresh, 5);
  assert.deepEqual(a, {
    type: "reload",
    marker: "pipeline-deferred",
    record: { why: "pipeline", from: "deferred", entry: "InstanceCull", at: 5 },
  });
});

const LOSSES: [string, string, boolean, Partial<RecoveryState>, string | null][] = [
  ["a lost device on deferred records the fallback", "deferred", true, {}, "device-lost-forward"],
  ["nothing on forward", "forward", true, {}, null],
  ["nothing when no switch named an upper tier", "deferred", false, {}, null],
  ["nothing after a fallback", "desktop", true, { fellBack: true }, null],
  ["nothing in a harness run", "desktop", true, { harness: true }, null],
];
for (const [name, running, asks, state, marker] of LOSSES) {
  test(`loss: ${name}`, () => {
    const got = fallbackOnLoss(
      { why: "device-lost", running: running as "forward", asksUpperTier: asks, now: 0 },
      { ...fresh, ...state },
    );
    assert.equal(got?.marker ?? null, marker);
  });
}

test("GPU memory running out records its own marker", () => {
  assert.equal(
    fallbackOnLoss({ why: "gpu-out-of-memory", running: "desktop", asksUpperTier: true, now: 0 }, fresh)?.marker,
    "gpu-oom-forward",
  );
});

test("records parse back, and say why for the tier log", () => {
  const r = parseFallback(JSON.stringify({ why: "device-lost", from: "deferred", at: 1 }));
  assert.ok(r);
  assert.match(fallbackWhy(r), /graphics device was lost/);
  assert.equal(parseFallback("{"), null);
  assert.equal(isRestartMarker("pipeline-desktop"), true);
  assert.equal(isRestartMarker("device-lost"), false);
});
