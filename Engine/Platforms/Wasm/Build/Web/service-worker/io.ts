// Everything the worker does to the outside world. main.ts builds the real one from the worker's globals; tests fake it.
import type { WorkerToPage } from "../shared/messages.ts";
import type { OpenCache, StorageEstimateLike } from "./store.ts";
import type { Bytes } from "./pieces.ts";

export interface PageClient {
  readonly id: string;
  readonly url: string;
}

export interface Io {
  /** The registration scope, ending in "/". */
  readonly scope: string;
  readonly cacheName: string;
  readonly fetch: (input: Request | string, init?: RequestInit) => Promise<Response>;
  readonly openCache: OpenCache;
  readonly deleteCache: () => Promise<void>;
  readonly unregister: () => Promise<void>;
  /** Every window of the origin, controlled or not. */
  readonly windows: () => Promise<readonly PageClient[]>;
  readonly isWorkerClient: (id: string) => Promise<boolean>;
  readonly postTo: (clientId: string, message: WorkerToPage) => void;
  readonly claim: () => Promise<void>;
  readonly estimate: () => Promise<StorageEstimateLike | undefined>;
  /** SHA-256 as lowercase hex. */
  readonly digest: (bytes: Bytes) => Promise<string>;
  /** Wall-clock milliseconds: bindings are compared across worker restarts. */
  readonly now: () => number;
  readonly later: (run: () => void, ms: number) => void;
}
