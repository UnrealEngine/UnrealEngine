// Cache Storage layout: one cache per worker scope, each file kept as checked 8 MiB pieces plus an index entry written last.
import { pieceCount, type CacheEntry } from "../shared/manifest.ts";
import type { Bytes } from "./pieces.ts";

/** One cache per scope, so two games on one origin never prune each other's files. The page deletes it by this name too. */
export const cacheName = (scopePath: string): string => `ue-data:${scopePath}`;

/** The part of Cache the worker uses; a real Cache fits it. */
export interface CacheLike {
  match(key: string): Promise<Response | undefined>;
  put(key: string, response: Response): Promise<void>;
  delete(key: string): Promise<boolean>;
  keys(): Promise<readonly { readonly url: string }[]>;
}

/** Opens the scope's cache. `create: false` never creates it, so a read cannot bring back a cache the kill switch deleted. */
export type OpenCache = (create: boolean) => Promise<CacheLike | undefined>;

export const pieceKey = (fileKey: string, index: number): string => `${fileKey}&piece=${String(index)}`;
export const indexKey = (fileKey: string): string => `${fileKey}&index`;
export const fileKeyOf = (cachedUrl: string): string => cachedUrl.replace(/&(?:piece=\d+|index)$/, "");

/** The worker's own entries (the last good list, page bindings) live below `<scope>__ue/`, apart from game files. */
export const internalKey = (scope: string, name: string): string => `${scope}__ue/${name}`;

/** A load holds its file in memory until stored; above this the worker reads the file from the network instead. */
export const MAX_STORED_FILE_BYTES = 1024 * 1024 * 1024;

/** Share of the quota the worker fills before it stops storing: the browser evicts origins that reach it. */
export const QUOTA_SHARE = 0.95;

export interface StorageEstimateLike {
  readonly usage?: number;
  readonly quota?: number;
}

/** Whether `bytes` more fit the origin's quota. No estimate: assume they do. */
export function fits(estimate: StorageEstimateLike | undefined, bytes: number): boolean {
  if (estimate?.quota === undefined || estimate.usage === undefined) {
    return true;
  }
  return estimate.usage + bytes <= estimate.quota * QUOTA_SHARE;
}

/** Cached URLs to delete: game files whose key no kept list names. The worker's own entries stay. */
export function pruneVictims(
  cachedUrls: readonly string[],
  keep: ReadonlySet<string>,
  internalPrefix: string,
): string[] {
  return cachedUrls.filter((url) => !url.startsWith(internalPrefix) && !keep.has(fileKeyOf(url)));
}

export class StoreReadError extends Error {}

/**
 * Reads and writes the scope's cache. Each write first asks `mayWrite`, which waits for the list: a worker that reads the
 * kill switch, or a restarted one before its list is in, never recreates a deleted cache.
 */
export class Store {
  private readonly open: OpenCache;
  private readonly mayWrite: () => Promise<boolean>;

  constructor(open: OpenCache, mayWrite: () => Promise<boolean>) {
    this.open = open;
    this.mayWrite = mayWrite;
  }

  async isStored(fileKey: string): Promise<boolean> {
    return (await this.match(indexKey(fileKey))) !== undefined;
  }

  /** How many leading pieces an earlier, cut-off load stored; a resume starts after them. */
  async keptPieces(fileKey: string, entry: CacheEntry): Promise<number> {
    let kept = 0;
    while (kept < pieceCount(entry.size) && (await this.match(pieceKey(fileKey, kept))) !== undefined) {
      kept += 1;
    }
    return kept;
  }

  async readPiece(fileKey: string, index: number): Promise<Bytes> {
    const response = await this.match(pieceKey(fileKey, index));
    if (!response) {
      throw new StoreReadError(`piece ${String(index)} of ${fileKey} is gone`);
    }
    return new Uint8Array(await response.arrayBuffer());
  }

  putPiece(fileKey: string, index: number, bytes: Bytes): Promise<void> {
    return this.put(pieceKey(fileKey, index), new Response(bytes));
  }

  /** Written after every piece: a file counts as stored only once its index entry is in. */
  putIndex(fileKey: string, entry: CacheEntry): Promise<void> {
    return this.put(indexKey(fileKey), Response.json({ size: entry.size, pieces: entry.pieces.length }));
  }

  async deleteFile(fileKey: string, entry: CacheEntry): Promise<void> {
    const cache = await this.open(false);
    await cache?.delete(indexKey(fileKey));
    for (let index = 0; index < pieceCount(entry.size); index++) {
      await cache?.delete(pieceKey(fileKey, index));
    }
  }

  async readJson(key: string): Promise<unknown> {
    const response = await this.match(key);
    return response ? ((await response.json()) as unknown) : undefined;
  }

  putJson(key: string, value: unknown): Promise<void> {
    return this.put(key, Response.json(value));
  }

  async keys(): Promise<string[]> {
    const cache = await this.open(false);
    return cache ? (await cache.keys()).map((request) => request.url) : [];
  }

  async delete(key: string): Promise<void> {
    await (await this.open(false))?.delete(key);
  }

  private async match(key: string): Promise<Response | undefined> {
    return (await this.open(false))?.match(key);
  }

  private async put(key: string, response: Response): Promise<void> {
    if (!(await this.mayWrite())) {
      return;
    }
    const cache = await this.open(true);
    await cache?.put(key, response);
  }
}
