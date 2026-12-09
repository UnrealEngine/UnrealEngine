// The loading cover's state: its state machine, its start-up steps, and its progress line and bar.

export const COVER_STATES = ["loading", "engine", "level", "ready", "click", "lifted"] as const;
export type CoverState = (typeof COVER_STATES)[number] | "failed" | "ended";

/** The state after a request to move to `to`: never back, never out of failed or ended. */
export function coverNext(from: CoverState, to: CoverState): CoverState {
  if (from === "failed" || from === "ended") return from;
  if (to === "failed" || to === "ended") return to;
  return COVER_STATES.indexOf(to) > COVER_STATES.indexOf(from) ? to : from;
}

/** The cover is opaque until it starts to lift (or waits for a click): the CSS hides the canvas under it. */
export const coverOpaque = (state: CoverState): boolean => !["click", "lifted", "ended"].includes(state);

export const STEPS = [
  ["browser", "Checking the browser"],
  ["gpu", "Finding the graphics card"],
  ["settings", "Picking the settings"],
  ["download", "Downloading the game"],
  ["engine", "Starting the engine"],
  ["level", "Loading the level"],
] as const;
export type StepId = (typeof STEPS)[number][0];
export type StepState = "pending" | "active" | "done" | "warn";

export interface Step {
  readonly state: StepState;
  readonly detail: string;
  /** When it first went active (for "took 2.1 s"). */
  readonly since: number | null;
}

export type Steps = Readonly<Record<StepId, Step>>;

export const stepsBegin = (): Steps =>
  Object.fromEntries(STEPS.map(([id]) => [id, { state: "pending", detail: "", since: null }])) as unknown as Steps;

export interface StepChange {
  readonly id: StepId;
  readonly state: StepState;
  readonly detail?: string;
  readonly now: number;
  /** The page stopped: no step spins again (a late byte count must not restart one). */
  readonly stopped: boolean;
}

export function stepSet(steps: Steps, c: StepChange): Steps {
  if (c.state === "active" && c.stopped) return steps;
  const step = steps[c.id];
  const since = c.state === "active" ? (step.since ?? c.now) : step.since;
  return { ...steps, [c.id]: { state: c.state, detail: c.detail ?? step.detail, since } };
}

/** A stop ends every active step. */
export function stepsStop(steps: Steps): Steps {
  const out = { ...steps } as Record<StepId, Step>;
  for (const [id] of STEPS) if (out[id].state === "active") out[id] = { ...out[id], state: "pending" };
  return out;
}

export const took = (step: Step, now: number): string =>
  step.since === null ? "" : ((now - step.since) / 1000).toFixed(1) + " s";

// The cover's progress line and bar. The bar only moves forward. While byte counts arrive they own the line; once the
// download is in, the engine's and the level's lines take over and later counts move only the bar.
export interface Progress {
  /** The bar, 0..1. */
  readonly bar: number;
  readonly text: string;
  readonly download: "none" | "active" | "over";
  /** A stage line that arrived while the counts held the line, shown when the download is in. */
  readonly held: { readonly text: string; readonly fraction: number | undefined } | null;
  /** The bar went past the counts' starting point, so a held stage value must not pull it. */
  readonly counted: boolean;
  /** Ready: later reports (a late file) leave the line alone. */
  readonly frozen: boolean;
}

export type ProgressEvent =
  | { readonly type: "download"; readonly text: string; readonly fraction: number; readonly done: boolean }
  | { readonly type: "stage"; readonly text: string; readonly fraction?: number }
  | { readonly type: "download-over" }
  | { readonly type: "ready"; readonly text: string };

export const progressBegin = (text: string): Progress => ({
  bar: 0,
  text,
  download: "none",
  held: null,
  counted: false,
  frozen: false,
});

const forward = (bar: number, fraction: number | undefined): number =>
  fraction === undefined ? bar : Math.max(bar, Math.min(1, fraction));

export function progressStep(p: Progress, e: ProgressEvent): Progress {
  if (p.frozen) return p;
  switch (e.type) {
    case "ready":
      return { ...p, bar: 1, text: e.text, frozen: true };
    case "download-over":
      return downloadOver(p);
    case "download":
      return downloadCounted(p, e);
    case "stage":
      if (p.download === "active") return { ...p, held: { text: e.text, fraction: e.fraction } };
      return { ...p, text: e.text, bar: forward(p.bar, e.fraction) };
  }
}

function downloadCounted(p: Progress, e: Extract<ProgressEvent, { type: "download" }>): Progress {
  if (p.download === "over") return { ...p, bar: forward(p.bar, e.fraction) };
  const counted = p.counted || e.done || e.fraction > 0.05;
  const next: Progress = { ...p, download: "active", text: e.text, bar: forward(p.bar, e.fraction), counted };
  return e.done ? downloadOver(next) : next;
}

function downloadOver(p: Progress): Progress {
  const held = p.download === "active" ? p.held : null;
  const shown = held ? { text: held.text, bar: forward(p.bar, p.counted ? undefined : held.fraction) } : {};
  return { ...p, ...shown, download: "over", held: null };
}

/** The level's ease toward 99 %: the time constant in seconds. Firefox builds pipelines one at a time, so it waits longer. */
export const LEVEL_EASE_SECONDS = 4;
export const LEVEL_EASE_SECONDS_FIREFOX = 12;

/** The level's line and bar `seconds` after the engine started, from the bar's value then and the engine's own fraction
 *  (ue-progress; null or 0 before the engine reports one, which keeps the seconds line). */
export function levelProgress(
  seconds: number,
  from: number,
  tau: number,
  fraction: number | null,
): { text: string; fraction: number } {
  const eased = from + (0.99 - from) * (1 - Math.exp(-seconds / tau));
  if (!fraction) return { text: `Loading the level... ${seconds.toFixed(0)} s`, fraction: eased };
  const counted = from + (0.99 - from) * fraction;
  return {
    text: `Loading the level... ${String(Math.round(fraction * 100))} %`,
    fraction: Math.max(eased * 0.5, counted),
  };
}

export const megabytes = (n: number): string => (n / 1e6).toFixed(1);
