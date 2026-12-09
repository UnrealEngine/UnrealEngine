import { test } from "node:test";
import assert from "node:assert/strict";
import { AudioKeeper, type AudioContextLike } from "../../../../Web/page/audio.ts";

class FakeContext implements AudioContextLike {
  state: string;
  calls: string[] = [];
  constructor(state: string) {
    this.state = state;
  }
  resume(): Promise<void> {
    this.calls.push("resume");
    this.state = "running";
    return Promise.resolve();
  }
  suspend(): Promise<void> {
    this.calls.push("suspend");
    this.state = "suspended";
    return Promise.resolve();
  }
  close(): Promise<void> {
    this.state = "closed";
    return Promise.resolve();
  }
}

function setup(context: FakeContext | null, hiddenAtStart = false) {
  let hidden = hiddenAtStart;
  const media: string[] = [];
  let tick: () => void = () => undefined;
  const keeper = new AudioKeeper({
    context: () => context,
    hidden: () => hidden,
    mediaState: (s) => media.push(s),
    every: (_ms, run) => {
      tick = run;
      return () => {
        tick = () => undefined;
      };
    },
  });
  return {
    keeper,
    media,
    setHidden: (h: boolean) => {
      hidden = h;
    },
    tick: () => tick(),
  };
}

test("the first gesture resumes a suspended context", () => {
  const c = new FakeContext("suspended");
  setup(c).keeper.gesture();
  assert.deepEqual(c.calls, ["resume"]);
});

test("hidden: the page suspends a running context and pauses the media session; visible again resumes it once", () => {
  const c = new FakeContext("running");
  const s = setup(c);
  s.setHidden(true);
  s.keeper.hide();
  s.keeper.gesture();
  assert.deepEqual([c.calls, s.media], [["suspend"], ["paused"]]);
  s.setHidden(false);
  s.keeper.show();
  s.keeper.show();
  assert.deepEqual(
    [c.calls, s.media],
    [
      ["suspend", "resume"],
      ["paused", "none"],
    ],
  );
});

test("a context the game suspended is not resumed by becoming visible", () => {
  const c = new FakeContext("suspended");
  const s = setup(c);
  s.setHidden(true);
  s.keeper.hide();
  s.setHidden(false);
  s.keeper.show();
  assert.deepEqual(c.calls, []);
});

test("one closed while hidden is not resumed", () => {
  const c = new FakeContext("running");
  const s = setup(c);
  s.setHidden(true);
  s.keeper.hide();
  c.state = "closed";
  s.setHidden(false);
  s.keeper.show();
  assert.deepEqual(c.calls, ["suspend"]);
});

test("while hidden the watch suspends a context that starts later, including on a page opened hidden", () => {
  const c = new FakeContext("suspended");
  const s = setup(c, true);
  s.keeper.watch();
  c.state = "running";
  s.tick();
  assert.deepEqual(c.calls, ["suspend"]);
});

test("an interrupted context counts as playing", () => {
  const c = new FakeContext("interrupted");
  const s = setup(c);
  s.setHidden(true);
  s.keeper.hide();
  assert.deepEqual(c.calls, ["suspend"]);
});

test("hiding while a resume is pending suspends again", () => {
  const c = new FakeContext("suspended");
  c.resume = () => {
    c.calls.push("resume");
    return new Promise(() => undefined);
  };
  const s = setup(c);
  s.keeper.gesture();
  s.setHidden(true);
  s.keeper.hide();
  assert.deepEqual(c.calls, ["resume", "suspend"]);
});

test("a stop closes the context and says what it was", () => {
  const c = new FakeContext("running");
  assert.equal(setup(c).keeper.close(), "running");
  assert.equal(c.state, "closed");
  assert.equal(setup(null).keeper.close(), "none");
});
