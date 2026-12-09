import { test } from "node:test";
import assert from "node:assert/strict";
import { PIECE_BYTES, type CacheEntry } from "../../../Web/shared/manifest.ts";
import {
  FileLoad,
  nextState,
  type LoadDeps,
  type LoadEvent,
  type LoadState,
} from "../../../Web/service-worker/file-load.ts";
import { PieceCutter } from "../../../Web/service-worker/pieces.ts";
import {
  indexKey,
  pieceKey,
  Store,
} from "../../../Web/service-worker/store.ts";
import {
  bytesOf,
  entryFor,
  FakeCache,
  FakeHost,
  SCOPE,
  sha256,
  type Bytes,
} from "./fakes.ts";

const MOVES: [LoadState, LoadEvent, LoadState | undefined][] = [
  ["checking", "found-stored", "stored"],
  ["checking", "body-arrives", "downloading"],
  ["checking", "aborted", "aborted"],
  ["downloading", "refetch", "downloading"],
  ["downloading", "all-stored", "stored"],
  ["downloading", "not-stored", "unstored"],
  ["downloading", "differs", "mismatched"],
  ["downloading", "failed", "failed"],
  ["stored", "unreadable", "failed"],
  ["stored", "aborted", undefined],
  ["aborted", "body-arrives", undefined],
  ["mismatched", "all-stored", undefined],
];

for (const [from, event, to] of MOVES) {
  test(`FileLoad moves ${from} on ${event} to ${String(to)}`, () => {
    assert.equal(nextState(from, event), to);
  });
}

test("the cutter splits a body into pieces whatever the chunk sizes", () => {
  const size = PIECE_BYTES * 2 + 3;
  const body = bytesOf(size);
  const cutter = new PieceCutter(size, 0);
  const pieces = [
    ...cutter.push(body.subarray(0, 5)),
    ...cutter.push(body.subarray(5)),
  ];
  assert.deepEqual(
    pieces.map((p) => [p.index, p.bytes.byteLength]),
    [
      [0, PIECE_BYTES],
      [1, PIECE_BYTES],
      [2, 3],
    ],
  );
  assert.deepEqual(cutter.end().unchecked, []);
});

test("the cutter keeps a short end and bytes past the size apart", () => {
  const short = new PieceCutter(10, 0);
  short.push(bytesOf(4));
  assert.equal(short.end().unchecked.length, 1);
  const long = new PieceCutter(10, 0);
  assert.equal(long.push(bytesOf(22)).length, 1);
  assert.equal(long.end().unchecked[0]?.byteLength, 12);
});

test("an empty file is one empty piece", () => {
  const end = new PieceCutter(0, 0).end();
  assert.equal(end.last?.bytes.byteLength, 0);
  assert.deepEqual(end.unchecked, []);
});

interface Rig {
  readonly cache: FakeCache;
  readonly host: FakeHost;
  readonly deps: LoadDeps;
  readonly lines: string[];
}

function rig(): Rig {
  const cache = new FakeCache();
  const host = new FakeHost();
  const lines: string[] = [];
  const store = new Store(
    () => Promise.resolve(cache),
    () => Promise.resolve(true),
  );
  const deps: LoadDeps = {
    store,
    fetch: host.fetch,
    digest: sha256,
    now: () => Date.now(),
    progress: () => undefined,
    log: (text) => lines.push(text),
  };
  return { cache, host, deps, lines };
}

const URL_A = `${SCOPE}Game/Content/Paks/pakchunk0-Wasm.ucas`;

async function served(
  r: Rig,
  url: string,
  bytes: Bytes,
  extra: Partial<CacheEntry> = {},
): Promise<CacheEntry> {
  r.host.files.set(url, bytes);
  return entryFor(url, bytes, extra);
}

const loadOf = (
  r: Rig,
  url: string,
  entry: CacheEntry,
  code = false,
): FileLoad =>
  new FileLoad({ url, key: `${url}?v=${entry.sha256}`, entry, code }, r.deps);

test("a load stores every piece, then the index, and reads come back right", async () => {
  const r = rig();
  const body = bytesOf(PIECE_BYTES + 100);
  const entry = await served(r, URL_A, body);
  const load = loadOf(r, URL_A, entry);
  await load.settled;
  assert.equal(load.state, "stored");
  assert.ok(r.cache.bytes.has(indexKey(load.key)));
  assert.ok(r.cache.bytes.has(pieceKey(load.key, 1)));
  assert.deepEqual(
    await load.read(PIECE_BYTES - 2, PIECE_BYTES + 2),
    body.slice(PIECE_BYTES - 2, PIECE_BYTES + 2),
  );
  assert.equal(r.host.sent[0]?.url, load.key);
});

test("a stored file is found, not fetched", async () => {
  const r = rig();
  const entry = await served(r, URL_A, bytesOf(100));
  await loadOf(r, URL_A, entry).settled;
  const again = loadOf(r, URL_A, entry);
  await again.settled;
  assert.equal(again.state, "stored");
  assert.equal(r.host.sent.length, 1);
});

test("a cut-off load resumes after its kept pieces with one range request", async () => {
  const r = rig();
  const body = bytesOf(PIECE_BYTES * 2 + 10);
  const entry = await served(r, URL_A, body);
  const key = `${URL_A}?v=${entry.sha256}`;
  r.cache.bytes.set(pieceKey(key, 0), body.slice(0, PIECE_BYTES));
  const load = loadOf(r, URL_A, entry);
  await load.settled;
  assert.equal(load.state, "stored");
  assert.equal(r.host.sent[0]?.range, `bytes=${String(PIECE_BYTES)}-`);
  assert.deepEqual(await load.read(0, body.byteLength), body);
});

test("a data file that differs is not stored and records what came", async () => {
  const r = rig();
  const entry = await entryFor(URL_A, bytesOf(100));
  r.host.files.set(URL_A, bytesOf(100, 1));
  const load = loadOf(r, URL_A, entry);
  await load.settled;
  assert.equal(load.state, "mismatched");
  assert.deepEqual(load.got, {
    size: 100,
    sha256: await sha256(bytesOf(100, 1)),
  });
  assert.equal(r.cache.bytes.has(indexKey(load.key)), false);
  assert.equal(r.host.sent.length, 1);
});

test("code that differs is fetched once more past the HTTP cache, and a match is stored", async () => {
  const r = rig();
  const url = `${SCOPE}Game/Binaries/Wasm/Game.js`;
  const body = bytesOf(100);
  const entry = await entryFor(url, body);
  let calls = 0;
  r.host.respond = () =>
    ++calls === 1 ? new Response(bytesOf(112)) : new Response(body);
  const load = loadOf(r, url, entry, true);
  await load.settled;
  assert.equal(load.state, "stored");
  assert.deepEqual(
    r.host.sent.map((s) => s.cache),
    ["default", "reload"],
  );
});

test("code that differs twice ends mismatched, and its stream errors", async () => {
  const r = rig();
  const url = `${SCOPE}Game/Binaries/Wasm/Game.js`;
  const entry = await entryFor(url, bytesOf(100));
  r.host.respond = () => new Response(bytesOf(112));
  const load = loadOf(r, url, entry, true);
  const read = new Response(load.stream()).arrayBuffer();
  await load.settled;
  assert.equal(load.state, "mismatched");
  assert.equal(load.got?.size, 112);
  await assert.rejects(read);
});

test("an HTTP error fails the load; a network break marks it broken", async () => {
  const r = rig();
  const entry = await entryFor(URL_A, bytesOf(10));
  const missing = loadOf(r, URL_A, entry);
  await missing.settled;
  assert.deepEqual(
    [missing.state, missing.status, missing.broken],
    ["failed", 404, false],
  );
  r.host.respond = () => Promise.reject(new TypeError("Failed to fetch"));
  const cut = loadOf(r, URL_A, entry);
  await cut.settled;
  assert.deepEqual([cut.state, cut.broken], ["failed", true]);
});

test("a load only stopped pages wanted is aborted and writes no index; a shared one goes on", async () => {
  const r = rig();
  const entry = await served(r, URL_A, bytesOf(PIECE_BYTES * 2));
  const alone = loadOf(r, URL_A, entry);
  alone.want("page-1");
  assert.equal(
    alone.abandon((page) => page === "page-1"),
    true,
  );
  await alone.settled;
  assert.equal(alone.state, "aborted");
  assert.equal(r.cache.bytes.has(indexKey(alone.key)), false);
  const shared = loadOf(r, URL_A, entry);
  shared.want("page-1");
  shared.want("");
  assert.equal(
    shared.abandon((page) => page === "page-1"),
    false,
  );
  await shared.settled;
  assert.equal(shared.state, "stored");
});

test("a failed cache write still serves the load's readers, and the file is not stored", async () => {
  const r = rig();
  r.cache.failPuts = true;
  const body = bytesOf(1000);
  const entry = await served(r, URL_A, body);
  const load = loadOf(r, URL_A, entry);
  const whole = new Response(load.stream()).arrayBuffer();
  await load.settled;
  assert.equal(load.state, "unstored");
  assert.deepEqual(new Uint8Array(await whole), body);
  assert.ok(r.lines.some((line) => line.startsWith("SW CACHE_PUT_FAILED")));
});

test("a read waits for its bytes and is answered as soon as they are checked", async () => {
  const r = rig();
  const body = bytesOf(PIECE_BYTES + 10);
  const entry = await entryFor(URL_A, body);
  let release = (): void => undefined;
  const gate = new Promise<void>((resolve) => {
    release = resolve;
  });
  r.host.respond = () =>
    new Response(
      new ReadableStream<Bytes>({
        async start(controller) {
          controller.enqueue(body.slice(0, PIECE_BYTES));
          await gate;
          controller.enqueue(body.slice(PIECE_BYTES));
          controller.close();
        },
      }),
    );
  const load = loadOf(r, URL_A, entry);
  assert.equal(await load.waitFor(100, 0), "ready");
  assert.equal(load.availableEnd(), PIECE_BYTES);
  assert.equal(await load.waitFor(PIECE_BYTES + 10, 20), "stalled");
  release();
  assert.equal(await load.waitFor(PIECE_BYTES + 10, 0), "ready");
  await load.settled;
});
