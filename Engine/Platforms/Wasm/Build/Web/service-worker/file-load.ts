// One FileLoad per (url, sha256): it downloads a listed file once, checks each piece, stores it and answers reads meanwhile.
import { pieceCount, pieceRange, PIECE_BYTES, type CacheEntry } from "../shared/manifest.ts";
import type { FileVersion } from "../shared/messages.ts";
import { concat, PieceCutter, type Bytes, type Piece } from "./pieces.ts";
import type { Store } from "./store.ts";

export type LoadState =
  /** Looking for a stored copy and for pieces a cut-off load kept. */
  | "checking"
  /** Bytes arriving; checked pieces answer reads. */
  | "downloading"
  /** Every piece and the index entry are in Cache Storage. */
  | "stored"
  /** Checked but not stored (a cache write failed): later reads go to the network. */
  | "unstored"
  /** The host's bytes differ from the list. */
  | "mismatched"
  /** An HTTP error, or the network broke (`broken`: tried again on the next page load). */
  | "failed"
  /** Every page that wanted it stopped. */
  | "aborted";

export type LoadEvent =
  | "found-stored"
  | "body-arrives"
  | "refetch"
  | "all-stored"
  | "not-stored"
  | "differs"
  | "failed"
  | "aborted"
  | "unreadable";

/** Every allowed move. Anything else is a bug, and `move` throws. */
const MOVES: Readonly<Record<LoadState, Partial<Record<LoadEvent, LoadState>>>> = {
  checking: { "found-stored": "stored", "body-arrives": "downloading", failed: "failed", aborted: "aborted" },
  downloading: {
    refetch: "downloading",
    "all-stored": "stored",
    "not-stored": "unstored",
    differs: "mismatched",
    failed: "failed",
    aborted: "aborted",
  },
  stored: { unreadable: "failed" },
  unstored: {},
  mismatched: {},
  failed: {},
  aborted: {},
};

export function nextState(state: LoadState, event: LoadEvent): LoadState | undefined {
  return MOVES[state][event];
}

/** States a load ends in; it does no more work after one of them. */
const OVER: ReadonlySet<LoadState> = new Set(["stored", "unstored", "mismatched", "failed", "aborted"]);
export const isOver = (state: LoadState): boolean => OVER.has(state);

/** Whether a read or prefetch reuses this load. An aborted load, or one the network broke, is started afresh. */
export const joinable = (load: FileLoad): boolean =>
  load.state !== "aborted" && !(load.state === "failed" && load.broken);

export interface LoadDeps {
  readonly store: Store;
  readonly fetch: (url: string, init: RequestInit) => Promise<Response>;
  readonly digest: (bytes: Bytes) => Promise<string>;
  readonly now: () => number;
  readonly progress: (url: string, loaded: number, cached: boolean) => void;
  readonly log: (text: string) => void;
}

type Outcome = "checked" | "differs" | "http-error" | "network-error" | "aborted";

/** How a download that did not end checked moves the load. */
const OUTCOME_EVENTS: Readonly<Record<Exclude<Outcome, "checked">, LoadEvent>> = {
  differs: "differs",
  "http-error": "failed",
  "network-error": "failed",
  aborted: "aborted",
};

export interface LoadFile {
  readonly url: string;
  /** The versioned URL: the network URL and the cache key. */
  readonly key: string;
  readonly entry: CacheEntry;
  /** The game's code is fetched once more on a mismatch before the load gives up. */
  readonly code: boolean;
}

export type WaitResult = "ready" | "stalled" | "over";

export class FileLoad {
  state: LoadState = "checking";
  broken = false;
  status = 0;
  got: FileVersion | undefined;
  readonly settled: Promise<void>;
  /** Pages that asked for this load; `""` is a client the worker cannot tie to a page, which never stops. */
  private readonly wanters = new Set<string>();
  private readonly abort = new AbortController();
  private readonly memory: (Bytes | undefined)[] = [];
  private checkedPieces = 0;
  private differs = false;
  private storing = true;
  private writes: Promise<void> = Promise.resolve();
  private arrival = { startedAt: 0, loaded: 0, lastByteAt: 0 };
  private wake: (() => void)[] = [];

  readonly url: string;
  readonly key: string;
  readonly entry: CacheEntry;
  private readonly code: boolean;
  private readonly deps: LoadDeps;

  constructor(file: LoadFile, deps: LoadDeps, after: Promise<void> = Promise.resolve()) {
    ({ url: this.url, key: this.key, entry: this.entry, code: this.code } = file);
    this.deps = deps;
    const now = deps.now();
    this.arrival = { startedAt: now, loaded: 0, lastByteAt: now };
    this.settled = after
      .then(() => this.run())
      .catch((error: unknown) => {
        this.crashed(error);
      })
      .finally(() => {
        this.wakeAll();
      });
  }

  want(page: string): void {
    this.wanters.add(page);
  }

  /** Aborts the load once every page that wanted it has stopped. Pieces already written stay for the next visit. */
  abandon(stopped: (page: string) => boolean): boolean {
    if (isOver(this.state) || ![...this.wanters].every(stopped)) {
      return false;
    }
    this.abort.abort();
    return true;
  }

  /** The bytes [0, end) that reads may take now. */
  availableEnd(): number {
    if (this.checkedPieces === 0) {
      return 0;
    }
    return pieceRange(this.entry.size, this.checkedPieces - 1).end;
  }

  /** The download's rate in bytes per second, 0 until it has run long enough to tell. */
  bytesPerSecond(): number {
    const seconds = (this.deps.now() - this.arrival.startedAt) / 1000;
    return seconds > 0.2 ? this.arrival.loaded / seconds : 0;
  }

  msSinceLastByte(): number {
    return this.deps.now() - this.arrival.lastByteAt;
  }

  /** Waits until [0, end) is readable, the load is over, or (stallMs > 0) no byte has come for that long. */
  async waitFor(end: number, stallMs: number): Promise<WaitResult> {
    for (;;) {
      if (this.availableEnd() >= end) {
        return "ready";
      }
      if (isOver(this.state)) {
        return "over";
      }
      const quiet = stallMs - this.msSinceLastByte();
      if (stallMs > 0 && quiet <= 0) {
        return "stalled";
      }
      await this.nextChange(stallMs > 0 ? quiet : undefined);
    }
  }

  /** Waits until the stored-copy lookup is done, so a read does not judge a stored file by a download rate of 0. */
  async untilChecked(): Promise<void> {
    while (this.state === "checking") {
      await this.nextChange(undefined);
    }
  }

  /** Bytes [start, end) of the file. Throws when they are not readable (not checked yet, or a stored piece is gone). */
  async read(start: number, end: number): Promise<Bytes> {
    if (end > this.availableEnd()) {
      throw new RangeError(`${this.url}: bytes up to ${String(end)} are not checked yet`);
    }
    const parts: Bytes[] = [];
    for (let index = Math.floor(start / PIECE_BYTES); index * PIECE_BYTES < end; index++) {
      const piece = this.memory[index] ?? (await this.deps.store.readPiece(this.key, index));
      const at = index * PIECE_BYTES;
      parts.push(piece.subarray(Math.max(0, start - at), Math.min(piece.byteLength, end - at)));
    }
    return concat(parts);
  }

  /** The whole file, piece by piece as each is checked. It errors unless the load ends checked, so no wrong code runs. */
  stream(): ReadableStream<Bytes> {
    let next = 0;
    return new ReadableStream<Bytes>({
      pull: async (controller) => {
        if (next === pieceCount(this.entry.size)) {
          await this.settled;
          if (this.state === "stored" || this.state === "unstored") {
            controller.close();
          } else {
            controller.error(new Error(`${this.url}: ${this.state}`));
          }
          return;
        }
        const { start, end } = pieceRange(this.entry.size, next);
        if ((await this.waitFor(end, 0)) !== "ready") {
          controller.error(new Error(`${this.url}: ${this.state}`));
          return;
        }
        controller.enqueue(await this.read(start, end));
        next += 1;
      },
    });
  }

  /** A stored piece could not be read back: the file is read from the network from now on. */
  unreadable(): void {
    this.move("unreadable");
  }

  /** Cache Storage itself failed (a lookup threw): the file is read from the network. */
  private crashed(error: unknown): void {
    this.deps.log(`SW ERROR ${this.url}: ${String(error)}`);
    if (!isOver(this.state)) {
      this.move("failed");
    }
  }

  private move(event: LoadEvent): void {
    const next = nextState(this.state, event);
    if (next === undefined) {
      throw new Error(`FileLoad ${this.url}: no move from ${this.state} on ${event}`);
    }
    this.state = next;
    this.wakeAll();
  }

  private async run(): Promise<void> {
    if (await this.deps.store.isStored(this.key)) {
      this.checkedPieces = pieceCount(this.entry.size);
      this.deps.progress(this.url, this.entry.size, true);
      this.move("found-stored");
      return;
    }
    const kept = await this.deps.store.keptPieces(this.key, this.entry);
    this.checkedPieces = kept;
    if (kept > 0) {
      this.deps.log(`SW RESUME ${this.url} after ${String(kept)} kept pieces`);
    }
    let outcome = await this.download(kept, "default");
    if (outcome === "differs" && this.code) {
      // A stale HTTP cache or CDN edge copy is the usual cause, so one more fetch past it.
      this.deps.log(`SW MISMATCH ${this.url}: fetching once more past the HTTP cache`);
      this.move("refetch");
      outcome = await this.download(kept, "reload");
    }
    await this.end(outcome);
  }

  private async download(firstPiece: number, cache: RequestCache): Promise<Outcome> {
    this.differs = false;
    const start = firstPiece * PIECE_BYTES;
    const init: RequestInit = { signal: this.abort.signal, cache };
    if (start > 0) {
      init.headers = { Range: `bytes=${String(start)}-` };
    }
    try {
      const response = await this.deps.fetch(this.key, init);
      if (!response.ok || !response.body || (start > 0 && response.status !== 206)) {
        this.status = response.status;
        return "http-error";
      }
      if (this.state === "checking") {
        this.move("body-arrives");
      }
      return await this.readBody(response.body, firstPiece);
    } catch {
      return this.abort.signal.aborted ? "aborted" : "network-error";
    }
  }

  private async readBody(body: ReadableStream<Bytes>, firstPiece: number): Promise<Outcome> {
    const cutter = new PieceCutter(this.entry.size, firstPiece);
    const now = this.deps.now();
    this.arrival = { startedAt: now, loaded: 0, lastByteAt: now };
    const reader = body.getReader();
    for (let chunk = await reader.read(); !chunk.done; chunk = await reader.read()) {
      this.arrival.loaded += chunk.value.byteLength;
      this.arrival.lastByteAt = this.deps.now();
      for (const piece of cutter.push(chunk.value)) {
        await this.check(piece);
      }
    }
    const end = cutter.end();
    if (end.last) {
      await this.check(end.last);
    }
    if (end.unchecked.length > 0 || this.differs) {
      this.got = { size: end.received + firstPiece * PIECE_BYTES, sha256: await this.bodyHash(end.unchecked) };
      return "differs";
    }
    return "checked";
  }

  private async check(piece: Piece): Promise<void> {
    const matches = (await this.deps.digest(piece.bytes)) === this.entry.pieces[piece.index];
    this.differs ||= !matches;
    if (piece.index < this.checkedPieces) {
      return; // a refetch: the first fetch's checked copy of this piece stays
    }
    this.memory[piece.index] = piece.bytes; // kept even when it differs, for the mismatch report's hash
    if (this.differs) {
      return;
    }
    this.checkedPieces += 1;
    this.deps.progress(this.url, this.availableEnd(), false);
    this.wakeAll();
    this.writes = this.writes.then(() => this.write(piece));
  }

  private async write(piece: Piece): Promise<void> {
    if (!this.storing || this.abort.signal.aborted) {
      return;
    }
    try {
      await this.deps.store.putPiece(this.key, piece.index, piece.bytes);
    } catch (error) {
      this.storing = false;
      this.deps.log(`SW CACHE_PUT_FAILED ${this.url}: ${String(error)} (it is read from the network after this load)`);
    }
  }

  /** The SHA-256 of everything the host sent, for the mismatch report. Only a differing body is hashed whole. */
  private async bodyHash(unchecked: readonly Bytes[]): Promise<string> {
    const parts: Bytes[] = [];
    for (let index = 0; index < this.memory.length || index < this.checkedPieces; index++) {
      parts.push(this.memory[index] ?? (await this.deps.store.readPiece(this.key, index)));
    }
    return this.deps.digest(concat([...parts, ...unchecked]));
  }

  private async end(outcome: Outcome): Promise<void> {
    await this.writes;
    const ended = this.abort.signal.aborted ? "aborted" : outcome;
    if (ended === "checked") {
      await this.finishStore();
    } else {
      this.broken = ended === "network-error";
      this.move(OUTCOME_EVENTS[ended]);
    }
    if (this.state !== "unstored") {
      this.memory.length = 0; // an unstored load's reads still in flight need its bytes; the registry drops it
    }
  }

  private async finishStore(): Promise<void> {
    if (this.storing) {
      try {
        await this.deps.store.putIndex(this.key, this.entry);
        this.move("all-stored");
        return;
      } catch (error) {
        this.deps.log(`SW CACHE_PUT_FAILED ${this.url} index: ${String(error)}`);
      }
    }
    this.move("not-stored");
  }

  private nextChange(timeoutMs: number | undefined): Promise<void> {
    return new Promise((resolve) => {
      const timer = timeoutMs === undefined ? undefined : setTimeout(resolve, timeoutMs);
      this.wake.push(() => {
        clearTimeout(timer);
        resolve();
      });
    });
  }

  private wakeAll(): void {
    const wake = this.wake;
    this.wake = [];
    for (const resolve of wake) {
      resolve();
    }
  }
}
