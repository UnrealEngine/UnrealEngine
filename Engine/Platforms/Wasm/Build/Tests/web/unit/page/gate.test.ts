import { test } from "node:test";
import assert from "node:assert/strict";
import {
  FOCUS_MS,
  gateBegin,
  gateStep,
  openAtStart,
  runGate,
  WAIT_MS,
  type GateStart,
} from "../../../../Web/page/gate.ts";

const ios: GateStart = { ios: true, harness: false, reloadedBy: null, standalone: false, activated: false };

const OPEN: [string, Partial<GateStart>, string | null][] = [
  ["not iOS", { ios: false }, "not-ios"],
  ["a harness run", { harness: true }, "harness"],
  ["the isolation reload", { reloadedBy: "isolation-reload" }, "isolation-reload"],
  ["the service-worker reload", { reloadedBy: "sw-reload" }, "sw-reload"],
  ["a home-screen app", { standalone: true }, "standalone"],
  ["an earlier gesture", { activated: true }, "activation"],
  ["an iOS visit", {}, null],
];
for (const [name, change, reason] of OPEN) {
  test(`gate at start: ${name}`, () => {
    assert.equal(openAtStart({ ...ios, ...change }), reason);
  });
}

const tick = (now: number, visible = true, focused = true) => ({
  type: "tick" as const,
  now,
  visible,
  focused,
  activated: false,
});

test("focus held for FOCUS_MS opens the gate; a shorter one does not", () => {
  let s = gateBegin(0);
  s = gateStep(s, tick(10));
  s = gateStep(s, tick(10 + FOCUS_MS - 1));
  assert.equal(s.open, null);
  s = gateStep(s, { type: "blur" });
  s = gateStep(s, tick(300));
  assert.equal(s.open, null);
  s = gateStep(s, tick(300 + FOCUS_MS));
  assert.equal(s.open, "focus");
});

test("a preview (visible, unfocused) waits and shows Tap to start after WAIT_MS", () => {
  let s = gateBegin(0);
  s = gateStep(s, tick(WAIT_MS - 1, true, false));
  assert.equal(s.waiting, false);
  s = gateStep(s, tick(WAIT_MS, true, false));
  assert.deepEqual([s.waiting, s.open], [true, null]);
  assert.equal(gateStep(s, { type: "gesture", key: false }).open, "tap");
  assert.equal(gateStep(s, { type: "gesture", key: true }).open, "key");
});

test("runGate resolves on a tap and logs each visit line", async () => {
  const lines: string[] = [];
  let gesture: (key: boolean) => void = () => undefined;
  const opened = runGate(ios, {
    now: () => 0,
    visible: () => true,
    focused: () => false,
    activated: () => false,
    gestures: (g) => {
      gesture = g;
      return () => undefined;
    },
    every: () => () => undefined,
    showWaiting: () => undefined,
    log: (l) => lines.push(l),
  });
  gesture(false);
  assert.equal(await opened, "tap");
  assert.deepEqual(
    lines.map((l) => l.split(" ")[2]),
    ["gate", "start"],
  );
});
