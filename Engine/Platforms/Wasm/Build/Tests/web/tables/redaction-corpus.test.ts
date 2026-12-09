// The redaction corpus: every line here leaves the browser through redactLine (crash reports, the log download, the card).
import { test } from "node:test";
import assert from "node:assert/strict";
import { KNOWN_MOUNTS, redactLine, TOKEN_REMOVED } from "../../../Web/page/redact.ts";

const JWT = "eyJhbGciOiJIUzI1NiJ9.eyJzdWIiOiIxMjM0NTY3ODkwIn0.dozjgNryP4J3jVmNHl0w5N_XgL0n3I9PlFUP0THsR8U";
const KEY = "AKIAIOSFODNN7EXAMPLEwJalrXUtnFEMIK7MDENGbPxRfiCY";
const GUID = "UECC-Wasm-0123456789ABCDEF0123456789ABCDEF_0000";

/** [what, line, the masked line]. */
const CORPUS: [string, string, string][] = [
  ["the command line", "LogInit: Command Line: -token=abc /Game/Map", "[command line removed]"],
  ["the staged command line", "LOADTIME staged_cmdline 12 /Game/Map -auth=x", "[command line removed]"],
  [
    "a query value",
    "GET https://cdn.example.com/a.pak?sig=abc&exp=1 failed",
    "GET https://cdn.example.com/a.pak?[query removed] failed",
  ],
  ["a question mark that is no query", "Are you sure? yes", "Are you sure? yes"],
  ["a key=value secret", "login password=hunter2 ok", "login password=[removed] ok"],
  ["a quoted secret", 'auth_token: "a b c" ok', "auth_token: [removed] ok"],
  ["a session id", "-SessionId=12345 started", "-SessionId=[removed] started"],
  ["a JWT", `bearer ${JWT}`, `bearer ${TOKEN_REMOVED}`],
  ["a long base64 key", `key ${KEY}`, `key ${TOKEN_REMOVED}`],
  ["base64 with slashes", "blob dGhpcy9pcy9hL2xvbmcvYmFzZTY0L3N0cmluZy93aXRoL3NsYXNoZXM=", `blob ${TOKEN_REMOVED}`],
  ["the crash id", `CrashGUID ${GUID}`, `CrashGUID ${GUID}`],
  [
    "an asset path under /Game/",
    "LogStreaming: Loading /Game/Characters/Heroes/Mannequin/Animations/Run.Run",
    "LogStreaming: Loading /Game/Characters/Heroes/Mannequin/Animations/Run.Run",
  ],
  [
    "a long name under /Game/",
    "Loading /Game/Maps/abcdefghijklmnopqrstuvwxyz0123456789ABCD.umap",
    `Loading /Game/Maps/${TOKEN_REMOVED}.umap`,
  ],
  [
    "an unseen mount's long path",
    "Loading /SecretPlugin/Content/Things/AndMoreThings/Deep",
    `Loading ${TOKEN_REMOVED}`,
  ],
  ["a run with no path start", "at Lyra/Content/Paks/LyraContentPakChunk1", `at ${TOKEN_REMOVED}`],
  [
    "an engine source location",
    "Fatal error: [File:../../../Engine/Source/Runtime/Core/Private/Misc/AssertionMacros.cpp] [Line: 42]",
    "Fatal error: [File:../../../Engine/Source/Runtime/Core/Private/Misc/AssertionMacros.cpp] [Line: 42]",
  ],
  [
    "a backslash drive path, made relative to its source root",
    "[File:D:\\build\\Sync\\Engine\\Source\\Runtime\\Engine\\Private\\World.cpp] [Line: 7]",
    "[File:Engine/Source/Runtime/Engine/Private/World.cpp] [Line: 7]",
  ],
  [
    "a user's home folder never reaches the report",
    "[File:/Users/jane.doe/UE/Engine/Source/Runtime/Core/Private/X.cpp] [Line: 3]",
    "[File:Engine/Source/Runtime/Core/Private/X.cpp] [Line: 3]",
  ],
  [
    "an Engine/Source-relative path",
    "[File:Runtime/RenderCore/Private/RenderingThread.cpp] [Line: 1]",
    "[File:Runtime/RenderCore/Private/RenderingThread.cpp] [Line: 1]",
  ],
  [
    "an emsdk header",
    "[File:/emsdk/upstream/emscripten/system/lib/libc/musl/src/internal/atomic.h] [Line: 9]",
    "[File:emsdk/upstream/emscripten/system/lib/libc/musl/src/internal/atomic.h] [Line: 9]",
  ],
  [
    "a path starting at Programs",
    "[File:Programs/UnrealBuildTool/Platform/Wasm/WasmToolChainBits.cpp] [Line: 2]",
    `[File:${TOKEN_REMOVED}.cpp] [Line: 2]`,
  ],
  [
    "a .cuh file",
    "[File:Engine/Source/ThirdParty/SomeLibrary/Kernels/Reduce.cuh] [Line: 2]",
    `[File:${TOKEN_REMOVED}.cuh] [Line: 2]`,
  ],
  [
    "a token inside [File:]",
    `[File:Engine/Source/${KEY}/X.cpp] [Line: 1]`,
    `[File:Engine/Source/${TOKEN_REMOVED}/X.cpp] [Line: 1]`,
  ],
];

for (const [what, line, masked] of CORPUS) {
  test(`redact: ${what}`, () => {
    assert.equal(redactLine(line), masked);
  });
}

test("a mount point the log named is kept like /Game/", () => {
  const line = "Loading /MyPlugin/Content/Things/AndMoreThings/Deep";
  assert.equal(redactLine(line, [...KNOWN_MOUNTS, "/MyPlugin/"]), line);
});

/** A small seeded generator, so every run masks the same lines. */
function random(seed: number): () => number {
  let s = seed >>> 0;
  return () => {
    s = (s * 1664525 + 1013904223) >>> 0;
    return s / 2 ** 32;
  };
}
const ALPHABET = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/_-";
const token = (next: () => number, length: number): string =>
  Array.from({ length }, () => ALPHABET[Math.floor(next() * ALPHABET.length)]).join("");

test("of 20,000 random 32-64 character tokens, none survive", () => {
  const next = random(1);
  let kept = 0;
  for (let i = 0; i < 20000; i++) {
    const t = token(next, 32 + Math.floor(next() * 33));
    if (redactLine(`value ${t} end`).includes(t)) kept++;
  }
  assert.equal(kept, 0);
});

test("2,000 seeded log lines keep their asset paths and lose their tokens", () => {
  const next = random(2);
  for (let i = 0; i < 2000; i++) {
    const path = `/Game/${token(next, 6).replace(/[+/_-]/g, "a")}/${token(next, 10).replace(/[+/_-]/g, "b")}.uasset`;
    const secret = token(next, 40);
    const out = redactLine(`LogStreaming: ${path} loaded for ${secret}`);
    assert.ok(out.includes(path), out);
    assert.ok(!out.includes(secret), out);
  }
});

test("a pathological line is masked in well under 100 ms", () => {
  const lines = [
    "?" + "=".repeat(100000),
    "a".repeat(100000),
    "key=" + "x ".repeat(50000),
    "[File:" + "/a".repeat(50000),
  ];
  for (const line of lines) {
    const start = performance.now();
    redactLine(line);
    assert.ok(performance.now() - start < 100, `${line.slice(0, 10)}...`);
  }
});
