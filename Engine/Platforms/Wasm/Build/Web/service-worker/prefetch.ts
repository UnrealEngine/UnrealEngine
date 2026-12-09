// Carries out the prefetch messages: start-up files, the picked tier's files and the late release, in schedule.ts order.
import { MANIFESTS } from "../shared/contract.gen.ts";
import type { CacheEntry, Tier } from "../shared/manifest.ts";
import type { Clients } from "./clients.ts";
import { isTier, type FileMap } from "./manifest.ts";
import {
  LATE_RELEASE_MS,
  lateFiles,
  onRelease,
  onTierPick,
  startupFiles,
  tierStartFiles,
  warmRelease,
  type Step,
} from "./schedule.ts";

export interface PrefetchDeps {
  readonly clients: Clients;
  /** Writes the page's binding and release where a restarted worker reads them back. */
  readonly saveRelease: (page: string) => Promise<void>;
  readonly filesFor: (page: string) => Promise<FileMap | undefined>;
  readonly isStored: (url: string, entry: CacheEntry) => Promise<boolean>;
  /** Loads the file for this page if there is room, and resolves once its load is over. */
  readonly fill: (url: string, entry: CacheEntry, page: string) => Promise<void>;
  /** Loads of the game's code still running: tier files wait for them so they do not share the link. */
  readonly codeLoads: () => readonly Promise<unknown>[];
  readonly log: (text: string) => void;
  readonly later: (run: () => void, ms: number) => void;
}

const nameOf = (url: string): string => url.slice(url.lastIndexOf("/") + 1);

export class Prefetcher {
  private readonly deps: PrefetchDeps;

  constructor(deps: PrefetchDeps) {
    this.deps = deps;
  }

  /** The page's `prefetch`: the script, then the boot containers; a warm visit releases its late files at once. */
  async startup(page: string): Promise<void> {
    const files = await this.filesOf(page);
    if (!files) {
      return;
    }
    const warm = await this.isWarm(files, undefined);
    const released = warm ? this.release(page, "warm", undefined) : Promise.resolve();
    const { code, data } = startupFiles(files);
    await this.loadGroups(page, files, [code, data]);
    this.deps.later(() => void this.release(page, "timer", undefined), LATE_RELEASE_MS);
    await released;
  }

  /** The page's `prefetch-tier`. An unknown tier loads nothing. */
  async tier(page: string, tier: unknown): Promise<void> {
    const files = await this.filesOf(page);
    if (!files || !isTier(tier, MANIFESTS.tiers)) {
      return;
    }
    const before = this.deps.clients.release(page);
    const step = onTierPick(before, tier, files);
    this.deps.clients.setRelease(page, step.release);
    await this.deps.saveRelease(page);
    const code = this.deps.codeLoads();
    if (code.length > 0) {
      this.deps.log(`SW TIER ${tier} waits for ${String(code.length)} code loads`);
      await Promise.allSettled(code);
    }
    const start = tierStartFiles(files, tier);
    this.deps.log(`SW TIER ${tier}: ${String(start.length)} start files (${start.map(nameOf).join(", ")})`);
    const warm = !before.released && (await this.isWarm(files, start));
    const released = warm ? this.release(page, "warm", undefined) : Promise.resolve();
    await this.loadGroups(page, files, step.load);
    await released;
  }

  /** The page's `prefetch-late` (the game is ready), the worker's timer, or a warm start. */
  async release(page: string, why: "ready" | "timer" | "warm", tier: Tier | undefined): Promise<void> {
    const files = await this.filesOf(page);
    if (!files) {
      return;
    }
    const step: Step = onRelease(this.deps.clients.release(page), why, tier, files);
    if (step.load.length === 0) {
      return;
    }
    this.deps.clients.setRelease(page, step.release);
    await this.deps.saveRelease(page);
    const late = step.load.flat();
    this.deps.log(`SW LATE ${why}: ${String(late.length)} files (${late.map(nameOf).join(", ")})`);
    await this.loadGroups(page, files, step.load);
  }

  /** `tierStart`: the picked tier's start files, or undefined before the pick. */
  private async isWarm(files: FileMap, tierStart: readonly string[] | undefined): Promise<boolean> {
    const { code, data } = startupFiles(files);
    return warmRelease({
      bootStored: await this.allStored(files, [...code, ...data]),
      lateMissing: !(await this.allStored(files, lateFiles(files, undefined).flat())),
      tiered: [...files.values()].some((entry) => entry.tier !== undefined),
      tierStartStored: tierStart === undefined ? undefined : await this.allStored(files, tierStart),
    });
  }

  /** A stopped page's prefetch messages load nothing. */
  private async filesOf(page: string): Promise<FileMap | undefined> {
    return this.deps.clients.isStopped(page) ? undefined : this.deps.filesFor(page);
  }

  private async allStored(files: FileMap, urls: readonly string[]): Promise<boolean> {
    for (const url of urls) {
      const entry = files.get(url);
      if (entry && !(await this.deps.isStored(url, entry))) {
        return false;
      }
    }
    return true;
  }

  private async loadGroups(page: string, files: FileMap, groups: Step["load"]): Promise<void> {
    for (const group of groups) {
      await Promise.all(
        group.map((url) => {
          const entry = files.get(url);
          return entry ? this.deps.fill(url, entry, page) : Promise.resolve();
        }),
      );
    }
  }
}
