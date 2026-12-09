import { test } from "node:test";
import assert from "node:assert/strict";
import {
  FIRST_FRAME_WAIT_MS,
  GAME_READY_WAIT_MS,
  HOLD_SLACK_MS,
  READY_LINE_WAIT_MS,
  ReadyFlow,
  type ReadyHost,
} from "../../../../Web/page/ready.ts";

/** A host with a manual clock: run(ms) fires every timer due by then. */
function fake(opts: { pending?: string; shell?: Promise<void> | null } = {}) {
  let now = 0;
  const timers: { at: number; run: () => void; live: boolean }[] = [];
  const events: string[] = [];
  const host: ReadyHost = {
    after: (ms, run) => {
      const t = { at: now + ms, run, live: true };
      timers.push(t);
      return () => {
        t.live = false;
      };
    },
    log: (l) => events.push(l.split(" ").slice(0, 3).join(" ")),
    showReady: (click) => events.push(click ? "ready (click)" : "ready"),
    awaitClick: () => events.push("await click"),
    lift: () => events.push("lift"),
    downloadPending: () => opts.pending ?? "",
    shellHandoff: () => opts.shell ?? null,
  };
  const advance = (ms: number) => {
    now += ms;
    for (const t of timers.filter((x) => x.live && x.at <= now)) {
      t.live = false;
      t.run();
    }
  };
  return { host, events, advance };
}

test("the ready line lifts the cover at the first canvas frame", () => {
  const f = fake();
  const flow = new ReadyFlow(f.host, { startOnClick: false, harness: false });
  flow.engineReady();
  assert.deepEqual(f.events, ["ready"]);
  flow.canvasFramed();
  assert.equal(flow.state, "lifted");
});

test("with no canvas frame the cover lifts after the wait", () => {
  const f = fake();
  const flow = new ReadyFlow(f.host, { startOnClick: false, harness: false });
  flow.engineReady();
  f.advance(FIRST_FRAME_WAIT_MS);
  assert.equal(flow.state, "lifted");
});

test("a build that prints waits for the line after the event; one that prints nothing lifts on it", () => {
  const silent = new ReadyFlow(fake().host, { startOnClick: false, harness: true });
  silent.readyEvent();
  assert.equal(silent.state, "lifted");
  const f = fake();
  const printing = new ReadyFlow(f.host, { startOnClick: false, harness: true });
  printing.printed();
  printing.readyEvent();
  assert.equal(printing.state, "starting");
  f.advance(READY_LINE_WAIT_MS);
  assert.equal(printing.state, "lifted");
});

test("ue-start=click waits for the click, then lifts", () => {
  const f = fake();
  const flow = new ReadyFlow(f.host, { startOnClick: true, harness: false });
  flow.canvasFramed();
  flow.engineReady();
  assert.deepEqual([flow.state, f.events.at(-1)], ["awaiting-click", "await click"]);
  flow.clicked();
  assert.equal(flow.state, "lifted");
});

test("a game that said it signals ready lifts on its signal, or after the wait", () => {
  const f = fake();
  const flow = new ReadyFlow(f.host, { startOnClick: false, harness: true });
  flow.expectGame();
  flow.engineReady();
  assert.equal(flow.state, "awaiting-game");
  flow.gameReady();
  assert.equal(flow.state, "lifted");
  const g = fake();
  const late = new ReadyFlow(g.host, { startOnClick: false, harness: true });
  late.expectGame();
  late.engineReady();
  g.advance(GAME_READY_WAIT_MS);
  assert.equal(late.state, "lifted");
});

test("a game signal nobody asked for is ignored", () => {
  const flow = new ReadyFlow(fake().host, { startOnClick: false, harness: true });
  flow.gameReady();
  assert.equal(flow.state, "starting");
});

test("the pipeline hold keeps the cover until settled, or the cap plus slack", () => {
  const f = fake();
  const flow = new ReadyFlow(f.host, { startOnClick: false, harness: true });
  flow.holdAnnounced(2500);
  flow.engineReady();
  assert.equal(flow.state, "holding");
  flow.holdSettled("settled");
  assert.equal(flow.state, "lifted");
  const g = fake();
  const capped = new ReadyFlow(g.host, { startOnClick: false, harness: true });
  capped.holdAnnounced(2500);
  capped.engineReady();
  g.advance(2500 + HOLD_SLACK_MS);
  assert.equal(capped.state, "lifted");
});

test("the hold is skipped while the download is not in", () => {
  const f = fake({ pending: "10 of 20 MB" });
  const flow = new ReadyFlow(f.host, { startOnClick: false, harness: true });
  flow.holdAnnounced(2500);
  flow.engineReady();
  assert.equal(flow.state, "lifted");
  assert.ok(f.events.includes("PAGE HOLD skipped:"));
});

test("an intro shell hands off before the lift", async () => {
  let handedOff: () => void = () => undefined;
  const f = fake({
    shell: new Promise<void>((r) => {
      handedOff = r;
    }),
  });
  const flow = new ReadyFlow(f.host, { startOnClick: false, harness: true });
  flow.engineReady();
  assert.equal(flow.state, "awaiting-shell");
  handedOff();
  await Promise.resolve();
  await Promise.resolve();
  assert.equal(flow.state, "lifted");
});

test("after a stop nothing lifts", () => {
  const f = fake();
  const flow = new ReadyFlow(f.host, { startOnClick: false, harness: false });
  flow.stop();
  flow.engineReady();
  flow.canvasFramed();
  assert.ok(!f.events.includes("lift"));
});
