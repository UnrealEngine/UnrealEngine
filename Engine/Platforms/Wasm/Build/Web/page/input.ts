// The key hint (ue-hint), Tab kept in the game, the right button kept in the game, and the pointer-lock hook the engine
// calls (Module.ueWebPage).

/** "Esc=Menu;Tab=Controls" -> [["Esc", "Menu"], ["Tab", "Controls"]]. */
export function parseHint(text: string): [string, string][] {
  return text
    .split(";")
    .map((s) => s.trim())
    .filter(Boolean)
    .map((s) => {
      const i = s.indexOf("=");
      return i > 0 ? [s.slice(0, i).trim(), s.slice(i + 1).trim()] : [s, ""];
    });
}

export interface HintFacts {
  readonly keys: readonly (readonly [string, string])[];
  readonly soundSuspended: boolean;
  /** The cover lifted and the game plays (no stop, no end). */
  readonly playing: boolean;
  /** The game released the mouse (a menu is open). */
  readonly inMenu: boolean;
}

export interface HintView {
  readonly hidden: boolean;
  readonly soundPrompt: boolean;
  /** How many key plates show (a menu shows only the first). */
  readonly keysShown: number;
  /** The first plate's label; in a menu its key brings the player back. */
  readonly firstLabel: string;
}

/** With no key hints the plate shows only to ask for the click that turns the sound on. */
export function hintView(f: HintFacts): HintView {
  const hidden = !f.playing || (!f.keys.length && !f.soundSuspended);
  return {
    hidden,
    soundPrompt: f.soundSuspended,
    keysShown: f.inMenu ? Math.min(1, f.keys.length) : f.keys.length,
    firstLabel: f.inMenu ? "Back to the game" : (f.keys[0]?.[1] ?? ""),
  };
}

/** Tab belongs to the game while it plays; with a modifier it is the browser's. */
export const keepsTab = (
  e: { key: string; altKey: boolean; ctrlKey: boolean; metaKey: boolean },
  playing: boolean,
): boolean => playing && e.key === "Tab" && !e.altKey && !e.ctrlKey && !e.metaKey;

export interface LockTarget {
  requestPointerLock(options?: { unadjustedMovement: boolean }): Promise<void> | undefined;
}

/** Module.ueWebPage: the engine sets `wanted` while the game wants the mouse and calls lock(); a click asks again. */
export interface PageHook {
  wanted: boolean;
  lock(): void;
}

/** Raw mouse movement first; Linux and macOS refuse it, so the plain lock follows. */
export function makePageHook(canvas: LockTarget, locked: () => boolean, wanted: boolean): PageHook {
  const hook: PageHook = {
    wanted,
    lock() {
      if (!hook.wanted || locked()) return;
      try {
        canvas
          .requestPointerLock({ unadjustedMovement: true })
          ?.catch(() => canvas.requestPointerLock()?.catch(() => undefined));
      } catch {
        // A browser without the options argument throws; the next click asks again.
      }
    },
  };
  return hook;
}

export interface MenuTarget {
  addEventListener(type: "contextmenu", listener: (event: { preventDefault(): void }) => void): void;
}

/** The right button is game input, so a right click on the canvas never opens the browser's menu. */
export function keepRightClick(canvas: MenuTarget): void {
  canvas.addEventListener("contextmenu", (event) => {
    event.preventDefault();
  });
}
