import { test } from "node:test";
import assert from "node:assert/strict";
import {
  allowListed,
  crashGuid,
  offsetBytes,
  pageContext,
  portableStack,
  reportError,
  reportStack,
  stackOffsets,
  withPageFields,
  xmlEscape,
  xmlField,
} from "../../../../Web/page/crash-context.ts";

const ENGINE_CONTEXT = `<?xml version="1.0" encoding="UTF-8"?>
<FGenericCrashContext>
<RuntimeProperties>
<CrashGUID>UECC-Wasm-0123456789ABCDEF0123456789ABCDEF_0000</CrashGUID>
<CrashType>Assert</CrashType>
<ErrorMessage>Assertion failed: Ptr [File:../Engine/Source/Runtime/X.cpp] [Line: 10] secret=abc</ErrorMessage>
<CommandLine>-token=abc /Game/Map</CommandLine>
<UserName>joe</UserName>
<MemoryStats.TotalPhysical>8589934592</MemoryStats.TotalPhysical>
<EngineVersion>5.9.0-123+++UE5</EngineVersion>
</RuntimeProperties>
<PlatformProperties>
<Wasm.Pointer64>1</Wasm.Pointer64>
<Wasm.Secret>x</Wasm.Secret>
</PlatformProperties>
<GameData><Score>1</Score></GameData>
</FGenericCrashContext>`;

test("only allow-listed fields whose values pass their rule reach the report", () => {
  const xml = allowListed(ENGINE_CONTEXT);
  assert.equal(xmlField(xml, "CrashType"), "Assert");
  assert.equal(xmlField(xml, "ErrorMessage"), "Assertion failed: [File:../Engine/Source/Runtime/X.cpp] [Line: 10]");
  assert.equal(xmlField(xml, "MemoryStats.TotalPhysical"), "8589934592");
  assert.equal(xmlField(xml, "Wasm.Pointer64"), "1");
  for (const gone of ["CommandLine", "UserName", "Wasm.Secret", "Score"]) assert.equal(xmlField(xml, gone), "", gone);
  assert.ok(!xml.includes("abc") && !xml.includes("joe"));
});

const ERRORS: [string, string][] = [
  ["Fatal error: [File:A.cpp] [Line: 1] message with a secret", "Fatal error: [File:A.cpp] [Line: 1]"],
  ["RuntimeError: memory access out of bounds", "RuntimeError: memory access out of bounds"],
  ["RuntimeError: my own text https://x/y?k=v", ""],
  ["TypeError: x is undefined", ""],
];
for (const [message, kept] of ERRORS) {
  test(`error message: ${message.slice(0, 40)}`, () => {
    assert.equal(reportError(message), kept);
  });
}

test("stack URLs become file names and odd frames are dropped", () => {
  const stack = [
    "Error",
    "    at foo (https://game.example.com/Lyra/Binaries/Wasm/LyraGame.js?v=1:10:5)",
    "    at https://game.example.com/Lyra/LyraGame.wasm:wasm-function[12]:0x1a2b",
    "bar@https://game.example.com/a.js:3:4",
    "    something with a password=x",
  ].join("\n");
  assert.equal(
    reportStack(stack),
    "at foo (LyraGame.js:10:5)\nat LyraGame.wasm:wasm-function[12]:0x1a2b\nbar@a.js:3:4",
  );
});

test("the portable call stack names the module at base 0 with each offset", () => {
  const offsets = stackOffsets("at x:wasm-function[1]:0x10\nat y:wasm-function[2]:0xff");
  assert.deepEqual(offsets, [16n, 255n]);
  assert.match(portableStack(offsets, "Lyra.wasm"), /^<PCallStack>\nLyra\.wasm {2}0x0000000000000000 \+ 10 {14}\n/);
  assert.equal(offsetBytes(offsets).length, 16);
  assert.equal(portableStack([], "x"), "<PCallStack></PCallStack>");
});

test("a page-written context is a Crash for a trap and keeps its fields through the list", () => {
  const xml = pageContext({
    kind: "abort",
    guid: crashGuid(new Uint8Array(16)),
    project: "Lyra",
    game: "LyraGame",
    message: "RuntimeError: unreachable",
    stack: "at x (a.js:1:1)",
    portable: portableStack([1n], "m.wasm"),
    hash: "A".repeat(40),
    secondsSinceStart: 3,
  });
  const kept = allowListed(
    withPageFields(xml, [
      ["Wasm.PageKind", "abort"],
      ["Wasm.Browser", "Chrome 140 Windows"],
    ]),
  );
  assert.equal(xmlField(kept, "CrashType"), "Crash");
  assert.equal(xmlField(kept, "CrashGUID"), "UECC-Wasm-00000000000000000000000000000000_0000");
  assert.equal(xmlField(kept, "Wasm.Browser"), "Chrome 140 Windows");
  assert.equal(xmlField(kept, "PCallStackHash"), "A".repeat(40));
});

test("a lost device is a GPUCrash and out of memory an OutOfMemory", () => {
  const facts = {
    guid: "g",
    project: "p",
    game: "g",
    message: "",
    stack: "",
    portable: "",
    hash: "",
    secondsSinceStart: 0,
  };
  assert.equal(xmlField(pageContext({ ...facts, kind: "device-lost" }), "CrashType"), "GPUCrash");
  assert.equal(xmlField(pageContext({ ...facts, kind: "out-of-memory" }), "CrashType"), "OutOfMemory");
});

test("XML 1.0 control characters never reach the context", () => {
  assert.equal(xmlEscape("a\u0001b<\u0008>￾"), "ab&lt;&gt;");
});
