// What the worker tells pages about the host's files: file problems (error status, cut short) and mismatches.
import type { CacheEntry } from "../shared/manifest.ts";
import type { FileVersion, WorkerToPage } from "../shared/messages.ts";

export interface AnswerFacts {
  readonly status: number;
  /** The worker made this answer itself (X-UE-Cache), so it says nothing about the host's file. */
  readonly fromWorker: boolean;
  /** An encoded body's length says nothing about the file's size. */
  readonly encoded: boolean;
  readonly contentLength: number | undefined;
  /** The total from `Content-Range: bytes a-b/N` or `bytes *\/N`. */
  readonly rangeTotal: number | undefined;
  /** Where the read's Range started, if it had one. */
  readonly rangeStart: number | undefined;
  readonly listedSize: number;
}

export type Verdict =
  | { readonly kind: "report"; readonly why: string; readonly got: number }
  | { readonly kind: "log"; readonly why: string }
  | { readonly kind: "fine" };

const bytesGot = (f: AnswerFacts): number | undefined => (f.status === 206 ? f.rangeTotal : f.contentLength);
const refused = (f: AnswerFacts): boolean => f.status === 416;

/** First matching row wins. */
const ANSWER_RULES: readonly (readonly [string, (f: AnswerFacts) => boolean, (f: AnswerFacts) => Verdict])[] = [
  ["the worker's own answer", (f) => f.fromWorker, () => ({ kind: "fine" })],
  ["an encoded 416 says nothing about the size", (f) => refused(f) && f.encoded, () => ({ kind: "fine" })],
  [
    "a 416 inside the listed size: the host's copy is cut short",
    (f) => refused(f) && (f.rangeStart ?? 0) < f.listedSize,
    (f) => ({ kind: "report", why: "cut short", got: f.rangeTotal ?? -1 }),
  ],
  ["a read past the file's end", refused, () => ({ kind: "log", why: "a read past the listed size" })],
  ["an error status", (f) => f.status >= 400, () => ({ kind: "report", why: "an error status", got: -1 })],
  ["an encoded or empty body cannot be short", (f) => f.encoded || f.listedSize === 0, () => ({ kind: "fine" })],
  [
    "fewer bytes than the list says",
    (f) => (bytesGot(f) ?? Infinity) < f.listedSize,
    (f) => ({ kind: "report", why: "cut short", got: bytesGot(f) ?? -1 }),
  ],
  ["a whole file", () => true, () => ({ kind: "fine" })],
];

export function judgeAnswer(facts: AnswerFacts): Verdict {
  const rule = ANSWER_RULES.find(([, matches]) => matches(facts));
  return rule ? rule[2](facts) : { kind: "fine" };
}

/** Reads the facts the rules need from a network answer. */
export function answerFacts(response: Response, entry: CacheEntry, rangeStart: number | undefined): AnswerFacts {
  const header = (name: string): string | null => response.headers.get(name);
  const total = /\/(\d+)$/.exec(header("Content-Range") ?? "")?.[1];
  const length = header("Content-Length");
  return {
    status: response.status,
    fromWorker: header("X-UE-Cache") !== null,
    encoded: header("Content-Encoding") !== null,
    contentLength: length === null ? undefined : Number(length),
    rangeTotal: total === undefined ? undefined : Number(total),
    rangeStart,
    listedSize: entry.size,
  };
}

/** Remembers what each page was told, so a page hears of each problem once and a reloaded page hears again. */
export class Told {
  private readonly seen = new Set<string>();

  /** True the first time this page is told this thing. */
  first(page: string, what: string): boolean {
    const id = `${page} ${what}`;
    if (this.seen.has(id)) {
      return false;
    }
    this.seen.add(id);
    return true;
  }
}

type Mismatch = Extract<WorkerToPage, { type: "mismatch" }>;

/** Mismatches seen in this worker's life. One record per versioned URL and listed size: two lists may differ in size only. */
export class Mismatches {
  private readonly records = new Map<string, Mismatch>();
  private readonly told = new Told();

  static id(key: string, entry: CacheEntry): string {
    return `${key}#${String(entry.size)}`;
  }

  /** Records a mismatch; false if it was known already. */
  add(id: string, message: Mismatch): boolean {
    if (this.records.has(id)) {
      return false;
    }
    this.records.set(id, message);
    return true;
  }

  /** A module that matched on its second fetch: the next visit may use it. */
  clear(id: string): void {
    this.records.delete(id);
  }

  get(id: string): Mismatch | undefined {
    return this.records.get(id);
  }

  refuses(id: string): boolean {
    return this.records.get(id)?.kind === "code";
  }

  /** A code record for this versioned URL, whatever its size. */
  refusesKey(key: string): boolean {
    return [...this.records].some(([id, record]) => id.startsWith(key + "#") && record.kind === "code");
  }

  /** The records this page has not been told of. `again` resends all of them (the page asked). */
  untold(page: string, again: boolean): Mismatch[] {
    return [...this.records].filter(([id]) => this.told.first(page, id) || again).map(([, message]) => message);
  }

  all(): Mismatch[] {
    return [...this.records.values()];
  }
}

export function mismatchMessage(entry: CacheEntry, code: boolean, got: FileVersion): Mismatch {
  return {
    type: "mismatch",
    kind: code ? "code" : "data",
    url: entry.url,
    expected: { size: entry.size, sha256: entry.sha256 },
    got,
  };
}
