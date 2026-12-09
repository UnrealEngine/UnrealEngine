// Prefetch order: the start-up files, the picked tier's files, and each page's release of its late files.
import type { Tier } from "../shared/manifest.ts";
import { fileKind, type FileKind, type FileMap } from "./manifest.ts";

/** If the page sends no ready release this long after its start-up files are in, the worker releases the untagged late files. */
export const LATE_RELEASE_MS = 20_000;

/** A tier's loose files that the engine reads on the way to its first frame; the others load when read. */
const TIER_BOOT_FILE = /^(?:GlobalShaderCache-|ShaderArchive-Global-|PipelinePrewarm-)/i;

const nameOf = (url: string): string => url.slice(url.lastIndexOf("/") + 1);
const urlsWhere = (files: FileMap, keep: (url: string) => boolean): string[] => [...files.keys()].filter(keep);

/** The game's script first, alone, so a slow link spends itself on what the engine needs first; then the boot containers. */
export function startupFiles(files: FileMap): { readonly code: string[]; readonly data: string[] } {
  return { code: ofKind(files, "script"), data: ofKind(files, "boot") };
}

const ofKind = (files: FileMap, kind: FileKind): string[] =>
  [...files].filter(([url, entry]) => fileKind(url, entry) === kind).map(([url]) => url);

/** A tier's container (and its cold .pak/.utoc), plus its loose boot files. Its late cold code waits for the release. */
export function tierStartFiles(files: FileMap, tier: Tier): string[] {
  return urlsWhere(files, (url) => {
    const entry = files.get(url);
    if (entry?.tier !== tier) {
      return false;
    }
    const kind = fileKind(url, entry);
    return kind === "tier-container" || (kind === "tier-file" && TIER_BOOT_FILE.test(nameOf(url)));
  });
}

/**
 * A page's late files: the untagged ones, plus its tier's when the tier is known. Chunks that carry a late .pak (text and
 * fonts a visit rarely reads) load last, so a map's container is not slowed by them.
 */
export function lateFiles(files: FileMap, tier: Tier | undefined): string[][] {
  const late = urlsWhere(files, (url) => {
    const entry = files.get(url);
    return entry?.late === true && (entry.tier === undefined || entry.tier === tier);
  });
  const chunkOf = (url: string): string => (nameOf(url).split("-")[0] ?? "").toLowerCase();
  const textChunks = new Set(late.filter((url) => url.endsWith(".pak")).map(chunkOf));
  return [late.filter((url) => !textChunks.has(chunkOf(url))), late.filter((url) => textChunks.has(chunkOf(url)))];
}

/** One page's progress through its late files. Per page: one worker serves every tab, and each tab is released on its own. */
export interface Release {
  readonly picked: Tier | undefined;
  readonly released: boolean;
  /** The page's own ready release came: the renderer's tier is final by then. */
  readonly ready: boolean;
  readonly lateTiers: readonly Tier[];
}

export const NOT_RELEASED: Release = { picked: undefined, released: false, ready: false, lateTiers: [] };

export interface Step {
  readonly release: Release;
  /** Groups of files to load, one group after the other. */
  readonly load: readonly (readonly string[])[];
}

/** The page picked a tier; a second pick is the renderer's fallback. A tier known after the release gets its late files now. */
export function onTierPick(state: Release, tier: Tier, files: FileMap): Step {
  const known = state.released && (state.picked !== undefined || state.ready);
  const lateNow = known && !state.lateTiers.includes(tier);
  const late = lateNow
    ? lateFiles(files, tier).map((group) => group.filter((url) => files.get(url)?.tier === tier))
    : [];
  return {
    release: { ...state, picked: tier, lateTiers: lateNow ? [...state.lateTiers, tier] : state.lateTiers },
    load: [tierStartFiles(files, tier), ...late],
  };
}

/** The game is ready (the page's release names its renderer's tier), or the worker's own timer or a warm start fired. */
export function onRelease(
  state: Release,
  why: "ready" | "timer" | "warm",
  tier: Tier | undefined,
  files: FileMap,
): Step {
  if (why !== "ready" && state.released) {
    return { release: state, load: [] };
  }
  // Only the ready release knows the tier the renderer runs; an earlier one loads no tier's cold code.
  const known = why === "ready" ? (tier ?? state.picked) : undefined;
  const loaded = known === undefined || state.lateTiers.includes(known) ? state.lateTiers : [...state.lateTiers, known];
  return {
    release: { ...state, released: true, ready: state.ready || why === "ready", lateTiers: loaded },
    load: lateFiles(files, known),
  };
}

export interface WarmFacts {
  /** Every start-up file is stored: there is no boot download to protect. */
  readonly bootStored: boolean;
  readonly lateMissing: boolean;
  /** The stage has tier files, so which tier's start files must be in is known only at the pick. */
  readonly tiered: boolean;
  /** undefined before the pick. */
  readonly tierStartStored: boolean | undefined;
}

/** A warm start releases the late files at once. First matching row wins. */
const WARM_RULES: readonly (readonly [string, (f: WarmFacts) => boolean, boolean])[] = [
  ["a boot download still needs the link", (f) => !f.bootStored, false],
  ["nothing late is missing", (f) => !f.lateMissing, false],
  [
    "a tiered stage waits until the picked tier's start files are in",
    (f) => f.tiered && f.tierStartStored !== true,
    false,
  ],
  ["warm: the late files load now", () => true, true],
];

export function warmRelease(facts: WarmFacts): boolean {
  return WARM_RULES.find(([, matches]) => matches(facts))?.[2] ?? false;
}
