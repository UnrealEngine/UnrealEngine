// The game's AudioContext (Module.ueAudioContext): resumed on the player's first gesture, since browsers start it
// suspended, and silent while the tab is hidden. The page resumes only contexts it suspended itself, never one the game
// paused or closed.

export interface AudioContextLike {
  readonly state: string;
  resume(): Promise<void>;
  suspend(): Promise<void>;
  close(): Promise<void>;
}

export interface AudioHost {
  context(): AudioContextLike | null;
  hidden(): boolean;
  /** navigator.mediaSession.playbackState. */
  mediaState(state: "paused" | "none"): void;
  every(ms: number, run: () => void): () => void;
}

/** While hidden, the page checks this often for a context that started (or was made) since. */
export const HIDDEN_WATCH_MS = 1000;

/** "interrupted" (Safari) counts as playing: it resumes on its own when the interruption ends. */
const playing = (c: AudioContextLike): boolean => c.state === "running" || c.state === "interrupted";

export class AudioKeeper {
  /** The context the page suspended because the tab was hidden. */
  private suspendedByPage: AudioContextLike | null = null;
  /** The page's latest resume still in flight (the context reads "suspended" until it lands). */
  private resuming: { context: AudioContextLike } | null = null;
  private stopWatch: (() => void) | null = null;

  private readonly host: AudioHost;

  constructor(host: AudioHost) {
    this.host = host;
  }

  /** A pointer, key or touch: the gesture browsers require before sound plays. */
  gesture(): void {
    const context = this.host.context();
    if (context && context.state !== "running" && context.state !== "closed" && !this.host.hidden())
      this.resume(context);
  }

  /** The tab was hidden (visibilitychange or pagehide). */
  hide(): void {
    this.suspendIfPlaying();
    this.watch();
  }

  /** The tab is visible again (visibilitychange or pageshow). */
  show(): void {
    if (this.host.hidden()) {
      this.watch();
      return;
    }
    this.stopWatch?.();
    this.stopWatch = null;
    const context = this.suspendedByPage;
    if (!context) return;
    this.suspendedByPage = null;
    this.host.mediaState("none");
    if (context === this.host.context() && context.state !== "closed") this.resume(context);
  }

  /** The page stopped: the game's sound ends with it. Returns the context's state before, for the log. */
  close(): string {
    const context = this.host.context();
    if (!context) return "none";
    const state = context.state;
    if (state !== "closed") void context.close().catch(() => undefined);
    return state;
  }

  private resume(context: AudioContextLike): void {
    const resuming = { context };
    this.resuming = resuming;
    void context
      .resume()
      .catch(() => undefined)
      .then(() => {
        if (this.resuming === resuming) this.resuming = null;
      });
  }

  private suspendIfPlaying(): void {
    const context = this.host.context();
    const resumePending = this.resuming?.context === context;
    if (!context || context.state === "closed" || !(playing(context) || resumePending)) return;
    this.resuming = null;
    this.suspendedByPage = context;
    void context.suspend().catch(() => undefined);
    this.host.mediaState("paused");
  }

  /** A page opened hidden has no hide event, and a context made while hidden must not play: check while hidden. */
  watch(): void {
    if (this.stopWatch || !this.host.hidden()) return;
    this.stopWatch = this.host.every(HIDDEN_WATCH_MS, () => {
      if (!this.host.hidden()) {
        this.show();
        return;
      }
      this.suspendIfPlaying();
    });
  }
}
