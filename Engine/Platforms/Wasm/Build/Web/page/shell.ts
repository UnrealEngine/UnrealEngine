// The intro shell (ue-shell): a project script that draws its own loading screen in #shell and hands over to the game.

/** A shell that never finishes its handoff does not hold the game back longer than this. */
export const HANDOFF_MS = 3000;

export interface Shell {
  show?(container: unknown): void;
  handoff?(): unknown;
  /** Hide the steps and the bar too, not only the default art. */
  hideLoader?: boolean;
}

export class ShellSlot {
  private shell: Shell | null = null;
  private handedOff = false;

  private readonly container: (hideLoader: boolean) => unknown;
  private readonly log: (line: string) => void;
  private readonly wait: (ms: number) => Promise<void>;

  constructor(
    container: (hideLoader: boolean) => unknown,
    log: (line: string) => void,
    wait: (ms: number) => Promise<void>,
  ) {
    this.container = container;
    this.log = log;
    this.wait = wait;
  }

  /** window.ue.shell.register(shell); one shell per page, and only before the cover lifts. */
  register(shell: Shell | null | undefined, open: boolean): boolean {
    if (this.shell || !shell || !open) return false;
    this.shell = shell;
    this.log("PAGE SHELL registered");
    try {
      shell.show?.(this.container(shell.hideLoader === true));
    } catch (error) {
      this.log("PAGE SHELL show failed: " + String(error));
    }
    return true;
  }

  /** The handoff before the cover lifts, or null without a shell. */
  handoff(now: () => number): Promise<void> | null {
    const shell = this.shell;
    if (!shell || this.handedOff) return null;
    this.handedOff = true;
    const start = now();
    return (async () => {
      try {
        await Promise.race([Promise.resolve(shell.handoff?.()), this.wait(HANDOFF_MS)]);
      } catch (error) {
        this.log("PAGE SHELL handoff failed: " + String(error));
      }
      this.log(`PAGE SHELL handoff ${String(Math.round(now() - start))} ms`);
    })();
  }
}
