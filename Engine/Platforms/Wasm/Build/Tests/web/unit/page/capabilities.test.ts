import { test } from "node:test";
import assert from "node:assert/strict";
import {
  CHECKS,
  firstFailure,
  memoryFacts,
  MIN_CHROMIUM,
  PROBES,
  type CapabilityFacts,
} from "../../../../Web/page/capabilities.ts";
import { describeDevice } from "../../../../Web/page/device.ts";
import { UA } from "./fixtures.ts";

const chrome = describeDevice({ userAgent: UA.chromeWin, maxTouchPoints: 0 });
const fits: CapabilityFacts = {
  fromDisk: false,
  secureContext: true,
  webAssembly: true,
  memory64: true,
  threads: true,
  simd: true,
  crossOriginIsolated: true,
  webgpu: true,
  blockMobile: false,
  device: chrome,
};

test("a browser with everything passes", () => {
  assert.equal(firstFailure(fits), null);
});

const FAILS: [string, Partial<CapabilityFacts>, string, string][] = [
  ["opened from disk", { fromDisk: true, crossOriginIsolated: false }, "served", "file"],
  ["plain http", { secureContext: false }, "secure_context", "site"],
  ["no Memory64", { memory64: false }, "memory64", "browser"],
  ["not isolated", { crossOriginIsolated: false }, "cross_origin_isolated", "site"],
  ["no WebGPU", { webgpu: false }, "webgpu", "browser"],
  [
    "a phone with ue-mobile block",
    { blockMobile: true, device: describeDevice({ userAgent: UA.pixel, maxTouchPoints: 5 }) },
    "mobile",
    "device",
  ],
  [
    "an old Chromium",
    { device: describeDevice({ userAgent: UA.oldChrome, maxTouchPoints: 0 }) },
    "chromium_version",
    "browser",
  ],
  [
    "a browser stop on iOS",
    { memory64: false, device: describeDevice({ userAgent: UA.iphone, maxTouchPoints: 5 }) },
    "memory64",
    "device",
  ],
];
for (const [name, change, id, stop] of FAILS) {
  test(`check: ${name} stops as ${id} (${stop})`, () => {
    assert.deepEqual(firstFailure({ ...fits, ...change }), { id, stop });
  });
}

test("the Chromium floor is 133", () => {
  assert.equal(MIN_CHROMIUM, 133);
  assert.equal(CHECKS[0]?.id, "served");
});

/** A browser that validates only the given probes. */
const validates =
  (...probes: Uint8Array[]) =>
  (bytes: Uint8Array): boolean =>
    probes.includes(bytes);

test("a Memory64 build needs Memory64 and shared 64-bit memory", () => {
  const safari = validates(PROBES.memory32Threads);
  assert.deepEqual(memoryFacts(safari, false), { memory64: false, threads: false });
  const chromeMemory = validates(PROBES.memory64, PROBES.memory64Threads, PROBES.memory32Threads);
  assert.deepEqual(memoryFacts(chromeMemory, false), { memory64: true, threads: true });
});

test("a lowered build needs no Memory64, only shared 32-bit memory", () => {
  assert.deepEqual(memoryFacts(validates(PROBES.memory32Threads), true), { memory64: true, threads: true });
  assert.deepEqual(memoryFacts(validates(PROBES.memory64, PROBES.memory64Threads), true), {
    memory64: true,
    threads: false,
  });
});

test("the shared 32-bit probe differs from the 64-bit one only in the limits flags", () => {
  assert.deepEqual([...PROBES.memory32Threads.subarray(0, 11)], [...PROBES.memory64Threads.subarray(0, 11)]);
  assert.equal(PROBES.memory32Threads[11], 0x03);
  assert.equal(PROBES.memory64Threads[11], 0x07);
});
