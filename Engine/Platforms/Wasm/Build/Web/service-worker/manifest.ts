// The build's file list as the worker uses it: indexed by URL, each file classified, and fetched with a last-good fallback.
import { ManifestError, parseCacheList, type CacheEntry, type Tier } from "../shared/manifest.ts";

export type FileMap = ReadonlyMap<string, CacheEntry>;

/** Indexes a list by each file's absolute URL, which is what requests are matched on. */
export function indexFiles(files: readonly CacheEntry[], scope: string): FileMap {
  return new Map(files.map((entry) => [new URL(entry.url, scope).href, entry]));
}

/** A listed file's identity and its network URL: no cache between the worker and the host can return another build's bytes. */
export const versionedUrl = (url: string, entry: CacheEntry): string => `${url}?v=${entry.sha256}`;

/** The request URL as listed: no query or fragment, and the `<dir>//<name>` the fetch backend sends collapsed to one slash. */
export function fileUrlOf(requestUrl: string): string {
  const url = new URL(requestUrl);
  return url.origin + url.pathname.replace(/\/{2,}/g, "/");
}

export type FileKind = "module" | "script" | "late" | "tier-container" | "tier-file" | "boot" | "on-demand";

/** The game's .wasm, by its path. */
export const MODULE_PATH = /\/Binaries\/Wasm\/[^/]+\.wasm$/;

/** First matching row wins. Late comes before the tier rows: a tier's cold shader code is late. */
const KIND_RULES: readonly (readonly [FileKind, (url: string, entry: CacheEntry) => boolean])[] = [
  ["module", (url) => MODULE_PATH.test(url)],
  ["script", (url) => /\/Binaries\/Wasm\/[^/]+\.js$/.test(url)],
  ["late", (_, entry) => entry.late === true],
  ["tier-container", (url, entry) => entry.tier !== undefined && url.includes("/Content/TierPaks/")],
  ["tier-file", (_, entry) => entry.tier !== undefined],
  ["boot", (url) => url.includes("/Content/Paks/")],
  ["on-demand", () => true],
];

export function fileKind(url: string, entry: CacheEntry): FileKind {
  return KIND_RULES.find(([, matches]) => matches(url, entry))?.[0] ?? "on-demand";
}

/** The game's code: a mismatch here stops the page instead of warning. */
export const isCode = (url: string, entry: CacheEntry): boolean => ["module", "script"].includes(fileKind(url, entry));

export const isTier = (value: unknown, tiers: readonly Tier[]): value is Tier => tiers.includes(value as Tier);

export type ListAnswer =
  { readonly kind: "files"; readonly list: readonly CacheEntry[]; readonly files: FileMap } | { readonly kind: "off" };

export interface ListDeps {
  readonly scope: string;
  readonly fetch: (url: string, init: RequestInit) => Promise<Response>;
  readonly lastGood: () => Promise<readonly CacheEntry[]>;
  readonly keep: (list: readonly CacheEntry[]) => Promise<void>;
  readonly log: (text: string) => void;
  readonly now: () => number;
}

/** After a failed list fetch the next one waits this long, so an offline host gets no request storm. */
export const LIST_RETRY_MS = 10_000;

/** wasm-cache.json, fetched once per page load. A failed fetch answers with the last good list. */
export class ListSource {
  private current: Promise<ListAnswer> | undefined;
  private failedAt: number | undefined;
  private off = false;

  private readonly deps: ListDeps;

  constructor(deps: ListDeps) {
    this.deps = deps;
  }

  get(): Promise<ListAnswer> {
    if (this.failedAt !== undefined && this.deps.now() - this.failedAt >= LIST_RETRY_MS) {
      this.refresh();
    }
    this.current ??= this.fetchList();
    return this.current;
  }

  /** A page load reads the list again (a deploy may have changed it). The kill switch stays. */
  refresh(): void {
    if (!this.off) {
      this.current = undefined;
      this.failedAt = undefined;
    }
  }

  private async fetchList(): Promise<ListAnswer> {
    try {
      const response = await this.deps.fetch(new URL("wasm-cache.json", this.deps.scope).href, { cache: "no-cache" });
      if (!response.ok) {
        throw new ManifestError(`HTTP ${String(response.status)}`);
      }
      const list = parseCacheList(await response.json());
      if (list.kind === "off") {
        this.off = true;
        return list;
      }
      void this.deps.keep(list.files); // not awaited: the write itself waits for this list
      return { kind: "files", list: list.files, files: indexFiles(list.files, this.deps.scope) };
    } catch (error) {
      return this.fallBack(error);
    }
  }

  private async fallBack(error: unknown): Promise<ListAnswer> {
    this.failedAt = this.deps.now();
    const list = await this.deps.lastGood();
    this.deps.log(`SW LIST_FAILED ${String(error)}: using the last good list (${String(list.length)} files)`);
    return { kind: "files", list, files: indexFiles(list, this.deps.scope) };
  }
}
