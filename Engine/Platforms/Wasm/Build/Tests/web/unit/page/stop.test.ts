import { test } from "node:test";
import assert from "node:assert/strict";
import { PageStop, type StopHost } from "../../../../Web/page/stop.ts";
import type { Card } from "../../../../Web/page/view.ts";

function setup() {
  const cards: Card[] = [];
  const announced: { kind: string; stop?: string; file?: unknown }[] = [];
  const reports: string[] = [];
  const calls: string[] = [];
  let text = "";
  const host: StopHost = {
    t: (s) => s,
    project: "Lyra",
    moduleUrl: () => "Lyra/Binaries/Wasm/LyraGame.wasm",
    showCard: (c) => {
      cards.push(c);
      text = c.text;
    },
    updateCardText: (t) => {
      text = t;
    },
    offerReport: () => undefined,
    announce: (d) => announced.push(d),
    endGame: () => calls.push("end"),
    stopLoads: (why) => calls.push("loads " + why),
    titleFor: (stop) => `title ${stop}`,
    crash: {
      build: (kind: string) => {
        reports.push(kind);
        return Promise.resolve(null);
      },
    } as unknown as StopHost["crash"],
    redact: (l) => l,
  };
  return { stop: new PageStop(host), cards, announced, reports, calls, text: () => text };
}

test("the first stop shows its card; later errors are its echo", () => {
  const s = setup();
  s.stop.fail("Aborted(native code called abort())");
  s.stop.fail("RuntimeError: unreachable");
  assert.equal(s.cards.length, 1);
  assert.deepEqual(s.reports, ["abort"]);
});

test("a printed device-lost line opens the device-lost card", () => {
  const s = setup();
  s.stop.line("WEBGPU ERROR device lost");
  assert.equal(s.announced[0]?.kind, "device-lost");
  assert.match(s.text(), /^The graphics device stopped/);
});

test("a refused graphics device opens its own card", () => {
  const s = setup();
  s.stop.line(
    "WebRHI: requestDevice failed (3): Failed to execute 'requestDevice' on 'GPUAdapter': ID3D12Device::CreateDescriptorHeap",
  );
  s.stop.fail("Aborted(native code called abort())");
  assert.equal(s.announced[0]?.kind, "no-gpu-device");
  assert.equal(s.cards.length, 1);
  assert.equal(s.cards[0]?.title, "The graphics card is busy.");
  assert.match(s.text(), /^The browser could not give the game the graphics card/);
});

test("the last fatal line leads an abort's card", () => {
  const s = setup();
  s.stop.line("LogWindows: Fatal error: [File:A.cpp] [Line: 3] Ptr was null");
  s.stop.fail("Aborted(native code called abort())");
  assert.equal(s.text(), "Fatal error: [File:A.cpp] [Line: 3] Ptr was null\n\nAborted(native code called abort())");
});

test("a lost connection is the network card", () => {
  const s = setup();
  s.stop.fail("TypeError: Failed to fetch");
  assert.equal(s.announced[0]?.kind, "network");
  assert.equal(s.cards[0]?.title, "The connection was lost.");
});

test("a file problem leads the card, and later ones join under it", () => {
  const s = setup();
  s.stop.fileProblem({ path: "Lyra/Content/Paks/a.pak", status: 404, expected: 10, got: -1 });
  s.stop.fail("Aborted(x)");
  assert.match(
    s.text(),
    /^A file of the game is missing \(or incomplete\) on this site: Lyra\/Content\/Paks\/a\.pak \(HTTP 404\)/,
  );
  assert.ok(s.announced[0]?.file);
  s.stop.fileProblem({ path: "Lyra/Content/Paks/$b.pak", status: 416, expected: 10, got: 4 });
  assert.match(s.text(), /Also missing or incomplete: Lyra\/Content\/Paks\/\$b\.pak\n\nAborted\(x\)$/);
});

test("another game's file problem is ignored", () => {
  const s = setup();
  s.stop.fileProblem({ path: "Other/Content/x.pak", status: 404, expected: 1, got: -1 });
  s.stop.fail("Aborted(x)");
  assert.doesNotMatch(s.text(), /Other\/Content/);
});

test("an unsupported stop stops the loads, makes no report for a file stop, and ends the game after the card", async () => {
  const s = setup();
  s.stop.unsupported("serve the page", "file");
  assert.deepEqual([s.cards[0]?.title, s.cards[0]?.unsupported], ["title file", "file"]);
  assert.deepEqual(s.reports, []);
  await Promise.resolve();
  assert.deepEqual(s.calls, ["loads file", "end"]);
});

test("a recovering page shows no card", () => {
  const s = setup();
  s.stop.recovering = true;
  s.stop.fail("Aborted(x)");
  assert.equal(s.cards.length, 0);
});
