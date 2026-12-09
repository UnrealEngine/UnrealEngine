import { test } from "node:test";
import assert from "node:assert/strict";
import type { CacheEntry } from "../../../Web/shared/manifest.ts";
import { indexFiles } from "../../../Web/service-worker/manifest.ts";
import {
  lateFiles,
  NOT_RELEASED,
  onRelease,
  onTierPick,
  startupFiles,
  tierStartFiles,
  warmRelease,
  type WarmFacts,
} from "../../../Web/service-worker/schedule.ts";
import { SCOPE } from "./fakes.ts";

const H = "0".repeat(64);
const file = (url: string, extra: Partial<CacheEntry> = {}): CacheEntry => ({
  url,
  size: 1,
  sha256: H,
  pieces: [H],
  ...extra,
});

const FILES = indexFiles(
  [
    file("Game/Binaries/Wasm/Game.wasm"),
    file("Game/Binaries/Wasm/Game.js"),
    file("Game/Content/Paks/pakchunk0-Wasm.ucas"),
    file("Game/Content/Paks/pakchunk7-Wasm.ucas"),
    file("Game/Content/Paks/pakchunk1-Wasm.ucas", { late: true }),
    file("Game/Content/Paks/pakchunk2-Wasm.pak", { late: true }),
    file("Game/Content/Paks/pakchunk2-Wasm.ucas", { late: true }),
    file("Game/Content/TierPaks/forward/Paks/fwd.ucas", { tier: "forward" }),
    file("Game/Content/TierPaks/forward/Cold/Paks/fwdcold.pak", {
      tier: "forward",
      cold: true,
    }),
    file("Game/Content/TierPaks/forward/Cold/Paks/fwdcold.ucas", {
      tier: "forward",
      cold: true,
      late: true,
    }),
    file("Game/Content/TierPaks/deferred/Paks/def.ucas", { tier: "deferred" }),
    file("Game/Content/TierPaks/deferred/Cold/Paks/defcold.ucas", {
      tier: "deferred",
      cold: true,
      late: true,
    }),
    file("Game/Content/Shaders/GlobalShaderCache-desktop.bin", {
      tier: "desktop",
    }),
    file("Game/Content/Shaders/ShaderArchive-Game-desktop.ushaderbytecode", {
      tier: "desktop",
    }),
    file("Game/Content/Shaders/PipelinePrewarm-forward.jsonl", {
      tier: "forward",
    }),
  ],
  SCOPE,
);

const names = (urls: readonly string[]): string[] =>
  urls.map((url) => url.slice(url.lastIndexOf("/") + 1));

test("start-up: the script, then every untagged chunk; never the module, late or tier files", () => {
  const { code, data } = startupFiles(FILES);
  assert.deepEqual(names(code), ["Game.js"]);
  assert.deepEqual(names(data), ["pakchunk0-Wasm.ucas", "pakchunk7-Wasm.ucas"]);
});

const TIER_START: [string, "forward" | "deferred" | "desktop", string[]][] = [
  [
    "forward: its container, cold index and pipeline list",
    "forward",
    ["fwd.ucas", "fwdcold.pak", "PipelinePrewarm-forward.jsonl"],
  ],
  ["deferred: its container only", "deferred", ["def.ucas"]],
  [
    "desktop: the global shader cache, not the project library",
    "desktop",
    ["GlobalShaderCache-desktop.bin"],
  ],
];

for (const [name, tier, expected] of TIER_START) {
  test(`tier start files, ${name}`, () => {
    assert.deepEqual(names(tierStartFiles(FILES, tier)), expected);
  });
}

test("late files: untagged ones, the late text chunk last, the tier's cold code only for that tier", () => {
  assert.deepEqual(lateFiles(FILES, undefined).map(names), [
    ["pakchunk1-Wasm.ucas"],
    ["pakchunk2-Wasm.pak", "pakchunk2-Wasm.ucas"],
  ]);
  assert.deepEqual(lateFiles(FILES, "forward").map(names), [
    ["pakchunk1-Wasm.ucas", "fwdcold.ucas"],
    ["pakchunk2-Wasm.pak", "pakchunk2-Wasm.ucas"],
  ]);
});

test("a timer release loads no tier's cold code", () => {
  const picked = onTierPick(NOT_RELEASED, "forward", FILES).release;
  const step = onRelease(picked, "timer", undefined, FILES);
  assert.equal(step.release.released, true);
  assert.equal(names(step.load.flat()).includes("fwdcold.ucas"), false);
});

test("the ready release names the renderer's tier and loads its cold code", () => {
  const step = onRelease(NOT_RELEASED, "ready", "deferred", FILES);
  assert.equal(names(step.load.flat()).includes("defcold.ucas"), true);
  assert.equal(names(step.load.flat()).includes("fwdcold.ucas"), false);
});

test("a ready release with no tier uses the pick", () => {
  const picked = onTierPick(NOT_RELEASED, "forward", FILES).release;
  assert.equal(
    names(onRelease(picked, "ready", undefined, FILES).load.flat()).includes(
      "fwdcold.ucas",
    ),
    true,
  );
});

test("a fallback pick after the release loads that tier's late files once", () => {
  const ready = onRelease(
    onTierPick(NOT_RELEASED, "deferred", FILES).release,
    "ready",
    "deferred",
    FILES,
  ).release;
  const fallback = onTierPick(ready, "forward", FILES);
  assert.deepEqual(names(fallback.load.flat()), [
    "fwd.ucas",
    "fwdcold.pak",
    "PipelinePrewarm-forward.jsonl",
    "fwdcold.ucas",
  ]);
  assert.deepEqual(
    names(onTierPick(fallback.release, "forward", FILES).load.flat()),
    names(tierStartFiles(FILES, "forward")),
  );
});

test("a first pick after an early release is a guess: its late files wait for ready", () => {
  const early = onRelease(NOT_RELEASED, "timer", undefined, FILES).release;
  assert.deepEqual(
    names(onTierPick(early, "forward", FILES).load.flat()),
    names(tierStartFiles(FILES, "forward")),
  );
});

test("a second timer or warm release loads nothing", () => {
  const released = onRelease(NOT_RELEASED, "timer", undefined, FILES).release;
  assert.deepEqual(onRelease(released, "warm", undefined, FILES).load, []);
});

const warm: WarmFacts = {
  bootStored: true,
  lateMissing: true,
  tiered: false,
  tierStartStored: undefined,
};

const WARM: [string, Partial<WarmFacts>, boolean][] = [
  ["every boot file stored, a late one missing: release now", {}, true],
  ["a boot file missing", { bootStored: false }, false],
  ["nothing late missing", { lateMissing: false }, false],
  ["a tiered stage before the pick", { tiered: true }, false],
  [
    "a tiered stage whose picked tier is not stored",
    { tiered: true, tierStartStored: false },
    false,
  ],
  [
    "a tiered stage whose picked tier is stored",
    { tiered: true, tierStartStored: true },
    true,
  ],
];

for (const [name, facts, expected] of WARM) {
  test(`warm release: ${name}`, () => {
    assert.equal(warmRelease({ ...warm, ...facts }), expected);
  });
}
