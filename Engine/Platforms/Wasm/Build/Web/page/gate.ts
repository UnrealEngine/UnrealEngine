// The start gate: an iOS link preview renders the page in a visible but unfocused view, and a game that starts loading there
// spends the player's data and memory on a page nobody opened. On iOS the page waits for focus held a moment, or a touch.
import type { Host } from "./host.ts";

/** Focus must last this long: a preview takes focus briefly as it opens. */
export const FOCUS_MS = 200;
/** The "Tap to start" line shows only if the wait lasts, so a normal visit never sees it. */
export const WAIT_MS = 600;

export type GateReason =
  "harness" | "not-ios" | "isolation-reload" | "sw-reload" | "standalone" | "activation" | "focus" | "tap" | "key";

export interface GateStart {
  readonly ios: boolean;
  readonly harness: boolean;
  /** The page reloaded itself (isolation fallback or service-worker removal): the player already let it start. */
  readonly reloadedBy: "isolation-reload" | "sw-reload" | null;
  /** A home-screen app is never a preview. */
  readonly standalone: boolean;
  /** The page already had a user gesture. */
  readonly activated: boolean;
}

/** Rows in order: the first that applies opens the gate before any wait. */
const OPEN_AT_START: readonly (readonly [GateReason, (s: GateStart) => boolean])[] = [
  ["harness", (s) => s.harness],
  ["not-ios", (s) => !s.ios],
  ["isolation-reload", (s) => s.reloadedBy === "isolation-reload"],
  ["sw-reload", (s) => s.reloadedBy === "sw-reload"],
  ["standalone", (s) => s.standalone],
  ["activation", (s) => s.activated],
];

export function openAtStart(start: GateStart): GateReason | null {
  return OPEN_AT_START.find(([, applies]) => applies(start))?.[0] ?? null;
}

export interface GateState {
  readonly startedAt: number;
  readonly focusSince: number | null;
  /** "Tap to start" is showing. */
  readonly waiting: boolean;
  readonly open: GateReason | null;
}

export type GateEvent =
  | {
      readonly type: "tick";
      readonly now: number;
      readonly visible: boolean;
      readonly focused: boolean;
      readonly activated: boolean;
    }
  | { readonly type: "gesture"; readonly key: boolean }
  | { readonly type: "blur" };

export const gateBegin = (now: number): GateState => ({ startedAt: now, focusSince: null, waiting: false, open: null });

export function gateStep(state: GateState, event: GateEvent): GateState {
  if (state.open) return state;
  if (event.type === "gesture") return { ...state, open: event.key ? "key" : "tap" };
  if (event.type === "blur") return { ...state, focusSince: null };
  return tick(state, event);
}

function tick(state: GateState, event: Extract<GateEvent, { type: "tick" }>): GateState {
  if (event.activated) return { ...state, open: "activation" };
  const waiting = state.waiting || event.now - state.startedAt >= WAIT_MS;
  if (!(event.visible && event.focused)) return { ...state, waiting, focusSince: null };
  const since = state.focusSince ?? event.now;
  return { ...state, waiting, focusSince: since, open: event.now - since >= FOCUS_MS ? "focus" : null };
}

/** What the gate needs from the page while it waits: the Host's clock, focus and gestures, and the waiting line. */
export type GateHost = Pick<Host, "now" | "visible" | "focused" | "activated" | "gestures" | "every" | "log"> & {
  showWaiting(): void;
};

/** Resolves with the reason the gate opened. */
export function runGate(start: GateStart, host: GateHost): Promise<GateReason> {
  const atStart = openAtStart(start);
  host.log(`PAGE VISIT gate ${String(Math.round(host.now()))} open=${atStart ?? "0"}`);
  if (atStart) return Promise.resolve(atStart);
  return new Promise((resolve) => {
    let state = gateBegin(host.now());
    const apply = (event: GateEvent): void => {
      const before = state;
      state = gateStep(state, event);
      if (state.waiting && !before.waiting) {
        host.showWaiting();
        host.log(`PAGE VISIT wait ${String(Math.round(host.now()))}`);
      }
      if (!state.open) return;
      stopListening();
      stopTicking();
      host.log(`PAGE VISIT start ${String(Math.round(host.now()))} reason=${state.open}`);
      resolve(state.open);
    };
    const tick = (): void => {
      apply({
        type: "tick",
        now: host.now(),
        visible: host.visible(),
        focused: host.focused(),
        activated: host.activated(),
      });
    };
    const stopListening = host.gestures(
      (key) => {
        apply({ type: "gesture", key });
      },
      () => {
        apply({ type: "blur" });
      },
    );
    const stopTicking = host.every(50, tick);
    tick();
  });
}
