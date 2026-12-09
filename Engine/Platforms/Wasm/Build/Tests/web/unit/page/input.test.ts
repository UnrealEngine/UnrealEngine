import { test } from "node:test";
import assert from "node:assert/strict";
import { hintView, keepRightClick, keepsTab, makePageHook, parseHint } from "../../../../Web/page/input.ts";

test("the key hint parses key=label pairs", () => {
  assert.deepEqual(parseHint("Esc=Menu; Tab=Controls;F"), [
    ["Esc", "Menu"],
    ["Tab", "Controls"],
    ["F", ""],
  ]);
  assert.deepEqual(parseHint(""), []);
});

const VIEWS: [string, Parameters<typeof hintView>[0], boolean, boolean, number][] = [
  [
    "no keys and sound suspended: the sound prompt",
    { keys: [], soundSuspended: true, playing: true, inMenu: false },
    false,
    true,
    0,
  ],
  ["no keys and sound on: nothing", { keys: [], soundSuspended: false, playing: true, inMenu: false }, true, false, 0],
  [
    "keys: the plate stays",
    {
      keys: [
        ["Esc", "Menu"],
        ["Tab", "x"],
      ],
      soundSuspended: false,
      playing: true,
      inMenu: false,
    },
    false,
    false,
    2,
  ],
  [
    "in a menu only the first key shows",
    {
      keys: [
        ["Esc", "Menu"],
        ["Tab", "x"],
      ],
      soundSuspended: false,
      playing: true,
      inMenu: true,
    },
    false,
    false,
    1,
  ],
  [
    "before the lift nothing shows",
    { keys: [["Esc", "Menu"]], soundSuspended: true, playing: false, inMenu: false },
    true,
    true,
    1,
  ],
];
for (const [name, facts, hidden, prompt, shown] of VIEWS) {
  test(`hint: ${name}`, () => {
    const v = hintView(facts);
    assert.deepEqual([v.hidden, v.soundPrompt, v.keysShown], [hidden, prompt, shown]);
  });
}

test("in a menu the first key brings the player back", () => {
  assert.equal(
    hintView({ keys: [["Esc", "Menu"]], soundSuspended: false, playing: true, inMenu: true }).firstLabel,
    "Back to the game",
  );
});

test("Tab stays in the game while it plays, unless a modifier is held", () => {
  const tab = { key: "Tab", altKey: false, ctrlKey: false, metaKey: false };
  assert.equal(keepsTab(tab, true), true);
  assert.equal(keepsTab({ ...tab, altKey: true }, true), false);
  assert.equal(keepsTab(tab, false), false);
});

test("the pointer-lock hook asks for raw movement, then the plain lock, only while wanted", async () => {
  const asks: unknown[] = [];
  const canvas = {
    requestPointerLock(options?: { unadjustedMovement: boolean }) {
      asks.push(options ?? "plain");
      return options ? Promise.reject(new Error("no raw movement")) : Promise.resolve();
    },
  };
  const hook = makePageHook(canvas, () => false, false);
  hook.lock();
  assert.equal(asks.length, 0);
  hook.wanted = true;
  hook.lock();
  await new Promise((r) => setImmediate(r));
  assert.deepEqual(asks, [{ unadjustedMovement: true }, "plain"]);
});

test("a right click on the canvas opens no browser menu", () => {
  const listeners: ((event: { preventDefault(): void }) => void)[] = [];
  keepRightClick({ addEventListener: (_type, listener) => listeners.push(listener) });
  let prevented = 0;
  for (const listener of listeners) listener({ preventDefault: () => (prevented += 1) });
  assert.equal(listeners.length, 1);
  assert.equal(prevented, 1);
});
