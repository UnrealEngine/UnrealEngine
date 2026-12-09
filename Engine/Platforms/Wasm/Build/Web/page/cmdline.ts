// The engine's command line. UE takes the map from the first word and reads a switch's first occurrence, so the order of
// the sources decides which value wins: the map, the link, the staged command line, the page script, the page settings.
import { SAFE_ARGS } from "../shared/contract.gen.ts";
import { dropRaisingSwitches } from "./tier.ts";

/** Splits as a shell does: whitespace separates, double quotes group and are removed. */
export function splitArgs(text: string): string[] {
  const out: string[] = [];
  let current = "";
  let quoted = false;
  let started = false;
  for (const ch of text) {
    if (ch === '"') {
      quoted = !quoted;
      started = true;
    } else if (!quoted && /\s/.test(ch)) {
      if (started) out.push(current);
      current = "";
      started = false;
    } else {
      current += ch;
      started = true;
    }
  }
  if (started) out.push(current);
  return out;
}

const SAFE = SAFE_ARGS.map((pattern) => new RegExp(pattern, "i"));

/** The ?args= words ue-query-args lets through: all, the safe list, or none. */
export function linkArgs(args: readonly string[], mode: string): { kept: string[]; dropped: number } {
  if (mode === "all") return { kept: [...args], dropped: 0 };
  const kept = mode === "off" ? [] : args.filter((a) => SAFE.some((re) => re.test(a)));
  return { kept, dropped: args.length - kept.length };
}

/** A map is a first word that is not a switch (a "/" switch is one only when it names a tier). */
export const isMap = (word: string | undefined): word is string =>
  !!word && !word.startsWith("-") && !/^\/webgpu(no)?(sm5|mobiledeferred)$/i.test(word);

export interface CommandLineSources {
  readonly link: readonly string[];
  /** UECommandLine.txt, split. */
  readonly staged: readonly string[];
  /** window.ueExtraArgs from a page script: a string is one argument. */
  readonly extra: readonly string[];
  /** ue-args, the browser's own args, the threading switches and the language, in that order. */
  readonly page: readonly string[];
  /** The tier, preset and resolution switches the page picked. */
  readonly picked: readonly string[];
  readonly canvas: { readonly width: number; readonly height: number };
  /** The harness's time origin. */
  readonly tail: readonly string[];
  /** This tab fell back to forward: switches that raise the tier are dropped from every outside source. */
  readonly fellBack: boolean;
}

export interface CommandLine {
  readonly args: string[];
  /** One line per source that lost a tier switch. */
  readonly notes: string[];
}

export function buildCommandLine(s: CommandLineSources): CommandLine {
  const link = [...s.link];
  const staged = [...s.staged];
  const map = isMap(link[0]) ? link.shift() : isMap(staged[0]) ? staged.shift() : undefined;
  if (isMap(staged[0])) staged.shift();
  const notes: string[] = [];
  const outside = (list: readonly string[], where: string): string[] => {
    if (!s.fellBack) return [...list];
    const { kept, dropped } = dropRaisingSwitches(list);
    if (dropped.length)
      notes.push(`PAGE ARGS dropped ${dropped.join(" ")} (${where}): this tab runs forward after its GPU fallback`);
    return kept;
  };
  const picked = namesWorkers([...s.link, ...s.staged, ...s.extra, ...s.page])
    ? s.picked.filter((a) => !isWorkers(a))
    : s.picked;
  const args = [
    ...(map ? outside([map], "the map") : []),
    ...outside(link, "the link's ?args="),
    ...outside(staged, "the staged command line"),
    ...outside(s.extra, "window.ueExtraArgs"),
    ...outside(s.page, "the page's ue-args"),
    ...picked,
    `-resx=${String(s.canvas.width)}`,
    `-resy=${String(s.canvas.height)}`,
    "-windowed",
    "-ForceRes",
    ...s.tail,
  ];
  return { args, notes };
}

const isWorkers = (a: string): boolean => /^-WebWorkerThreads=/i.test(a);
/** A project's own worker count replaces the page's cap. */
const namesWorkers = (list: readonly string[]): boolean => list.some(isWorkers);

/** The staged command line keeps -project= only for a content-only project, which runs the generic UnrealGame. */
export const stagedArgs = (text: string, game: string): string[] =>
  splitArgs(text).filter((a) => game === "UnrealGame" || !/^-project=/i.test(a));

/** The browser's language goes as -WebBrowserLang (the engine maps it to a culture), unless a -culture is given. */
export function languageArgs(language: string, others: readonly string[]): string[] {
  if (others.some((a) => /^-culture=/i.test(a))) return [];
  return /^[A-Za-z]{2,3}(?:-[A-Za-z0-9]{1,8})*$/.test(language) ? ["-WebBrowserLang=" + language] : [];
}

/** window.ueExtraArgs: a string is one argument, a list is taken as is. */
export function extraArgs(value: unknown): string[] {
  if (typeof value === "string") return value ? [value] : [];
  return Array.isArray(value) ? value.filter((a): a is string => typeof a === "string") : [];
}

// How many device pixels the canvas gets per CSS pixel. The 3D scene is capped at ue-max-dpr; a touch screen gets a denser
// canvas so the UI and text stay sharp, and the engine renders the scene at its own share of it (Module.sceneScale).
/** A touch screen's canvas density (the 3D scene keeps ue-max-dpr). */
export const TOUCH_DPR = 2;

export interface CanvasInputs {
  readonly devicePixelRatio: number;
  readonly maxDpr: number;
  /** Touch points and a coarse pointer: a phone or tablet, not a touch laptop. */
  readonly touchScreen: boolean;
  readonly cssWidth: number;
  readonly cssHeight: number;
}

export interface CanvasSize {
  readonly width: number;
  readonly height: number;
  /** Module.canvasScale: device pixels per CSS pixel. */
  readonly canvasScale: number;
  /** Module.sceneScale: the scene's share of the canvas resolution, when it is below 1. */
  readonly sceneScale: number | null;
}

export function canvasSize(i: CanvasInputs): CanvasSize {
  const device = i.devicePixelRatio || 1;
  const scene = Math.min(device, i.maxDpr || 1);
  const dense = i.touchScreen && TOUCH_DPR > scene && i.cssWidth > 0 && i.cssHeight > 0;
  const dpr = dense ? Math.min(device, TOUCH_DPR) : scene;
  return {
    width: Math.round(i.cssWidth * dpr),
    height: Math.round(i.cssHeight * dpr),
    canvasScale: dpr,
    sceneScale: dpr > scene ? scene / dpr : null,
  };
}
