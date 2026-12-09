import { test } from "node:test";
import assert from "node:assert/strict";
import {
  judgeAnswer,
  Mismatches,
  mismatchMessage,
  type AnswerFacts,
} from "../../../Web/service-worker/problems.ts";

const whole: AnswerFacts = {
  status: 200,
  fromWorker: false,
  encoded: false,
  contentLength: 100,
  rangeTotal: undefined,
  rangeStart: undefined,
  listedSize: 100,
};

const ANSWERS: [
  string,
  Partial<AnswerFacts>,
  ReturnType<typeof judgeAnswer>,
][] = [
  ["a whole file", {}, { kind: "fine" }],
  [
    "a 404",
    { status: 404 },
    { kind: "report", why: "an error status", got: -1 },
  ],
  [
    "a 404 of a 0-byte file",
    { status: 404, listedSize: 0 },
    { kind: "report", why: "an error status", got: -1 },
  ],
  [
    "a short 200",
    { contentLength: 60 },
    { kind: "report", why: "cut short", got: 60 },
  ],
  [
    "a short 206 by its total",
    { status: 206, rangeTotal: 70 },
    { kind: "report", why: "cut short", got: 70 },
  ],
  [
    "an encoded body says nothing",
    { encoded: true, contentLength: 30 },
    { kind: "fine" },
  ],
  [
    "a 416 inside the size",
    { status: 416, rangeStart: 50, rangeTotal: 40 },
    { kind: "report", why: "cut short", got: 40 },
  ],
  [
    "a 416 with no total",
    { status: 416, rangeStart: 50 },
    { kind: "report", why: "cut short", got: -1 },
  ],
  [
    "a 416 past the end",
    { status: 416, rangeStart: 100 },
    { kind: "log", why: "a read past the listed size" },
  ],
  [
    "an encoded 416",
    { status: 416, rangeStart: 50, encoded: true },
    { kind: "fine" },
  ],
  [
    "the worker's own 416",
    { status: 416, rangeStart: 50, fromWorker: true },
    { kind: "fine" },
  ],
];

for (const [name, facts, verdict] of ANSWERS) {
  test(`answer: ${name}`, () => {
    assert.deepEqual(judgeAnswer({ ...whole, ...facts }), verdict);
  });
}

const entry = {
  url: "Game/Binaries/Wasm/Game.js",
  size: 10,
  sha256: "a".repeat(64),
  pieces: ["a".repeat(64)],
};

test("each page is told of a mismatch once, unless it asks again", () => {
  const mismatches = new Mismatches();
  const id = Mismatches.id("k", entry);
  assert.equal(
    mismatches.add(
      id,
      mismatchMessage(entry, true, { size: 22, sha256: "b".repeat(64) }),
    ),
    true,
  );
  assert.equal(
    mismatches.add(
      id,
      mismatchMessage(entry, true, { size: 22, sha256: "b".repeat(64) }),
    ),
    false,
  );
  assert.equal(mismatches.untold("page-1", false).length, 1);
  assert.equal(mismatches.untold("page-1", false).length, 0);
  assert.equal(mismatches.untold("page-1", true).length, 1);
  assert.equal(mismatches.untold("page-2", false).length, 1);
  assert.equal(mismatches.refuses(id), true);
});

test("mismatch records are kept per listed size", () => {
  assert.notEqual(
    Mismatches.id("k", entry),
    Mismatches.id("k", { ...entry, size: 11 }),
  );
});

test("a data mismatch is reported, not refused", () => {
  const mismatches = new Mismatches();
  mismatches.add(
    "d",
    mismatchMessage({ ...entry, url: "a.pak" }, false, {
      size: 10,
      sha256: "c".repeat(64),
    }),
  );
  assert.equal(mismatches.refuses("d"), false);
  assert.deepEqual(mismatches.get("d")?.expected, {
    size: 10,
    sha256: entry.sha256,
  });
});
