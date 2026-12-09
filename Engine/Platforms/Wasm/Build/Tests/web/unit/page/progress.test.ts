import { test } from "node:test";
import assert from "node:assert/strict";
import {
  levelProgress,
  progressBegin,
  progressStep,
  type ProgressEvent,
} from "../../../../Web/page/cover.ts";

const run = (events: ProgressEvent[]) => events.reduce(progressStep, progressBegin("Starting..."));

test("the bar only moves forward", () => {
  assert.equal(
    run([
      { type: "stage", text: "a", fraction: 0.5 },
      { type: "stage", text: "b", fraction: 0.2 },
    ]).bar,
    0.5,
  );
});

test("a stage before any byte count does not jump the bar, and counts hold the line", () => {
  const p = run([
    { type: "download", text: "Downloading 1 of 10 MB", fraction: 0.1, done: false },
    { type: "stage", text: "Starting the engine...", fraction: 0.76 },
  ]);
  assert.deepEqual([p.text, p.bar], ["Downloading 1 of 10 MB", 0.1]);
});

test("once the download is in, the held line shows and the bar stays with the counts", () => {
  const p = run([
    { type: "download", text: "Downloading 1 of 10 MB", fraction: 0.1, done: false },
    { type: "stage", text: "Starting the engine...", fraction: 0.76 },
    { type: "download-over" },
    { type: "download", text: "Downloading 5 of 10 MB", fraction: 0.4, done: false },
  ]);
  assert.deepEqual([p.text, p.bar], ["Starting the engine...", 0.4]);
});

test("ready fills the bar and freezes the line", () => {
  const p = run([
    { type: "ready", text: "Ready" },
    { type: "stage", text: "late", fraction: 0.1 },
  ]);
  assert.deepEqual([p.text, p.bar], ["Ready", 1]);
});

test("the level eases in seconds until the engine reports a fraction; 0 keeps the seconds", () => {
  assert.match(levelProgress(3, 0.8, 4, null).text, /3 s$/);
  assert.match(levelProgress(3, 0.8, 4, 0).text, /3 s$/);
  assert.match(levelProgress(3, 0.8, 4, 0.5).text, /50 %$/);
  assert.ok(levelProgress(1000, 0.8, 4, null).fraction <= 0.99);
});
