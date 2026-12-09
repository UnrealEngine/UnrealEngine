// One small fake of what the worker touches: Cache Storage, the host behind fetch, and the worker's Io.
import {
  pieceCount,
  pieceRange,
  type CacheEntry,
} from "../../../Web/shared/manifest.ts";
import type { WorkerToPage } from "../../../Web/shared/messages.ts";
import type { Io, PageClient } from "../../../Web/service-worker/io.ts";
import type { CacheLike } from "../../../Web/service-worker/store.ts";

export type Bytes = Uint8Array<ArrayBuffer>;

export const SCOPE = "https://game.test/play/";

export async function sha256(bytes: Bytes): Promise<string> {
  const digest = new Uint8Array(await crypto.subtle.digest("SHA-256", bytes));
  return [...digest].map((b) => b.toString(16).padStart(2, "0")).join("");
}

/** Bytes whose value depends on position, so a wrong offset shows. */
export function bytesOf(size: number, seed = 0): Bytes {
  return Uint8Array.from({ length: size }, (_, i) => (i * 7 + seed) % 251);
}

/** The list entry UAT would write for these bytes. */
export async function entryFor(
  url: string,
  bytes: Bytes,
  extra: Partial<CacheEntry> = {},
): Promise<CacheEntry> {
  const pieces: string[] = [];
  for (let i = 0; i < pieceCount(bytes.byteLength); i++) {
    const { start, end } = pieceRange(bytes.byteLength, i);
    pieces.push(await sha256(bytes.subarray(start, end)));
  }
  return {
    url,
    size: bytes.byteLength,
    sha256: await sha256(bytes),
    pieces,
    ...extra,
  };
}

export class FakeCache implements CacheLike {
  readonly bytes = new Map<string, Bytes>();
  failPuts = false;

  match(key: string): Promise<Response | undefined> {
    const stored = this.bytes.get(key);
    return Promise.resolve(stored ? new Response(stored.slice()) : undefined);
  }

  async put(key: string, response: Response): Promise<void> {
    if (this.failPuts) {
      throw new DOMException("no room", "QuotaExceededError");
    }
    this.bytes.set(key, new Uint8Array(await response.arrayBuffer()));
  }

  delete(key: string): Promise<boolean> {
    return Promise.resolve(this.bytes.delete(key));
  }

  keys(): Promise<{ url: string }[]> {
    return Promise.resolve([...this.bytes.keys()].map((url) => ({ url })));
  }
}

export interface Sent {
  readonly url: string;
  readonly range: string | null;
  readonly cache: RequestCache | undefined;
}

/** The host: serves its files by path (the ?v= query is ignored, as a static host does), with Range support. */
export class FakeHost {
  readonly files = new Map<string, Bytes>();
  readonly sent: Sent[] = [];
  /** Answers a request instead of the files, when it returns a Response. */
  respond: (url: string) => Response | Promise<Response> | undefined = () =>
    undefined;
  /** The browser's HTTP cache holds nothing: only-if-cached requests miss. */
  httpCacheEmpty = false;

  fetch = async (
    input: Request | string,
    init?: RequestInit,
  ): Promise<Response> => {
    const request = new Request(input, init);
    const range = request.headers.get("Range");
    this.sent.push({ url: request.url, range, cache: init?.cache });
    if (this.httpCacheEmpty && init?.cache === "only-if-cached") {
      return new Response("", { status: 504 });
    }
    const path = request.url.split("?")[0] ?? "";
    const special = await this.respond(path);
    if (special) {
      return special;
    }
    const body = this.files.get(path);
    if (!body) {
      return new Response("not found", { status: 404 });
    }
    return range
      ? rangeAnswer(body, range)
      : new Response(body.slice(), { headers: lengthHeader(body.byteLength) });
  };
}

const lengthHeader = (n: number): Record<string, string> => ({
  "Content-Length": String(n),
});

function rangeAnswer(body: Bytes, range: string): Response {
  const [first = "0", last = ""] = range.replace("bytes=", "").split("-");
  const start = Number(first);
  const end = last === "" ? body.byteLength : Number(last) + 1;
  const headers = {
    ...lengthHeader(end - start),
    "Content-Range": `bytes ${first}-${String(end - 1)}/${String(body.byteLength)}`,
  };
  return new Response(body.slice(start, end), { status: 206, headers });
}

export interface FakeWorld {
  readonly io: Io;
  readonly cache: FakeCache;
  readonly host: FakeHost;
  readonly posted: [string, WorkerToPage][];
  readonly pages: PageClient[];
  readonly events: string[];
  cacheExists: boolean;
  quota: { usage: number; quota: number } | undefined;
}

/** A worker's world: one page in scope, an empty cache, and a host with no files yet. */
export function fakeWorld(): FakeWorld {
  const cache = new FakeCache();
  const host = new FakeHost();
  const world: FakeWorld = {
    cache,
    host,
    posted: [],
    pages: [{ id: "page-1", url: `${SCOPE}index.html` }],
    events: [],
    cacheExists: false,
    quota: undefined,
    io: {
      scope: SCOPE,
      cacheName: "ue-data:/play/",
      fetch: host.fetch,
      openCache: (create) => {
        world.cacheExists ||= create;
        return Promise.resolve(world.cacheExists ? cache : undefined);
      },
      deleteCache: () => {
        world.events.push("delete cache");
        world.cacheExists = false;
        cache.bytes.clear();
        return Promise.resolve();
      },
      unregister: () => {
        world.events.push("unregister");
        return Promise.resolve();
      },
      windows: () => Promise.resolve(world.pages),
      isWorkerClient: (id) => Promise.resolve(id.startsWith("worker")),
      postTo: (id, message) => {
        world.posted.push([id, message]);
      },
      claim: () => {
        world.events.push("claim");
        return Promise.resolve();
      },
      estimate: () => Promise.resolve(world.quota),
      digest: sha256,
      now: () => Date.now(),
      later: () => undefined,
    },
  };
  return world;
}

/** Messages of one type the pages got. */
export function postedOf<T extends WorkerToPage["type"]>(
  world: FakeWorld,
  type: T,
): Extract<WorkerToPage, { type: T }>[] {
  return world.posted
    .map(([, message]) => message)
    .filter((m): m is Extract<WorkerToPage, { type: T }> => m.type === type);
}

export const logLines = (world: FakeWorld): string[] =>
  postedOf(world, "log").map((m) => m.text);
