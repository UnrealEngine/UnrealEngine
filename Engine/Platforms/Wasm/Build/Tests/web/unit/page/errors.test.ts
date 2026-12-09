import { test } from "node:test";
import assert from "node:assert/strict";
import { LOG } from "../../../../Web/shared/contract.gen.ts";
import { crashStackIsFatal } from "../../../../Web/page/engine-events.ts";
import {
  abortKind,
  classifyLine,
  fatalLead,
  isOwnFile,
  networkLost,
  truncatedModule,
} from "../../../../Web/page/stop.ts";

const LINES: [string, string, string | null][] = [
  ["the RHI's device-lost line", "WEBGPU ERROR device lost: reason destroyed", "device-lost"],
  ["a fatal device-lost line", "Fatal error: [File:../X.cpp] [Line: 12] WebGPU device lost", "device-lost"],
  ["the RHI's log line", "[2025.01.01-00.00.00:000][  0]LogWebGPU: Error: WebGPU device lost", "device-lost"],
  ["a harness abort", "HARNESS ABORT Fatal error: WEBGPU ERROR device lost", "device-lost"],
  ["an abort", "Aborted(WebGPU device lost)", "device-lost"],
  ["a line that quotes it", "LogTemp: Display: the text 'WEBGPU ERROR device lost' was seen", null],
  ["another category's error", "LogBlueprint: Error: WebGPU device lost", null],
  ["the engine's OOM", "LogMemory: Fatal error: Ran out of memory allocating 64 bytes", "out-of-memory"],
  ["OOM allocating", "Fatal error: OOM allocating 4096 bytes", "out-of-memory"],
  ["a heap that cannot grow", "Cannot enlarge memory arrays to size 1 bytes", "out-of-memory"],
  ["an OOM abort", "Aborted(OOM)", "out-of-memory"],
  ["a quoted OOM", "LogTemp: Display: Ran out of memory is a message", null],
  ["a plain line", "LogInit: Display: Starting", null],
];
for (const [name, line, kind] of LINES) {
  test(`line: ${name}`, () => {
    assert.equal(classifyLine(line), kind);
  });
}

const ABORTS: [string, string | null][] = [
  ["RangeError: Out of memory", "out-of-memory"],
  ["WebAssembly.Memory(): could not allocate memory", null],
  ["The game could not start: RangeError: WebAssembly.Memory(): could not allocate memory", "out-of-memory"],
  ["out of memory", "out-of-memory"],
  ["Aborted(native code called abort())", null],
];
for (const [message, kind] of ABORTS) {
  test(`abort: ${message}`, () => {
    assert.equal(abortKind(message), kind);
  });
}

test("each browser's lost-connection wording is the network", () => {
  for (const m of [
    "TypeError: Failed to fetch",
    "TypeError: NetworkError when attempting to fetch resource.",
    "TypeError: Load failed",
  ])
    assert.ok(networkLost(m));
  assert.equal(networkLost("LogNet: Load failed for map"), false);
});

test("a cut-short module is named by its compile error", () => {
  assert.ok(truncatedModule("CompileError: WebAssembly.compile(): section was shorter than expected, unexpected end"));
  assert.equal(truncatedModule("CompileError: invalid opcode"), false);
});

test("the fatal line after the log prefix leads, with its message and no stack", () => {
  const lead = fatalLead(
    "[2025][ 0]LogWindows: Fatal error: [File:A.cpp] [Line: 3]\nAssertion failed: x\n  at foo (a.js:1)",
  );
  assert.equal(lead, "Fatal error: [File:A.cpp] [Line: 3] Assertion failed: x");
  assert.equal(fatalLead("HARNESS ABORT Fatal error: x"), null);
  assert.equal(fatalLead("LogTemp: quoting Fatal error: x"), null);
});

test("another game's file problem is not this page's", () => {
  assert.equal(isOwnFile("Other/Content/Paks/a.pak", "Lyra"), false);
  assert.equal(isOwnFile("Lyra/Content/Paks/a.pak", "Lyra"), true);
  assert.equal(isOwnFile("Engine/Content/x", "Lyra"), true);
});

test("a pthread's crash line ends the page for a trap, an abort or a stack overflow, not another JavaScript error", () => {
  const fatal = (d: object): boolean => crashStackIsFatal(`${LOG.engine.crashStack} ${JSON.stringify(d)}`).fatal;
  assert.equal(fatal({ message: "Uncaught RuntimeError: unreachable", stack: "", trap: true }), true);
  assert.equal(fatal({ message: "Aborted(Assertion failed)", stack: "" }), true);
  assert.equal(fatal({ message: "Uncaught RangeError: Maximum call stack size exceeded", stack: "", trap: false }), true);
  assert.equal(fatal({ message: "RangeError: Maximum call stack size exceeded.", stack: "", trap: false }), true);
  assert.equal(fatal({ message: "InternalError: too much recursion", stack: "", trap: false }), true);
  assert.equal(fatal({ message: "Uncaught TypeError: a is undefined", stack: "", trap: false }), false);
  assert.equal(fatal({ message: "Uncaught RangeError: Invalid array length", stack: "", trap: false }), false);
});
