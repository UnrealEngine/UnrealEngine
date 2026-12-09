// When the cover lifts. The engine says the game is ready (the UE_RUN READY line, or the ue-ready event for a build whose
// log does not reach the page); a game that asked for it signals its own ready; the engine's pipeline hold may keep the
// cover up a little longer; ue-start=click waits for the player; and the cover never lifts before the first canvas frame.

/** How long the page waits for the ready line after the event, for a build that prints. */
export const READY_LINE_WAIT_MS = 65_000;
/** How long a game that said it would signal ready gets after the engine's marker. */
export const GAME_READY_WAIT_MS = 60_000;
/** A canvas that never presents a frame does not keep the cover up longer than this. */
export const FIRST_FRAME_WAIT_MS = 3_000;
/** The engine's hold cap, plus this, is the page's own cap. */
export const HOLD_SLACK_MS = 1_000;

export type ReadyState =
  | "starting"
  | "awaiting-game"
  | "holding"
  | "awaiting-click"
  | "awaiting-frame"
  | "awaiting-shell"
  | "lifted"
  | "stopped";

export interface ReadyHost {
  after(ms: number, run: () => void): () => void;
  log(line: string): void;
  /** The cover shows "Ready" (and "click to play" when it waits). */
  showReady(waitsForClick: boolean): void;
  /** The cover waits for a click or Enter. */
  awaitClick(): void;
  lift(): void;
  /** Why the hold is skipped: the download is not in, so holding would only wait on the network ('' when it is in). */
  downloadPending(): string;
  /** The intro shell's handoff, or null without a shell. */
  shellHandoff(): Promise<void> | null;
}

export interface ReadyOptions {
  readonly startOnClick: boolean;
  /** An automated run: no cover, so it "lifts" at once. */
  readonly harness: boolean;
}

export class ReadyFlow {
  state: ReadyState = "starting";
  private printing = false;
  private gameExpected = false;
  private engineMarked = false;
  private holdCapMs = 0;
  private settled = false;
  private canvasFrame = false;
  private cancelTimer: () => void = () => undefined;

  private readonly host: ReadyHost;
  private readonly options: ReadyOptions;

  constructor(host: ReadyHost, options: ReadyOptions) {
    this.host = host;
    this.options = options;
  }

  /** The engine printed a line: its log reaches the page, so the ready line will come. */
  printed(): void {
    this.printing = true;
  }

  /** The ue-ready event. */
  readyEvent(): void {
    if (!this.printing) this.engineReady();
    else
      this.host.after(READY_LINE_WAIT_MS, () => {
        this.engineReady();
      });
  }

  /** The UE_RUN READY line. */
  engineReady(): void {
    if (this.state !== "starting" || this.engineMarked) return;
    this.engineMarked = true;
    if (!this.gameExpected) {
      this.ready();
      return;
    }
    this.state = "awaiting-game";
    this.host.log(
      `PAGE READY engine marker: waiting for the game's signal (at most ${String(GAME_READY_WAIT_MS / 1000)} s)`,
    );
    this.cancelTimer = this.host.after(GAME_READY_WAIT_MS, () => {
      this.host.log("PAGE READY fallback: no game signal after the engine marker");
      this.ready();
    });
  }

  /** The game will send its own ready signal (window.ue.expectGameReady()). */
  expectGame(): void {
    if (this.state !== "starting" || this.engineMarked) return;
    this.gameExpected = true;
    this.host.log("PAGE READY the game will signal it is ready");
  }

  /** The game's ready signal (window.ue.gameReady() or the ue-game-ready event). */
  gameReady(): void {
    if (!this.gameExpected) {
      this.host.log("PAGE READY game signal ignored: the game did not say it would send one");
      return;
    }
    if (this.state !== "starting" && this.state !== "awaiting-game") return;
    this.cancelTimer();
    this.ready();
  }

  /** The engine announced a pipeline hold (ue-hold or UE_RUN HOLD); after ready it is too late to hold. */
  holdAnnounced(capMs: number): void {
    if (this.state === "starting" || this.state === "awaiting-game") this.holdCapMs = Math.max(0, capMs);
  }

  /** The engine's hold ended (ue-settled or UE_RUN SETTLED). */
  holdSettled(reason: string): void {
    this.settled = true;
    if (this.state === "holding") this.release(reason || "settled");
  }

  canvasFramed(): void {
    this.canvasFrame = true;
    if (this.state === "awaiting-frame") this.lift();
  }

  clicked(): void {
    if (this.state === "awaiting-click") this.lift();
  }

  /** The page stopped or the game ended: nothing lifts the cover any more. */
  stop(): void {
    this.cancelTimer();
    this.state = "stopped";
  }

  private ready(): void {
    this.host.showReady(this.options.startOnClick && !this.options.harness);
    if (!this.holdCapMs || this.settled) {
      this.proceed();
      return;
    }
    const pending = this.host.downloadPending();
    if (pending) {
      this.host.log(`PAGE HOLD skipped: the download is not in (${pending})`);
      this.proceed();
      return;
    }
    this.state = "holding";
    this.host.log(`PAGE HOLD start: the engine holds up to ${String(this.holdCapMs)} ms`);
    this.cancelTimer = this.host.after(this.holdCapMs + HOLD_SLACK_MS, () => {
      this.release("page cap");
    });
  }

  private release(why: string): void {
    this.cancelTimer();
    this.host.log("PAGE HOLD released " + why);
    this.proceed();
  }

  private proceed(): void {
    if (this.options.startOnClick && !this.options.harness) {
      this.state = "awaiting-click";
      this.host.awaitClick();
      return;
    }
    this.lift();
  }

  private lift(): void {
    if (this.options.harness || this.canvasFrame) {
      this.handOffAndLift();
      return;
    }
    this.state = "awaiting-frame";
    this.host.after(FIRST_FRAME_WAIT_MS, () => {
      if (this.state === "awaiting-frame") this.handOffAndLift();
    });
  }

  private handOffAndLift(): void {
    const handoff = this.host.shellHandoff();
    if (!handoff) {
      this.lifted();
      return;
    }
    this.state = "awaiting-shell";
    void handoff.then(() => {
      this.lifted();
    });
  }

  private lifted(): void {
    if (this.state === "stopped" || this.state === "lifted") return;
    this.state = "lifted";
    this.host.lift();
  }
}
