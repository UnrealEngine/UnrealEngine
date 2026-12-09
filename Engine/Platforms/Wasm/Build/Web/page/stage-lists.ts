// The stage's lists UAT writes next to the page: the engine's mounts, the data cache's files and the renderer tiers.
import { STAGE } from "../shared/contract.gen.ts";
import { ManifestError, parseCacheList, type CacheEntry } from "../shared/manifest.ts";
import type { Host } from "./host.ts";
import type { EngineModule } from "./module-loader.ts";
import type { PageRuntime } from "./runtime.ts";
import { FORWARD_ONLY, parseStageTiers, type StageTiers } from "./tier.ts";

/** The host turned the data cache off ({"sw": "off"} in its list). */
export async function killSwitchOn(h: Host): Promise<boolean> {
  const list = await fetchJson(h, STAGE.lists.cache).catch(() => null);
  return typeof list === "object" && list !== null && (list as { sw?: unknown }).sw === "off";
}

async function fetchJson(h: Host, url: string): Promise<unknown> {
  const response = await h.fetch(url, { cache: "no-cache" });
  if (!response.ok) throw new Error(`${url}: HTTP ${String(response.status)}`);
  return response.json();
}

export interface Lists {
  readonly mounts: EngineModule["wasmManifest"];
  readonly files: readonly CacheEntry[];
  readonly killSwitch: boolean;
  readonly tiers: StageTiers;
}

/** The stage's lists. Without the mount list nothing can start; a missing tier list means a forward-only stage. */
export async function readLists(rt: PageRuntime): Promise<Lists | null> {
  const h = rt.host;
  let mounts: EngineModule["wasmManifest"];
  try {
    mounts = (await fetchJson(h, STAGE.lists.mounts)) as EngineModule["wasmManifest"];
  } catch (error) {
    h.log(`HARNESS ABORT no ${STAGE.lists.mounts}: ${String(error)}`);
    rt.stop.fail(`The game files are missing (${STAGE.lists.mounts}): ${String(error)}`);
    return null;
  }
  const [cache, tiers] = await Promise.all([cacheList(rt), tierList(h)]);
  if (!cache) return null;
  return { mounts, files: cache.files, killSwitch: cache.off, tiers };
}

async function cacheList(rt: PageRuntime): Promise<{ files: readonly CacheEntry[]; off: boolean } | null> {
  try {
    const list = parseCacheList(await fetchJson(rt.host, STAGE.lists.cache));
    return list.kind === "off" ? { files: [], off: true } : { files: list.files, off: false };
  } catch (error) {
    // A list that does not parse is a broken upload; one that is missing leaves the game to load uncached.
    if (error instanceof ManifestError) {
      rt.stop.fail(error.message);
      return null;
    }
    rt.host.log(`PAGE ${STAGE.lists.cache} unread: ${String(error)}`);
    return { files: [], off: false };
  }
}

async function tierList(h: Host): Promise<StageTiers> {
  const response = await h.fetch(STAGE.lists.tiers, { cache: "no-cache" }).catch(() => null);
  if (response?.status === 404 || response?.status === 410) return FORWARD_ONLY;
  if (!response?.ok) return parseStageTiers(null);
  return parseStageTiers(await response.json().catch(() => null));
}
