// What the browser must have before the page downloads anything. Facts in, the first failed check out; no strings here
// (messages.ts words each check for the player).
import type { Device } from "./device.ts";

export type StopKind = "browser" | "gpu" | "device" | "site" | "file";

export interface CapabilityFacts {
  readonly fromDisk: boolean;
  readonly secureContext: boolean;
  readonly webAssembly: boolean;
  readonly memory64: boolean;
  readonly threads: boolean;
  readonly simd: boolean;
  readonly crossOriginIsolated: boolean;
  readonly webgpu: boolean;
  /** The ue-mobile setting is "block". */
  readonly blockMobile: boolean;
  readonly device: Device;
}

export type CheckId =
  | "served"
  | "secure_context"
  | "webassembly"
  | "memory64"
  | "threads"
  | "simd"
  | "cross_origin_isolated"
  | "webgpu"
  | "mobile"
  | "chromium_version";

/** The oldest Chromium engine the WebGPU RHI runs on. */
export const MIN_CHROMIUM = 133;

interface Check {
  readonly id: CheckId;
  readonly passes: (f: CapabilityFacts) => boolean;
  /** Which card a failure shows: the browser's fault, the device's, or the site's (the host must fix it). */
  readonly stop: StopKind;
}

/** In order: the first failure is the one the player reads. */
export const CHECKS: readonly Check[] = [
  { id: "served", passes: (f) => !f.fromDisk, stop: "file" },
  { id: "secure_context", passes: (f) => f.secureContext, stop: "site" },
  { id: "webassembly", passes: (f) => f.webAssembly, stop: "browser" },
  { id: "memory64", passes: (f) => f.memory64, stop: "browser" },
  { id: "threads", passes: (f) => f.threads, stop: "browser" },
  { id: "simd", passes: (f) => f.simd, stop: "browser" },
  { id: "cross_origin_isolated", passes: (f) => f.crossOriginIsolated, stop: "site" },
  { id: "webgpu", passes: (f) => f.webgpu, stop: "browser" },
  { id: "mobile", passes: (f) => !(f.blockMobile && f.device.mobile), stop: "device" },
  {
    id: "chromium_version",
    passes: (f) => !(f.device.chromium > 0 && f.device.chromium < MIN_CHROMIUM),
    stop: "browser",
  },
];

export interface CheckFailure {
  readonly id: CheckId;
  readonly stop: StopKind;
}

export function firstFailure(facts: CapabilityFacts): CheckFailure | null {
  const failed = CHECKS.find((check) => !check.passes(facts));
  return failed ? { id: failed.id, stop: browserStopOn(failed.stop, facts.device) } : null;
}

/** Every iOS browser is Safari underneath, so another browser would not help: the device is the limit. */
export const browserStopOn = (stop: StopKind, device: Device): StopKind =>
  stop === "browser" && device.os === "iOS" ? "device" : stop;

/** Tiny modules that validate only where the feature exists (header, then the one section that needs it). */
export const PROBES = {
  memory64Threads: new Uint8Array([0, 97, 115, 109, 1, 0, 0, 0, 5, 4, 1, 7, 1, 1]),
  /** Shared 32-bit memory (limits flags 0x03), for a build whose Memory64 was lowered at link. */
  memory32Threads: new Uint8Array([0, 97, 115, 109, 1, 0, 0, 0, 5, 4, 1, 3, 1, 1]),
  memory64: new Uint8Array([0, 97, 115, 109, 1, 0, 0, 0, 5, 3, 1, 4, 1]),
  simd: new Uint8Array([
    0, 97, 115, 109, 1, 0, 0, 0, 1, 5, 1, 96, 0, 1, 123, 3, 2, 1, 0, 10, 22, 1, 20, 0, 253, 12, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 11,
  ]),
} as const;

/**
 * The memory facts for the build the page loads. A build linked with lowered Memory64 (ue-memory64 "lowered") keeps 64-bit
 * code over 32-bit memory, so the browser needs no Memory64, and its threads share 32-bit memory.
 */
export function memoryFacts(
  validate: (bytes: Uint8Array) => boolean,
  lowered: boolean,
): Pick<CapabilityFacts, "memory64" | "threads"> {
  return {
    memory64: lowered || validate(PROBES.memory64),
    threads: validate(lowered ? PROBES.memory32Threads : PROBES.memory64Threads),
  };
}
