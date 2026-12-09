import { test } from "node:test";
import assert from "node:assert/strict";
import { Marks, WorkerTracker } from "../../../../Web/page/runtime.ts";
import { logDownload, logFileName, PageLog, PAGE_LOG_LINES } from "../../../../Web/page/page-wiring.ts";
import { ShellSlot } from "../../../../Web/page/shell.ts";
import { languagesOf, makeTranslate } from "../../../../Web/page/messages.ts";
import { redactLine } from "../../../../Web/page/redact.ts";

test("strings: the full tag first, then its language, else English", () => {
  const t = makeTranslate(languagesOf("fr-CA"), { fr: { Ready: "Prêt" }, "fr-ca": { Reload: "Recharger" } });
  assert.deepEqual([t("Ready"), t("Reload"), t("Other")], ["Prêt", "Recharger", "Other"]);
});

test("marks log each name once, and the boot phases as UE_RUN BOOT", () => {
  const lines: string[] = [];
  const marks = new Marks(
    () => 12.4,
    (l) => lines.push(l),
  );
  marks.mark("page");
  marks.mark("page");
  marks.mark("runtime");
  assert.deepEqual(lines, [
    "LOADTIME page 12",
    "UE_RUN BOOT page 12",
    "LOADTIME runtime 12",
    "UE_RUN BOOT runtime_ready 12",
  ]);
});

test("the log download masks every part and keeps the CrashGUID", () => {
  const text = logDownload(
    {
      title: "Lyra",
      when: "now",
      address: "https://e.com/g/index.html",
      userAgent: "UA",
      card: "stopped token=abc",
      gameLog: { text: "LogInit: Command Line: -auth=x\nCrashGUID UECC-Wasm-0123456789ABCDEF0123456789ABCDEF_0000" },
      pageLines: ["GET a?k=v"],
    },
    (l) => redactLine(l),
  );
  assert.ok(!text.includes("abc") && !text.includes("-auth=x") && !text.includes("k=v"));
  assert.ok(text.includes("UECC-Wasm-0123456789ABCDEF0123456789ABCDEF_0000"));
  assert.ok(text.includes("[command line removed]"));
});

test("the page log keeps its last lines", () => {
  const log = new PageLog();
  for (let i = 0; i < PAGE_LOG_LINES + 5; i++) log.add("log", String(i), 0);
  assert.equal(log.all.length, PAGE_LOG_LINES);
});

test("the engine's log file name is used, lower-cased, else the project's", () => {
  assert.equal(logFileName("Lyra_2.log", "Lyra"), "lyra_2.log");
  assert.equal(logFileName(undefined, "Lyra"), "lyra.log");
});

test("a stop ends every live Worker once, and one made after it at once", () => {
  const tracker = new WorkerTracker();
  const ended: number[] = [];
  const make = (id: number) => ({ terminate: () => ended.push(id) });
  tracker.add(make(1));
  tracker.add(make(2));
  assert.equal(tracker.stopAll(), 2);
  assert.equal(tracker.stopAll(), 0);
  tracker.add(make(3));
  assert.deepEqual(ended, [1, 2, 3]);
});

test("one intro shell per page; its handoff is waited for at most a bounded time", async () => {
  const lines: string[] = [];
  const slot = new ShellSlot(
    () => "container",
    (l) => lines.push(l),
    () => Promise.resolve(),
  );
  let shown: unknown = null;
  assert.equal(
    slot.register(
      {
        show: (c) => {
          shown = c;
        },
        handoff: () => new Promise(() => undefined),
      },
      true,
    ),
    true,
  );
  assert.equal(slot.register({}, true), false);
  assert.equal(shown, "container");
  await slot.handoff(() => 0);
  assert.equal(
    slot.handoff(() => 0),
    null,
  );
  assert.ok(lines.includes("PAGE SHELL handoff 0 ms"));
});
