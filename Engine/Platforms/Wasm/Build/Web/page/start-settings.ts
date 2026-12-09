// The settings the engine starts with that only the page can work out: the renderer tier and preset (from the GPU check),
// and the starting resolution when ue-gpucheck is on. The GPU check runs once per browser; its result is kept.
import type { Tier } from "../shared/manifest.ts";
import { isOn, storageKey, type PageConfig } from "./config.ts";
import type { Device } from "./device.ts";
import type { AdapterSummary } from "./gpu.ts";
import { runGpuBench, screenPercentage, type BenchResult } from "./gpu-bench.ts";
import type { Host } from "./host.ts";
import {
  pickTier,
  resolveChoice,
  runningTier,
  tierArgs,
  WORKER_CAP,
  type StageTiers,
  type TierInputs,
  type TierPick,
  tierSwitchOf,
  wordsOf,
} from "./tier.ts";

export interface StartSettings {
  readonly args: string[];
  readonly pick: TierPick | null;
  /** Where the timing came from, for the settings step. */
  readonly source: "none" | "stored" | "measured" | "harness";
  readonly screenPercentage: number | null;
}

interface StoredCheck {
  readonly ms: number;
  readonly screenPercentage: number | null;
}

export interface StartContext {
  readonly host: Host;
  readonly config: PageConfig;
  readonly device: Device;
  readonly stage: StageTiers;
  /** Null when the GPU check found no usable adapter. */
  readonly adapter: AdapterSummary | null;
  readonly fallbackWhy: string | null;
}

/** Chrome on Linux runs the desktop renderer only when the link asks for it and the page lets link arguments through. */
function noDesktop(c: StartContext): boolean {
  if (!c.device.linux) return false;
  const asked = wordsOf(c.config.params.args.replace(/"/g, "")).some((w) => tierSwitchOf(w) === "-webgpusm5");
  return !(asked && c.config.settings["ue-query-args"] === "all");
}

function chosenTier(c: StartContext): { tier: Tier; from: string } | null {
  if (c.config.params.tier) return { tier: c.config.params.tier, from: "by ?tier=" };
  // The game's own menu writes this key.
  const menu = c.host.local.get(storageKey(c.config.project, "renderer"))?.toLowerCase() ?? "";
  return ["forward", "deferred", "desktop"].includes(menu) ? { tier: menu as Tier, from: "in the menu" } : null;
}

function tierInputs(c: StartContext, ms: number): TierInputs {
  return {
    stage: c.stage,
    adapter: c.adapter,
    ms,
    choice: chosenTier(c),
    fallbackWhy: c.fallbackWhy,
    handheld: c.device.os === "Android" || c.device.os === "iOS",
    firefox: c.device.browser === "Firefox",
    noDesktop: noDesktop(c),
  };
}

const settings = (c: StartContext, p: TierPick, source: StartSettings["source"], sp: number | null): StartSettings => {
  const resolution = isOn(c.config.settings, "ue-gpucheck") && sp ? [`-WebScreenPercentage=${String(sp)}`] : [];
  return {
    args: [...resolution, ...tierArgs(p, c.device.cls)],
    pick: p,
    source,
    screenPercentage: resolution.length ? sp : null,
  };
};

/** The GPU check is for picking between tiers; it is skipped where the pick cannot depend on it. */
function needsCheck(c: StartContext, inputs: TierInputs): boolean {
  if (isOn(c.config.settings, "ue-gpucheck")) return true;
  const asked = inputs.choice?.tier;
  const multiTier = c.stage.sm5 || c.stage.deferred;
  return multiTier && !c.fallbackWhy && !(inputs.handheld && (!asked || asked === "forward"));
}

export async function startSettings(c: StartContext): Promise<StartSettings> {
  if (c.config.params.harness) return harnessSettings(c);
  const inputs = tierInputs(c, 0);
  if (!c.adapter || !needsCheck(c, inputs)) return settings(c, pickTier(inputs), "none", null);
  const key = storageKey(c.config.project, "gpucheck");
  const stored = parseStored(c.host.local.get(key));
  const check = await checked(c, inputs, stored);
  if (!check) return settings(c, pickTier(inputs), "none", null);
  if (check !== stored) c.host.local.set(key, JSON.stringify(check));
  const pick = pickTier({ ...inputs, ms: check.ms });
  const source = check === stored ? "stored" : "measured";
  c.host.log("WEB_TIER " + JSON.stringify({ source, ms: check.ms, ...pick }));
  return settings(c, pick, source, check.screenPercentage);
}

/** The kept check, or a new one; a kept slow reading may have caught the GPU busy, so it is checked once more. */
async function checked(c: StartContext, inputs: TierInputs, stored: StoredCheck | null): Promise<StoredCheck | null> {
  if (!stored) return bench(c);
  if (!pickTier({ ...inputs, ms: stored.ms }).byTiming) return stored;
  const again = await bench(c);
  return again && again.ms < stored.ms ? again : stored;
}

async function bench(c: StartContext): Promise<StoredCheck | null> {
  try {
    const adapter = await c.host.requestAdapter();
    if (!adapter) return null;
    const result: BenchResult = await runGpuBench(adapter, () => c.host.now());
    c.host.log("WEB_GPU_CHECK " + JSON.stringify(result));
    return result.ms > 0 ? { ms: result.ms, screenPercentage: screenPercentage(result.ms) } : null;
  } catch (error) {
    c.host.log("WEB_GPU_CHECK failed: " + String(error));
    return null;
  }
}

function parseStored(text: string | null): StoredCheck | null {
  try {
    const v = JSON.parse(text ?? "null") as Partial<StoredCheck> | null;
    return v && typeof v.ms === "number" && v.ms > 0
      ? { ms: v.ms, screenPercentage: v.screenPercentage ?? null }
      : null;
  } catch {
    return null;
  }
}

/** An automated run times nothing: ?tier= decides, or the project's own command line does. */
function harnessSettings(c: StartContext): StartSettings {
  const inputs = tierInputs(c, 0);
  const asked = c.config.params.tier;
  if (asked) return settings(c, resolveChoice(inputs, asked, "?tier=" + asked), "harness", null);
  if (c.fallbackWhy) return settings(c, pickTier(inputs), "harness", null);
  const desktop = c.stage.unread || runningTier([], c.stage, c.adapter) === "desktop";
  const cap = !desktop || c.device.cls !== "desktop" ? [WORKER_CAP] : [];
  return { args: cap, pick: null, source: "harness", screenPercentage: null };
}
