import { test } from "node:test";
import assert from "node:assert/strict";
import { adapterProblem, classifyRendering, gpuName, summarizeAdapter, warningsOf } from "../../../../Web/page/gpu.ts";
import { describeDevice } from "../../../../Web/page/device.ts";
import { UA } from "./fixtures.ts";

const desktop = describeDevice({ userAgent: UA.chromeWin, maxTouchPoints: 0 });
const phone = describeDevice({ userAgent: UA.iphone, maxTouchPoints: 5 });
const adapter = (features: string[], limits: Record<string, number> = { maxStorageBuffersPerShaderStage: 10 }) =>
  summarizeAdapter({ vendor: "nvidia" }, features, limits);

const PROBLEMS: [string, string[], Record<string, number> | undefined, string[], typeof desktop, string | null][] = [
  ["a BC GPU on a BC stage", ["texture-compression-bc"], undefined, ["texture-compression-bc"], desktop, null],
  ["no BC on a desktop", [], undefined, ["texture-compression-bc"], desktop, "no-bc"],
  ["no BC on a phone", ["texture-compression-astc"], undefined, ["texture-compression-bc"], phone, "no-bc"],
  [
    "another missing format",
    ["texture-compression-bc"],
    undefined,
    ["texture-compression-bc", "texture-compression-etc2"],
    desktop,
    "missing-formats",
  ],
  [
    "8 storage buffers per stage is under the floor",
    ["texture-compression-bc"],
    { maxStorageBuffersPerShaderStage: 8 },
    ["texture-compression-bc"],
    desktop,
    "short-limits",
  ],
  [
    "9 storage buffers start",
    ["texture-compression-bc"],
    { maxStorageBuffersPerShaderStage: 9 },
    ["texture-compression-bc"],
    desktop,
    null,
  ],
  [
    "the phone build on a desktop",
    ["texture-compression-bc"],
    undefined,
    ["texture-compression-astc"],
    desktop,
    "phone-build",
  ],
];
for (const [name, features, limits, required, device, id] of PROBLEMS) {
  test(`adapter: ${name}`, () => {
    assert.equal(adapterProblem(adapter(features, limits), required, device)?.id ?? null, id);
  });
}

const RENDERING: [string, string | null, boolean | null, string][] = [
  ["no WebGL", null, null, "none"],
  ["SwiftShader", "ANGLE (Google, Vulkan 1.3.0 (SwiftShader Device (Subzero)), SwiftShader driver)", null, "software"],
  [
    "a hardware renderer",
    "ANGLE (NVIDIA, NVIDIA GeForce RTX 3080 (0x00002206) Direct3D11 vs_5_0 ps_5_0, D3D11)",
    null,
    "hardware",
  ],
  ["a hidden renderer with a caveat", "WebKit WebGL", false, "software"],
  ["a hidden renderer without one", "WebKit WebGL", true, "unknown"],
];
for (const [name, renderer, fast, rendering] of RENDERING) {
  test(`no adapter, WebGL says: ${name}`, () => {
    assert.equal(classifyRendering({ renderer, fastContext: fast }).rendering, rendering);
  });
}

test("ANGLE's renderer string gives the GPU's name", () => {
  assert.equal(
    gpuName("ANGLE (NVIDIA, NVIDIA GeForce RTX 3080 (0x00002206) Direct3D11 vs_5_0 ps_5_0, D3D11)"),
    "NVIDIA GeForce RTX 3080",
  );
});

test("Intel's integrated GPUs are named; Arc is not integrated", () => {
  assert.equal(summarizeAdapter({ vendor: "intel", architecture: "gen-12lp" }, [], {}).integrated, true);
  assert.equal(summarizeAdapter({ vendor: "intel", architecture: "alchemist" }, [], {}).integrated, false);
});

test("warnings name what may make the game run badly", () => {
  const facts = {
    device: phone,
    warnMobile: true,
    deviceMemoryGb: 4,
    minMemoryGb: 8,
    cpus: 2,
    minCpus: 4,
    adapter: null,
  };
  assert.deepEqual(warningsOf(facts), ["mobile", "memory", "cpus"]);
});
