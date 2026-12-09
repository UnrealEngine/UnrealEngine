import { test } from "node:test";
import assert from "node:assert/strict";
import { DownloadCount, isStartFile } from "../../../../Web/page/game-files.ts";
import type { CacheEntry } from "../../../../Web/shared/manifest.ts";

const file = (url: string, size: number, change: Partial<CacheEntry> = {}): CacheEntry => ({
  url,
  size,
  sha256: "",
  pieces: [],
  ...change,
});
const FILES = [
  file("G/Binaries/Wasm/G.wasm", 1000, { br: 400 }),
  file("G/Content/Paks/a.pak", 600),
  file("G/Content/Paks/late.pak", 900, { late: true }),
  file("G/Content/TierPaks/deferred.pak", 500, { tier: "deferred" }),
  file("G/Content/TierPaks/desktop.pak", 700, { tier: "desktop" }),
];

test("the start-up count is the binaries and the untagged paks, in wire bytes", () => {
  const count = new DownloadCount(FILES, (u) => u);
  assert.equal(count.total, 400 + 600);
  assert.equal(isStartFile(FILES[2] as CacheEntry), false);
});

test("the picked tier's container joins the count, the other tier's never does", () => {
  const count = new DownloadCount(FILES, (u) => u);
  count.addTier(FILES, "deferred");
  assert.equal(count.total, 1500);
});

test("progress scales decoded bytes to wire bytes", () => {
  const count = new DownloadCount(FILES, (u) => u);
  assert.equal(count.report("G/Binaries/Wasm/G.wasm", 500), true);
  assert.equal(count.bytes, 200);
  count.report("G/Content/Paks/a.pak", 600);
  assert.equal(count.report("G/Content/Paks/late.pak", 1), false);
  count.report("G/Binaries/Wasm/G.wasm", 1000);
  assert.equal(count.done, true);
});
