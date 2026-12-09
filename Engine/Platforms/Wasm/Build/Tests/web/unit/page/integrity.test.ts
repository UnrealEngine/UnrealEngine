import { test } from "node:test";
import assert from "node:assert/strict";
import { createHash } from "node:crypto";
import { differs, gameBinary, hex, mismatchText, ownMismatch } from "../../../../Web/page/module-loader.ts";
import type { CacheEntry } from "../../../../Web/shared/manifest.ts";

const sha256 = async (b: ArrayBuffer) => {
  const d = createHash("sha256").update(new Uint8Array(b)).digest();
  return d.buffer.slice(d.byteOffset, d.byteOffset + d.byteLength) as ArrayBuffer;
};
const bytes = new TextEncoder().encode("createUEModule").buffer as ArrayBuffer;
const hash = createHash("sha256").update("createUEModule").digest("hex");
const entry = (change: Partial<CacheEntry> = {}): CacheEntry => ({
  url: "Lyra/Binaries/Wasm/LyraGame.js",
  size: 14,
  sha256: hash,
  pieces: [hash],
  ...change,
});

test("matching bytes do not differ; others say what they are", async () => {
  assert.equal(await differs(bytes, entry(), sha256), null);
  assert.deepEqual(await differs(bytes, entry({ size: 15 }), sha256), { size: 14, sha256: hash });
});

test("hex is lower-case and two digits a byte", () => {
  assert.equal(hex(new Uint8Array([0, 255, 16]).buffer), "00ff10");
});

test("a worker's mismatch is this page's only for a file it lists at that version", () => {
  const resolve = (u: string) => new URL(u, "https://e.com/g/").href;
  const files = [entry()];
  const m = {
    kind: "code" as const,
    url: "https://e.com/g/Lyra/Binaries/Wasm/LyraGame.js",
    expected: { size: 14, sha256: hash },
    got: { size: 1, sha256: "x" },
  };
  assert.equal(ownMismatch(m, files, resolve), true);
  assert.equal(ownMismatch({ ...m, expected: { size: 14, sha256: "b".repeat(64) } }, files, resolve), false);
  assert.equal(ownMismatch({ ...m, url: "https://e.com/other.js" }, files, resolve), false);
  assert.match(
    mismatchText(m, "/g/Lyra/LyraGame.js"),
    /^\/g\/Lyra\/LyraGame\.js is 1 bytes, sha256 x; wasm-cache\.json lists 14 bytes/,
  );
});

test("the game's glue and module are found by name, with or without a configuration suffix", () => {
  const files = [
    entry({ url: "Lyra/Binaries/Wasm/LyraGame-Wasm-Shipping.js" }),
    entry({ url: "Lyra/Binaries/Wasm/LyraGame-Wasm-Shipping.wasm" }),
    entry({ url: "Lyra/Binaries/Wasm/Other.js" }),
  ];
  assert.equal(gameBinary(files, "Lyra", "LyraGame", "js")?.url, "Lyra/Binaries/Wasm/LyraGame-Wasm-Shipping.js");
  assert.equal(gameBinary(files, "Lyra", "LyraGame", "wasm")?.url, "Lyra/Binaries/Wasm/LyraGame-Wasm-Shipping.wasm");
  assert.equal(gameBinary(files, "Lyra", "Nope", "js"), null);
});
