// Dev only (?ue-session=1, set by `uewasm serve` and UAT -run): every console line goes to the server's __ue/log, and an
// EventSource on __ue/session tells the server the tab is still open.
import { LOG, SERVE } from "../shared/contract.gen.ts";

/** Lines per POST stay under this, so one large burst does not make one huge request. */
export const BATCH_BYTES = 1 << 19;
/** One line is cut here; a long line is a stack or a dump, and its start says what it is. */
export const LINE_BYTES = 1 << 16;
export const RETRY_MS = 250;
export const MAX_FAILURES = 3;

const FLUSH_NOW = new RegExp(`^(?:${LOG.flushOn.join("|")})\\b`);

/** Takes the lines that fit one POST off the front of the queue (always at least one). */
export function takeBatch(queue: string[]): string[] {
  let count = 0;
  let size = 0;
  while (count < queue.length && (count === 0 || size + (queue[count]?.length ?? 0) < BATCH_BYTES)) {
    size += (queue[count]?.length ?? 0) + 1;
    count++;
  }
  return queue.splice(0, count);
}

/** One console call as one log line: continuation lines are indented so the server keeps them with their first. */
export const logLine = (args: readonly unknown[]): string =>
  args.map(String).join(" ").slice(0, LINE_BYTES).replace(/\r?\n/g, "\n\t");

export interface SessionHost {
  post(url: string, body: string): Promise<{ ok: boolean; status: number }>;
  after(ms: number, run: () => void): void;
}

/** Sends console lines to the server in order, in batches; a flush line goes at once. Stops for good on 404 or 3 failures. */
export class LogForwarder {
  private readonly queue: string[] = [];
  private sending: Promise<void> = Promise.resolve();
  private stopped = false;
  private timer = false;
  private failures = 0;

  private readonly host: SessionHost;

  constructor(host: SessionHost) {
    this.host = host;
  }

  line(text: string): void {
    if (this.stopped) return;
    this.queue.push(text);
    if (FLUSH_NOW.test(text)) this.send();
    else this.later();
  }

  private later(): void {
    if (this.timer) return;
    this.timer = true;
    this.host.after(RETRY_MS, () => {
      this.timer = false;
      this.send();
    });
  }

  private send(): void {
    this.sending = this.sending.then(() => this.sendBatch());
  }

  private async sendBatch(): Promise<void> {
    const lines = this.stopped ? [] : takeBatch(this.queue);
    if (!lines.length) return;
    try {
      const response = await this.host.post(SERVE.endpoints.log, lines.join("\n") + "\n");
      if (response.status === 404) this.stopped = true;
      else if (!response.ok) this.failed(lines);
      else {
        this.failures = 0;
        if (this.queue.length) this.send();
      }
    } catch {
      this.failed(lines);
    }
  }

  private failed(lines: string[]): void {
    this.queue.unshift(...lines);
    if (++this.failures >= MAX_FAILURES) this.stopped = true;
    else this.later();
  }
}

export interface EventSourceLike {
  readonly url: string;
  readonly readyState: number;
  onerror: (() => void) | null;
  addEventListener(type: string, listener: (event: { data?: unknown }) => void): void;
  close(): void;
}

/** The keep-alive. The server names itself in its first event; after a drop the page reconnects to that server only. */
export function keepSessionOpen(open: (url: string) => EventSourceLike | null): void {
  let serverId = "";
  const connect = (url: string): void => {
    const source = open(url);
    if (!source) return;
    source.addEventListener("ue-server", (event) => {
      if (!serverId) serverId = typeof event.data === "string" ? event.data : "";
    });
    source.onerror = () => {
      const closed = 2;
      if (!serverId || source.readyState === closed || source.url.includes("?server=")) return;
      source.close();
      connect(`${SERVE.endpoints.session}?server=${encodeURIComponent(serverId)}`);
    };
  };
  connect(SERVE.endpoints.session);
}

export const LOG_HEADERS: Readonly<Record<string, string>> = { [SERVE.logHeader]: "1" };
