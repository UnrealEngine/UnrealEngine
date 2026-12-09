import { test } from "node:test";
import assert from "node:assert/strict";
import { readConfig } from "../../../../Web/page/config.ts";
import { decideThreads, desktopPool, type ThreadInputs } from "../../../../Web/page/threads.ts";

const settings = (metas: Record<string, string> = {}) =>
  readConfig({ meta: (n) => metas[n] ?? null, search: "", title: "" }).settings;
const input = (change: Partial<ThreadInputs>): ThreadInputs => ({
  cls: "desktop",
  settings: settings(),
  linkThreads: null,
  linkSound: null,
  webkitBefore27: false,
  cpus: 8,
  ...change,
});

const ROWS: [string, Partial<ThreadInputs>, string, boolean, number, string[], boolean][] = [
  ["desktop by default", {}, "threaded", true, 31, [], false],
  ["android by default", { cls: "android" }, "threaded", true, 24, [], false],
  ["iOS by default", { cls: "ios" }, "single", true, 1, ["-nothreading", "-NoWebAudioThread"], false],
  [
    "?threads=1 refused on iOS",
    { cls: "ios", linkThreads: "1" },
    "single",
    true,
    1,
    ["-nothreading", "-NoWebAudioThread"],
    true,
  ],
  ["?threads=1 on desktop", { linkThreads: "1" }, "threaded", true, 31, [], false],
  ["?threads=0 on desktop", { linkThreads: "0" }, "single", true, 1, ["-nothreading", "-NoWebAudioThread"], false],
  ["?sound=0", { linkSound: "0" }, "threaded", false, 31, ["-nosound"], false],
  [
    "iOS set threaded",
    { cls: "ios", settings: settings({ "ue-threads-ios": "threaded" }) },
    "threaded",
    true,
    3,
    [],
    false,
  ],
  ["a pool setting wins", { settings: settings({ "ue-pool-desktop": "40" }) }, "threaded", true, 40, [], false],
  [
    "the iOS audio thread",
    { cls: "ios", settings: settings({ "ue-audio-thread": "1" }) },
    "single",
    true,
    2,
    ["-nothreading", "-WebAudioThread"],
    false,
  ],
  [
    "no audio thread on WebKit 26",
    { cls: "ios", webkitBefore27: true, settings: settings({ "ue-audio-thread": "1" }) },
    "single",
    true,
    1,
    ["-nothreading", "-NoWebAudioThread"],
    false,
  ],
  [
    "WebKit 26 allowed by its setting",
    { cls: "ios", webkitBefore27: true, settings: settings({ "ue-audio-thread": "1", "ue-audio-thread-ios26": "1" }) },
    "single",
    true,
    2,
    ["-nothreading", "-WebAudioThread"],
    false,
  ],
  [
    "the audio setting does nothing on desktop",
    { settings: settings({ "ue-audio-thread": "1" }) },
    "threaded",
    true,
    31,
    [],
    false,
  ],
];
for (const [name, change, threads, sound, pool, args, refused] of ROWS) {
  test(`threads: ${name}`, () => {
    const t = decideThreads(input(change));
    assert.deepEqual([t.threads, t.sound, t.pool, t.args, t.refused], [threads, sound, pool, args, refused]);
  });
}

const POOLS: [string, number, number][] = [
  ["unknown core count", 0, 29],
  ["four cores", 4, 29],
  ["eight cores", 8, 31],
  ["sixteen cores and more", 32, 39],
];
for (const [name, cpus, pool] of POOLS) {
  test(`threads: desktop pool, ${name}`, () => {
    assert.equal(desktopPool(cpus), pool);
    assert.equal(decideThreads(input({ cpus })).pool, pool);
  });
}

test("threads: a pool setting is capped at 128", () => {
  assert.equal(decideThreads(input({ settings: settings({ "ue-pool-android": "500" }), cls: "android" })).pool, 128);
});
