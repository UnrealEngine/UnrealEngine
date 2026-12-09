import { test } from "node:test";
import assert from "node:assert/strict";
import {
  FORWARD_ONLY,
  parseStageTiers,
  pickTier,
  resolveChoice,
  runningTier,
  shortfall,
  tierArgs,
  WORKER_CAP,
  type AdapterFacts,
  type StageTiers,
  type TierInputs,
} from "../../../../Web/page/tier.ts";

const desktopGpu: AdapterFacts = {
  features: ["subgroups", "clip-distances", "texture-formats-tier2", "rg11b10ufloat-renderable"],
  limits: { maxColorAttachmentBytesPerSample: 64, maxColorAttachments: 8, maxStorageBuffersPerShaderStage: 10 },
};
const allTiers = parseStageTiers({
  shaderPlatforms: ["ES3_1", "ES3_1_DEFERRED", "SM5"],
  requirements: {
    ES3_1_DEFERRED: { limits: { maxColorAttachmentBytesPerSample: 32 } },
    SM5: { limits: { maxStorageBuffersPerShaderStage: 10 }, features: ["rg11b10ufloat-renderable"] },
  },
});
const deferredOnly = parseStageTiers({ deferred: true });
const base: TierInputs = {
  stage: allTiers,
  adapter: desktopGpu,
  ms: 0.3,
  choice: null,
  fallbackWhy: null,
  handheld: false,
  firefox: false,
  noDesktop: false,
};

const PICKS: [string, Partial<TierInputs>, string, string | null][] = [
  ["a forward-only stage", { stage: FORWARD_ONLY }, "forward", null],
  ["a desktop-class GPU", {}, "desktop", "Medium"],
  ["no desktop features on a deferred stage", { stage: deferredOnly }, "deferred", null],
  ["a GPU below the class", { ms: 0.9 }, "forward", null],
  ["no timing", { ms: 0 }, "forward", null],
  ["a phone or tablet", { handheld: true }, "forward", null],
  ["Firefox on a two-tier stage", { firefox: true }, "forward", null],
  ["the tab's fallback", { fallbackWhy: "fell back" }, "forward", null],
  ["Linux without the ask", { noDesktop: true }, "deferred", null],
  ["the deferred tier's mobile preset", { stage: deferredOnly, ms: 0.15 }, "deferred", "High"],
];
for (const [name, change, tier, preset] of PICKS) {
  test(`pick: ${name} gives ${tier}`, () => {
    const p = pickTier({ ...base, ...change });
    assert.deepEqual([p.tier, p.preset], [tier, preset]);
  });
}

test("a slow pick says a later visit should check again", () => {
  assert.equal(pickTier({ ...base, ms: 0.9 }).byTiming, true);
});

test("a choice beats the automatic pick, and a fallback beats the choice", () => {
  assert.equal(pickTier({ ...base, choice: { tier: "deferred", from: "by ?tier=" } }).tier, "deferred");
  assert.equal(pickTier({ ...base, handheld: true, choice: { tier: "deferred", from: "by ?tier=" } }).tier, "deferred");
  assert.equal(pickTier({ ...base, fallbackWhy: "x", choice: { tier: "desktop", from: "by ?tier=" } }).tier, "forward");
});

const SHORT: [string, AdapterFacts, string, string[]][] = [
  [
    "a limit under the deferred need",
    { features: [], limits: { maxColorAttachmentBytesPerSample: 16 } },
    "deferred",
    ["maxColorAttachmentBytesPerSample 16 < 32"],
  ],
  ["a limit the adapter does not report", { features: [], limits: {} }, "deferred", []],
  [
    "a missing desktop feature",
    { features: [], limits: { maxStorageBuffersPerShaderStage: 10 } },
    "desktop",
    ["rg11b10ufloat-renderable"],
  ],
];
for (const [name, adapter, tier, expected] of SHORT) {
  test(`shortfall: ${name}`, () => {
    assert.deepEqual(shortfall(tier as "deferred" | "desktop", adapter, allTiers), expected);
  });
}

test("short of both tiers gives forward and names both reasons", () => {
  const weak: AdapterFacts = { features: [], limits: { maxColorAttachmentBytesPerSample: 16 } };
  const p = resolveChoice({ ...base, adapter: weak }, "desktop", "chosen");
  assert.equal(p.tier, "forward");
  assert.match(p.why, /desktop renderer's .*; the GPU lacks the deferred renderer's/);
});

test("desktop without SM5 in Firefox is forward, not deferred", () => {
  assert.equal(resolveChoice({ ...base, stage: deferredOnly, firefox: true }, "desktop", "x").tier, "forward");
});

test("tier args: no renderer switch; forward and deferred cap the workers, desktop on a desktop does not", () => {
  assert.deepEqual(tierArgs({ tier: "forward", preset: null }, "desktop"), [WORKER_CAP]);
  assert.deepEqual(tierArgs({ tier: "deferred", preset: "High" }, "desktop"), ["-WebQualityPreset=High", WORKER_CAP]);
  assert.deepEqual(tierArgs({ tier: "desktop", preset: "Medium" }, "desktop"), ["-WebQualityPreset=Medium"]);
  assert.ok(tierArgs({ tier: "desktop", preset: null }, "android").includes(WORKER_CAP));
});

const RUNNING: [string, string[], StageTiers, string][] = [
  ["-WebGPUNoMobileDeferred in any case wins", ["-webgpunomobiledeferred"], deferredOnly, "forward"],
  ["the stage's own best", [], allTiers, "desktop"],
  ["-WebGPUNoSM5 on a full stage", ["-WebGPUNoSM5"], allTiers, "deferred"],
  ["an upper switch on a forward-only stage", ["-WebGPUSM5"], FORWARD_ONLY, "forward"],
  ["with unknown tiers the switch decides", ["-WebGPUMobileDeferred"], { ...FORWARD_ONLY, unread: true }, "deferred"],
];
for (const [name, args, stage, tier] of RUNNING) {
  test(`running tier: ${name}`, () => {
    assert.equal(runningTier(args, stage, desktopGpu), tier);
  });
}

test("a stage list that is not an object is unread", () => {
  assert.equal(parseStageTiers([]).unread, true);
  assert.equal(parseStageTiers({}).unread, false);
});
