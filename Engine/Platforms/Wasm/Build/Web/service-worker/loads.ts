// The worker's FileLoads, one per versioned URL: who joins which load, and which loads a page's stop aborts.
import { FileLoad, joinable, type LoadDeps, type LoadFile, type LoadState } from "./file-load.ts";

export class Loads {
  private readonly byKey = new Map<string, FileLoad>();

  private readonly deps: LoadDeps;

  constructor(deps: LoadDeps) {
    this.deps = deps;
  }

  /** The load a read or prefetch of this file should use, if one is running or has an outcome to reuse. */
  find(key: string): FileLoad | undefined {
    const load = this.byKey.get(key);
    return load && joinable(load) ? load : undefined;
  }

  /** Joins the file's load or starts one. A new load waits for an aborted one to settle, so their writes never interleave. */
  start(file: LoadFile, page: string): FileLoad {
    const existing = this.find(file.key);
    if (existing) {
      existing.want(page);
      return existing;
    }
    const prior = this.byKey.get(file.key)?.settled ?? Promise.resolve();
    const load = new FileLoad(file, this.deps, prior);
    load.want(page);
    this.byKey.set(file.key, load);
    void load.settled.then(() => {
      if (load.state === "unstored" && this.byKey.get(file.key) === load) {
        this.byKey.delete(file.key); // its bytes live only as long as the reads that hold it
      }
    });
    return load;
  }

  /** Drops loads the network broke, so the next page load tries them again. Returns their URLs. */
  retryBroken(): string[] {
    const broken = [...this.byKey.values()].filter((load) => load.state === "failed" && load.broken);
    for (const load of broken) {
      this.byKey.delete(load.key);
    }
    return broken.map((load) => load.url);
  }

  /** Aborts every load that only stopped pages wanted. Returns their URLs. */
  abandon(stopped: (page: string) => boolean): string[] {
    return [...this.byKey.values()].filter((load) => load.abandon(stopped)).map((load) => load.url);
  }

  forget(keys: ReadonlySet<string>): void {
    for (const key of keys) {
      this.byKey.delete(key);
    }
  }

  /** Every load that is not over yet; tier and late prefetches wait for the code ones. */
  running(): FileLoad[] {
    return [...this.byKey.values()].filter((load) => load.state === "checking" || load.state === "downloading");
  }

  states(): Record<string, LoadState> {
    return Object.fromEntries([...this.byKey.values()].map((load) => [load.url, load.state]));
  }
}
