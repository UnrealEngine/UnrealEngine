import { test } from "node:test";
import assert from "node:assert/strict";
import { benchResult, DRAWS, fastest, roundMs, screenPercentage } from "../../../../Web/page/gpu-bench.ts";

test("a believable GPU span is used; a stale one falls back to wall time", () => {
  assert.deepEqual(roundMs(6, 3), { ms: 3 / DRAWS, stale: false });
  assert.deepEqual(roundMs(6, 6.04), { ms: 6.04 / DRAWS, stale: false });
  assert.deepEqual(roundMs(6, 500), { ms: 6 / DRAWS, stale: true });
  assert.deepEqual(roundMs(6, null), { ms: 1, stale: false });
});

test("the fastest round counts; zero rounds are not the fastest, and mostly-zero is no reading", () => {
  assert.equal(fastest([0.5, 0.3, 0, 0.4, 0.6]), 0.3);
  assert.equal(fastest([0, 0, 0, 0.4, 0]), 0);
});

test("the timer names stale timestamps", () => {
  assert.equal(
    benchResult(
      [
        { ms: 0.3, stale: true },
        { ms: 0.2, stale: false },
      ],
      true,
    ).timer,
    "wall (stale timestamps)",
  );
  assert.equal(benchResult([{ ms: 0.3, stale: false }], false).timer, "wall");
});

test("a faster GPU gets a higher starting resolution", () => {
  assert.equal(screenPercentage(0), null);
  assert.equal(screenPercentage(10), 72.9);
  assert.ok((screenPercentage(0.05) ?? 0) > (screenPercentage(0.5) ?? 0));
  assert.equal(screenPercentage(0.01), 133);
});
