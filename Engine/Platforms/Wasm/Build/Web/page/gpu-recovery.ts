// What the page does when the RHI reports a failed pipeline, a lost device or GPU memory running out (the hooks in the
// contract). A tier above forward can fall back: the tab remembers it and the next start runs forward.
import type { Tier } from "../shared/manifest.ts";

/** This tab's fallback record (sessionStorage ue.<project>.gpuFallback): the next start in this tab runs forward. */
export interface FallbackRecord {
  readonly why: "pipeline" | "device-lost" | "gpu-out-of-memory";
  readonly from: Tier;
  readonly entry?: string;
  readonly at: number;
}

/** The marker (sessionStorage ue.<project>.gpuRestart) the next load reads once to say why the game restarted. */
export type RestartMarker = "pipeline-desktop" | "pipeline-deferred" | "device-lost-forward" | "gpu-oom-forward";

export function fallbackWhy(record: FallbackRecord): string {
  const cause: Record<FallbackRecord["why"], string> = {
    "device-lost": "the graphics device was lost",
    "gpu-out-of-memory": "the graphics device ran out of memory",
    pipeline: "this GPU couldn't build " + (record.entry ?? "a pipeline"),
  };
  return `switched to the forward renderer for this session (${cause[record.why]})`;
}

export function parseFallback(text: string | null): FallbackRecord | null {
  try {
    const v = JSON.parse(text ?? "null") as Partial<FallbackRecord> | null;
    return v && typeof v.why === "string" && typeof v.from === "string" ? (v as FallbackRecord) : null;
  } catch {
    return null;
  }
}

/** The pipelines without which no frame draws; one failure (or three of the base pass) is fatal on its tier. */
export const FRAME_CRITICAL = [
  { kind: "compute", entry: /^(InstanceCull|GPUScene)/, count: 1, what: "GPU scene culling" },
  { kind: "compute", entry: /^LightGrid/, count: 1, what: "the light grid" },
  { kind: "render", entry: /^/, count: 3, what: "the base pass" },
] as const;

export interface PipelineFailure {
  readonly kind: "render" | "compute";
  readonly entry: string;
  /** The RHI runs a tier above forward and can fall back from it. */
  readonly fallback: boolean;
  /** The pipeline exceeds the device's workgroup limits (forward has the same limits). */
  readonly limit: boolean;
  readonly tier: Tier;
  /** Failures of this kind so far in this load, this one included. */
  readonly count: number;
}

export interface RecoveryState {
  /** This tab already fell back (a record exists). */
  readonly fellBack: boolean;
  /** The page stopped, ended, or is already reloading. */
  readonly over: boolean;
  readonly harness: boolean;
}

export type PipelineAction =
  | { readonly type: "log" }
  | { readonly type: "reload"; readonly marker: RestartMarker; readonly record: FallbackRecord }
  | { readonly type: "stop"; readonly what: string };

const criticalOf = (f: PipelineFailure): (typeof FRAME_CRITICAL)[number] | undefined =>
  FRAME_CRITICAL.find((c) => c.kind === f.kind && c.entry.test(f.entry) && f.count >= c.count);

/** A frame-critical failure, or any compute one, falls back; a compute pipeline over the limits fails on forward too. */
const worthFallingBack = (f: PipelineFailure): boolean =>
  !!criticalOf(f) || (f.kind === "compute" && !(f.limit && f.tier === "deferred"));

const mayFallBack = (f: PipelineFailure, s: RecoveryState): boolean =>
  f.fallback && f.tier !== "forward" && !s.fellBack && !s.harness;

export function onPipelineFailed(f: PipelineFailure, s: RecoveryState, now: number): PipelineAction {
  if (s.over) return { type: "log" };
  const critical = criticalOf(f);
  if (mayFallBack(f, s) && worthFallingBack(f)) {
    const record: FallbackRecord = { why: "pipeline", from: f.tier, entry: f.entry || f.kind, at: now };
    return { type: "reload", marker: f.tier === "deferred" ? "pipeline-deferred" : "pipeline-desktop", record };
  }
  return critical && !f.fallback ? { type: "stop", what: critical.what } : { type: "log" };
}

/** A lost device or GPU memory running out on an upper tier: record the fallback so the next start runs forward. */
export interface Loss {
  readonly why: "device-lost" | "gpu-out-of-memory";
  readonly running: Tier;
  /** The command line asks for a tier above forward (a start that names none has nothing to fall back from). */
  readonly asksUpperTier: boolean;
  readonly now: number;
}

export function fallbackOnLoss(loss: Loss, s: RecoveryState): { marker: RestartMarker; record: FallbackRecord } | null {
  if (loss.running === "forward" || !loss.asksUpperTier || s.fellBack || s.over || s.harness) return null;
  const marker = loss.why === "device-lost" ? "device-lost-forward" : "gpu-oom-forward";
  return { marker, record: { why: loss.why, from: loss.running, at: loss.now } };
}

/** What the restarted load tells the player, by the marker the last one left. */
export const RESTART_TOASTS: Readonly<Record<RestartMarker, string>> = {
  "pipeline-desktop": "Switched to the forward renderer: this GPU couldn't run the desktop one.",
  "pipeline-deferred": "Switched to the forward renderer: this GPU couldn't run the deferred one.",
  "device-lost-forward": "The graphics device was lost, so the game restarted on the forward renderer.",
  "gpu-oom-forward": "The graphics device ran out of memory, so the game now runs on the forward renderer.",
};

export const isRestartMarker = (v: string | null): v is RestartMarker => v !== null && Object.hasOwn(RESTART_TOASTS, v);

/** Apple's shader fixes shipped in WebKit 27; an older one that fails a frame-critical pipeline needs an update, not a GPU. */
export const APPLE_SHADER_FIXES = 27;
