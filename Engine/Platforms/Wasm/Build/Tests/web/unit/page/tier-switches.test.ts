import { test } from "node:test";
import assert from "node:assert/strict";
import { asksUpperTier, dropRaisingSwitches, tierSwitches, wordsOf } from "../../../../Web/page/tier.ts";

const READS: [string, string[], string[]][] = [
  ["any case", ["-webgpusm5"], ["-webgpusm5"]],
  ["a slash", ["/WebGPUMobileDeferred"], ["-webgpumobiledeferred"]],
  ["inside one argument", ["-NoLogThread -WebGPUNoSM5"].map((a) => `"x" ${a}`), ["-webgpunosm5"]],
  ["not in quotes", ['-ExecCmds="-WebGPUSM5"'], []],
  ["not in an argument quoted whole", ["-ExecCmds=a -WebGPUSM5"], []],
];
for (const [name, args, expected] of READS) {
  test(`tier switches read ${name}`, () => {
    assert.deepEqual([...tierSwitches(args)], expected);
  });
}

test("an upper tier is asked by SM5, or by mobile deferred without its 'no'", () => {
  assert.equal(asksUpperTier(["-WebGPUSM5"]), true);
  assert.equal(asksUpperTier(["-WebGPUMobileDeferred"]), true);
  assert.equal(asksUpperTier(["-WebGPUMobileDeferred", "-WebGPUNoMobileDeferred"]), false);
  assert.equal(asksUpperTier(["-WebGPUNoSM5"]), false);
});

test("after a fallback only the raising words go, and the rest keeps its spacing", () => {
  const { kept, dropped } = dropRaisingSwitches([
    "/Game/Map",
    '"a"  -WebGPUSM5 -x',
    "-webgpumobiledeferred",
    "-WebGPUNoSM5",
  ]);
  assert.deepEqual(dropped, ["-WebGPUSM5", "-webgpumobiledeferred"]);
  assert.deepEqual(kept, ["/Game/Map", '"a"  -x', "-WebGPUNoSM5"]);
});

test("words split on spaces outside quotes", () => {
  assert.deepEqual(wordsOf('"a b" c'), ['"a b"', "c"]);
});
