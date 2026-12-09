// The renderer tier a load starts on (forward, deferred or desktop), its quality preset, and the switches that ask for it.
// Rules are tables of named rows; the first row that applies decides.
import type { Tier } from "../shared/manifest.ts";
import type { DeviceClass } from "./device.ts";

/** wasm-tiers.json as UAT writes it; `unread` when the page could not read it (not when it is absent: forward only). */
export interface StageTiers {
  readonly sm5: boolean;
  readonly deferred: boolean;
  readonly requirements: Readonly<Partial<Record<"ES3_1_DEFERRED" | "SM5", TierNeeds>>>;
  readonly unread: boolean;
}

export interface TierNeeds {
  readonly limits: Readonly<Record<string, number>>;
  readonly features: readonly string[];
}

export interface AdapterFacts {
  readonly features: readonly string[];
  readonly limits: Readonly<Record<string, number>>;
}

export const FORWARD_ONLY: StageTiers = { sm5: false, deferred: false, requirements: {}, unread: false };

const isRecord = (v: unknown): v is Record<string, unknown> => typeof v === "object" && v !== null && !Array.isArray(v);

export function parseStageTiers(json: unknown): StageTiers {
  if (!isRecord(json)) return { ...FORWARD_ONLY, unread: true };
  const platforms = Array.isArray(json["shaderPlatforms"]) ? (json["shaderPlatforms"] as unknown[]) : [];
  const needs = isRecord(json["requirements"]) ? json["requirements"] : {};
  return {
    sm5: json["sm5"] === true || platforms.includes("SM5"),
    deferred: json["deferred"] === true || platforms.includes("ES3_1_DEFERRED"),
    requirements: { ES3_1_DEFERRED: parseNeeds(needs["ES3_1_DEFERRED"]), SM5: parseNeeds(needs["SM5"]) },
    unread: false,
  };
}

function parseNeeds(value: unknown): TierNeeds {
  const v = isRecord(value) ? value : {};
  const limits = isRecord(v["limits"]) ? v["limits"] : {};
  return {
    limits: Object.fromEntries(Object.entries(limits).filter((e): e is [string, number] => typeof e[1] === "number")),
    features: Array.isArray(v["features"]) ? v["features"].filter((f): f is string => typeof f === "string") : [],
  };
}

/** Features the desktop renderer needs beyond any the stage lists. */
export const DESKTOP_FEATURES = ["subgroups", "clip-distances", "texture-formats-tier2"];

/** A GPU check (ms per test draw) at or under this is in the upper tiers' class. */
const CLASS_MS = 0.42;
/** The deferred and forward tiers run High at or under this; the desktop tier always runs Medium. */
const HIGH_MS = 0.2;

/** What the adapter lacks for a tier by the stage's list: "limit have < need" for limits it reports, and missing features. */
export function shortfall(tier: "deferred" | "desktop", adapter: AdapterFacts | null, stage: StageTiers): string[] {
  const needs = stage.requirements[tier === "desktop" ? "SM5" : "ES3_1_DEFERRED"];
  if (!adapter || !needs) return [];
  const limits = Object.entries(needs.limits)
    .filter(([k, need]) => (adapter.limits[k] ?? need) < need)
    .map(([k, need]) => `${k} ${String(adapter.limits[k])} < ${String(need)}`);
  return [...limits, ...needs.features.filter((f) => !adapter.features.includes(f))];
}

export interface TierInputs {
  readonly stage: StageTiers;
  readonly adapter: AdapterFacts | null;
  /** The GPU check's ms per test draw; 0 without one. */
  readonly ms: number;
  /** ?tier= or the game's menu (ue.<project>.renderer), with where it came from. */
  readonly choice: { readonly tier: Tier; readonly from: string } | null;
  /** This tab fell back to forward after a GPU failure (gpu-recovery.ts), and why. */
  readonly fallbackWhy: string | null;
  readonly handheld: boolean;
  readonly firefox: boolean;
  /** Chrome on Linux runs no desktop renderer unless the link asks for it (and the page lets it). */
  readonly noDesktop: boolean;
}

export interface TierPick {
  readonly tier: Tier;
  readonly preset: string | null;
  readonly why: string;
  /** A slower GPU check picked a lower tier: a later visit checks again. */
  readonly byTiming?: boolean;
}

const pick = (i: TierInputs, tier: Tier, why: string): TierPick => ({
  tier,
  why,
  preset: tier === "desktop" ? "Medium" : i.ms > 0 && i.ms <= HIGH_MS ? "High" : null,
});

const has = (i: TierInputs): { sm5: boolean; deferred: boolean } => ({
  sm5: i.stage.sm5 && !i.noDesktop,
  deferred: i.stage.deferred,
});

/** The automatic pick, when nothing asked for a tier. */
const AUTO_RULES: readonly (readonly [string, (i: TierInputs) => TierPick | null])[] = [
  [
    "forward-only stage",
    (i) => (!has(i).sm5 && !has(i).deferred ? pick(i, "forward", "this build has the forward renderer only") : null),
  ],
  ["tab fell back", (i) => (i.fallbackWhy ? pick(i, "forward", i.fallbackWhy) : null)],
  ["asked", (i) => (i.choice ? resolveChoice(i, i.choice.tier, "chosen " + i.choice.from) : null)],
  ["handheld", (i) => (i.handheld ? pick(i, "forward", "a phone or tablet") : null)],
  [
    "firefox",
    (i) =>
      i.firefox && has(i).deferred ? pick(i, "forward", "Firefox: forward until deferred is validated there") : null,
  ],
  [
    "no desktop features",
    (i) =>
      !has(i).deferred && desktopMissing(i).length
        ? pick(i, "forward", "the GPU has no " + desktopMissing(i).join(", "))
        : null,
  ],
  ["no timing", (i) => (i.ms > 0 ? null : pick(i, "forward", "no GPU timing"))],
  [
    "below the class",
    (i) => (i.ms <= CLASS_MS ? null : { ...pick(i, "forward", "a GPU below the tier's class"), byTiming: true }),
  ],
  ["desktop class", (i) => (has(i).sm5 && !desktopMissing(i).length ? pick(i, "desktop", "GPU class") : null)],
  ["deferred class", (i) => (has(i).deferred ? deferredOr(i, "GPU class") : null)],
];

function desktopMissing(i: TierInputs): string[] {
  if (!i.adapter) return DESKTOP_FEATURES;
  const features = i.adapter.features;
  return [
    ...new Set([...DESKTOP_FEATURES.filter((f) => !features.includes(f)), ...shortfall("desktop", i.adapter, i.stage)]),
  ];
}

function deferredOr(i: TierInputs, why: string): TierPick {
  const short = shortfall("deferred", i.adapter, i.stage);
  return short.length
    ? pick(i, "forward", `${why}; the GPU lacks the deferred renderer's ${short.join(", ")}`)
    : pick(i, "deferred", why);
}

export function pickTier(i: TierInputs): TierPick {
  for (const [, rule] of AUTO_RULES) {
    const result = rule(i);
    if (result) return result;
  }
  return pick(i, "forward", "the desktop tier only when asked for");
}

/** An asked-for tier, stepped down to the best one this stage and GPU can run, with each reason. */
export function resolveChoice(i: TierInputs, choice: Tier, why: string): TierPick {
  if (i.fallbackWhy) return pick(i, "forward", i.fallbackWhy);
  if (choice === "forward") return pick(i, "forward", why);
  const causes = choice === "desktop" ? desktopCauses(i) : [];
  if (choice === "desktop" && !causes.length) return pick(i, "desktop", why);
  if (choice === "desktop" && i.firefox) return pick(i, "forward", causes.join("; "));
  const deferredCauses = deferredBlockers(i);
  if (!deferredCauses.length) return pick(i, "deferred", causes.length ? causes.join("; ") : why);
  return pick(i, "forward", [...causes, ...deferredCauses].join("; "));
}

function deferredBlockers(i: TierInputs): string[] {
  if (!has(i).deferred) return ["this build has no deferred renderer"];
  const short = shortfall("deferred", i.adapter, i.stage);
  return short.length ? ["the GPU lacks the deferred renderer's " + short.join(", ")] : [];
}

function desktopCauses(i: TierInputs): string[] {
  if (!has(i).sm5)
    return [
      i.noDesktop ? "the desktop renderer does not run in a Linux browser" : "this build has no desktop renderer",
    ];
  const missing = desktopMissing(i);
  return missing.length ? ["the GPU lacks the desktop renderer's " + missing.join(", ")] : [];
}

/** The forward and deferred tiers run the engine with 2 task-graph workers, as does every tier on a phone or tablet. */
export const WORKER_CAP = "-WebWorkerThreads=2";

/** The pick's preset and worker cap. No renderer switch: the engine draws the shading path the project was cooked with. */
export function tierArgs(p: { tier: Tier; preset: string | null }, cls: DeviceClass): string[] {
  const preset = p.preset ? ["-WebQualityPreset=" + p.preset] : [];
  const cap = p.tier !== "desktop" || cls !== "desktop" ? [WORKER_CAP] : [];
  return [...preset, ...cap];
}

/** The tier the RHI will run for this command line, as it reads the switches; used for the tier's file prefetch. */
export function runningTier(args: readonly string[], stage: StageTiers, adapter: AdapterFacts | null): Tier {
  const given = tierSwitches(args);
  const known = !stage.unread;
  const runs = (tier: "deferred" | "desktop"): boolean =>
    (!known || (tier === "desktop" ? stage.sm5 : stage.deferred)) && !shortfall(tier, adapter, stage).length;
  if ((given.has("-webgpusm5") || (stage.sm5 && !given.has("-webgpunosm5"))) && runs("desktop")) return "desktop";
  if (given.has("-webgpunomobiledeferred")) return "forward";
  if (given.has("-webgpumobiledeferred")) return runs("deferred") ? "deferred" : "forward";
  return stage.deferred && runs("deferred") ? "deferred" : "forward";
}

// The one reader of the renderer-tier switches on a command line. It reads them as the engine's FParse does: "-" or "/",
// any case, outside quotes; a word in quotes is never a switch.
export const TIER_SWITCHES = [
  "-webgpusm5",
  "-webgpunosm5",
  "-webgpumobiledeferred",
  "-webgpunomobiledeferred",
] as const;
export type TierSwitch = (typeof TIER_SWITCHES)[number];

/** The switches that raise the tier above forward. */
const RAISING: readonly TierSwitch[] = ["-webgpusm5", "-webgpumobiledeferred"];

export function tierSwitchOf(word: string): TierSwitch | null {
  const normal = word.toLowerCase().replace(/^\//, "-");
  return (TIER_SWITCHES as readonly string[]).includes(normal) ? (normal as TierSwitch) : null;
}

/** Splits one argument into alternating word and space runs, keeping quoted spaces inside their word. */
function runs(arg: string): string[] {
  const out = [""];
  let quoted = false;
  for (const c of arg) {
    const space = !quoted && /\s/.test(c);
    const inSpaceRun = out.length % 2 === 0;
    if (space !== inSpaceRun) out.push("");
    out.push((out.pop() ?? "") + c);
    if (c === '"') quoted = !quoted;
  }
  return out;
}

/** The words of one argument. An argument with spaces but no quotes reached the engine quoted whole, so it is one word. */
export function wordsOf(arg: string): string[] {
  if (/\s/.test(arg) && !arg.includes('"')) return [arg];
  return runs(arg).filter((run, i) => i % 2 === 0 && run !== "");
}

export function tierSwitches(args: readonly string[]): Set<TierSwitch> {
  const found = new Set<TierSwitch>();
  for (const word of args.flatMap(wordsOf)) {
    const s = tierSwitchOf(word);
    if (s) found.add(s);
  }
  return found;
}

/** True when the command line asks for a tier above forward. */
export function asksUpperTier(args: readonly string[]): boolean {
  const s = tierSwitches(args);
  return s.has("-webgpusm5") || (s.has("-webgpumobiledeferred") && !s.has("-webgpunomobiledeferred"));
}

const raises = (word: string): boolean => {
  const s = tierSwitchOf(word);
  return s !== null && RAISING.includes(s);
};

/** Removes the raising words from one argument and keeps the rest of its spacing. */
function withoutRaising(arg: string): string {
  const parts = runs(arg);
  const kept: string[] = [];
  parts.forEach((part, i) => {
    const isWord = i % 2 === 0;
    if (!isWord || !raises(part)) {
      kept.push(part);
      return;
    }
    const before = kept.pop();
    if (before !== undefined) kept.push(before.slice(1));
    else if (i + 1 < parts.length) parts[i + 1] = (parts[i + 1] ?? "").slice(1);
  });
  return kept.join("");
}

/** After a GPU fallback the tab runs forward: every switch that raises the tier goes, and the rest stays as written. */
export function dropRaisingSwitches(args: readonly string[]): { kept: string[]; dropped: string[] } {
  const dropped = args.flatMap(wordsOf).filter(raises);
  if (!dropped.length) return { kept: [...args], dropped };
  const kept = args.map((a) => (wordsOf(a).some(raises) ? withoutRaising(a) : a)).filter((a) => a !== "");
  return { kept, dropped };
}
