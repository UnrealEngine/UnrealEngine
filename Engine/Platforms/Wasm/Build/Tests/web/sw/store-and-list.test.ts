import { test } from "node:test";
import assert from "node:assert/strict";
import type { CacheEntry } from "../../../Web/shared/manifest.ts";
import {
  fileKind,
  fileUrlOf,
  LIST_RETRY_MS,
  ListSource,
  type FileKind,
} from "../../../Web/service-worker/manifest.ts";
import {
  cacheName,
  fits,
  indexKey,
  pieceKey,
  pruneVictims,
  Store,
} from "../../../Web/service-worker/store.ts";
import { FakeCache, SCOPE } from "./fakes.ts";

const H = "0".repeat(64);
const entry = (extra: Partial<CacheEntry> = {}): CacheEntry => ({
  url: "x",
  size: 1,
  sha256: H,
  pieces: [H],
  ...extra,
});

const KINDS: [string, Partial<CacheEntry>, FileKind][] = [
  ["Game/Binaries/Wasm/Game.wasm", {}, "module"],
  ["Game/Binaries/Wasm/Game.js", {}, "script"],
  ["Game/Content/Paks/pakchunk3-Wasm.ucas", {}, "boot"],
  ["Game/Content/Paks/pakchunk3-Wasm.ucas", { late: true }, "late"],
  [
    "Game/Content/TierPaks/forward/Cold/Paks/c.ucas",
    { tier: "forward", late: true },
    "late",
  ],
  [
    "Game/Content/TierPaks/forward/Paks/t.ucas",
    { tier: "forward" },
    "tier-container",
  ],
  [
    "Game/Content/Shaders/GlobalShaderCache-desktop.bin",
    { tier: "desktop" },
    "tier-file",
  ],
  ["Game/Config/DefaultEngine.ini", {}, "on-demand"],
];

for (const [url, extra, kind] of KINDS) {
  test(`file kind of ${url} ${JSON.stringify(extra)} is ${kind}`, () => {
    assert.equal(fileKind(`${SCOPE}${url}`, entry(extra)), kind);
  });
}

test("request URLs lose their query and repeated slashes", () => {
  assert.equal(
    fileUrlOf(`${SCOPE}Game//Content/a.pak?x=1#f`),
    `${SCOPE}Game/Content/a.pak`,
  );
});

test("one cache per scope", () => {
  assert.equal(cacheName("/play/"), "ue-data:/play/");
});

const QUOTAS: [
  string,
  { usage?: number; quota?: number } | undefined,
  number,
  boolean,
][] = [
  ["no estimate", undefined, 10, true],
  ["room left", { usage: 10, quota: 100 }, 80, true],
  ["over the share of the quota", { usage: 10, quota: 100 }, 90, false],
];

for (const [name, estimate, bytes, expected] of QUOTAS) {
  test(`fits: ${name}`, () => {
    assert.equal(fits(estimate, bytes), expected);
  });
}

test("prune deletes unlisted files' pieces and index, never the worker's own entries", () => {
  const keep = new Set([`${SCOPE}a?v=1`]);
  const cached = [
    pieceKey(`${SCOPE}a?v=1`, 0),
    indexKey(`${SCOPE}a?v=2`),
    pieceKey(`${SCOPE}b?v=1`, 3),
    `${SCOPE}__ue/list`,
  ];
  assert.deepEqual(pruneVictims(cached, keep, `${SCOPE}__ue/`), [
    indexKey(`${SCOPE}a?v=2`),
    pieceKey(`${SCOPE}b?v=1`, 3),
  ]);
});

test("a store that may not write never opens the cache to create it", async () => {
  const opened: boolean[] = [];
  const store = new Store(
    (create) => {
      opened.push(create);
      return Promise.resolve(create ? new FakeCache() : undefined);
    },
    () => Promise.resolve(false),
  );
  await store.putJson(`${SCOPE}__ue/list`, []);
  assert.equal(await store.isStored("k"), false);
  assert.deepEqual(opened, [false]);
});

interface ListRig {
  readonly source: ListSource;
  readonly fetches: string[];
  readonly lines: string[];
  readonly clock: { now: number };
}

function listRig(
  answer: () => Response | Promise<Response>,
  lastGood: CacheEntry[] = [],
): ListRig {
  const fetches: string[] = [];
  const lines: string[] = [];
  const clock = { now: 0 };
  const source = new ListSource({
    scope: SCOPE,
    fetch: (url) => {
      fetches.push(url);
      return Promise.resolve(answer());
    },
    lastGood: () => Promise.resolve(lastGood),
    keep: () => Promise.resolve(),
    log: (text) => lines.push(text),
    now: () => clock.now,
  });
  return { source, fetches, lines, clock };
}

test("the list is indexed by absolute URL", async () => {
  const { source } = listRig(() =>
    Response.json([entry({ url: "Game/a.pak" })]),
  );
  const answer = await source.get();
  assert.ok(answer.kind === "files" && answer.files.has(`${SCOPE}Game/a.pak`));
});

test("the kill switch stays on across page loads", async () => {
  const r = listRig(() => Response.json({ sw: "off" }));
  assert.equal((await r.source.get()).kind, "off");
  r.source.refresh();
  assert.equal((await r.source.get()).kind, "off");
  assert.equal(r.fetches.length, 1);
});

test("a failed list fetch answers with the last good list, then backs off", async () => {
  const r = listRig(
    () => new Response("", { status: 503 }),
    [entry({ url: "Game/a.pak" })],
  );
  const answer = await r.source.get();
  assert.ok(answer.kind === "files" && answer.files.size === 1);
  assert.ok(r.lines[0]?.startsWith("SW LIST_FAILED"));
  await r.source.get();
  assert.equal(r.fetches.length, 1);
  r.clock.now = LIST_RETRY_MS;
  await r.source.get();
  assert.equal(r.fetches.length, 2);
});

test("a list with a bad entry counts as a failed fetch", async () => {
  const r = listRig(() => Response.json([{ url: "a", size: -1 }]));
  const answer = await r.source.get();
  assert.ok(answer.kind === "files" && answer.files.size === 0);
  assert.match(r.lines[0] ?? "", /entry 0/);
});
