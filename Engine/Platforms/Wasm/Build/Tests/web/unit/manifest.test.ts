import { test } from "node:test";
import assert from "node:assert/strict";
import { ManifestError, parseCacheList, pieceCount, pieceRange, PIECE_BYTES } from "../../../Web/shared/manifest.ts";

const HASH = "a".repeat(64);

test("the kill switch turns the cache off", () => {
  assert.deepEqual(parseCacheList({ sw: "off" }), { kind: "off" });
});

test("a valid entry parses", () => {
  const list = parseCacheList([{ url: "Game/Content/Paks/a.ucas", size: 10, sha256: HASH, pieces: [HASH] }]);
  assert.equal(list.kind, "files");
});

test("piece count must match the size", () => {
  const entry = { url: "a", size: PIECE_BYTES + 1, sha256: HASH, pieces: [HASH] };
  assert.throws(() => parseCacheList([entry]), ManifestError);
});

test("bad entries name their index", () => {
  assert.throws(() => parseCacheList([{ url: "", size: 1, sha256: HASH, pieces: [HASH] }]), /entry 0: url missing/);
  assert.throws(() => parseCacheList([{ url: "a", size: 1, sha256: "x", pieces: [HASH] }]), /sha256/);
});

test("pieces cover the file exactly", () => {
  const size = PIECE_BYTES * 2 + 5;
  assert.equal(pieceCount(size), 3);
  assert.deepEqual(pieceRange(size, 2), { start: PIECE_BYTES * 2, end: size });
  assert.equal(pieceCount(0), 1);
});
