import { test } from "node:test";
import assert from "node:assert/strict";
import {
  BATCH_BYTES,
  keepSessionOpen,
  LogForwarder,
  logLine,
  MAX_FAILURES,
  takeBatch,
  type EventSourceLike,
} from "../../../../Web/page/session.ts";

const flush = () => new Promise((r) => setImmediate(r));

test("a batch stays under the size limit but always takes one line", () => {
  const big = "x".repeat(BATCH_BYTES);
  const queue = [big, "a", "b"];
  assert.deepEqual(takeBatch(queue), [big]);
  assert.deepEqual(takeBatch(queue), ["a", "b"]);
});

test("a console call becomes one line with its continuation lines indented", () => {
  assert.equal(logLine(["a", 1, "b\nc"]), "a 1 b\n\tc");
});

function forwarder(statuses: number[]) {
  const posts: string[] = [];
  const timers: (() => void)[] = [];
  const f = new LogForwarder({
    post: async (_url, body) => {
      posts.push(body);
      const status = statuses.shift() ?? 200;
      return { ok: status < 300, status };
    },
    after: (_ms, run) => {
      timers.push(run);
    },
  });
  return { f, posts, fire: () => timers.splice(0).forEach((t) => t()) };
}

test("lines wait for the timer, a flush line goes at once with them", async () => {
  const s = forwarder([]);
  s.f.line("LOADTIME page 1");
  await flush();
  assert.equal(s.posts.length, 0);
  s.f.line("UE_RUN DONE 0");
  await flush();
  assert.deepEqual(s.posts, ["LOADTIME page 1\nUE_RUN DONE 0\n"]);
});

test("a 404 stops forwarding for good", async () => {
  const s = forwarder([404]);
  s.f.line("UE_RUN ERROR {}");
  await flush();
  s.f.line("HARNESS EXIT 0");
  await flush();
  assert.equal(s.posts.length, 1);
});

test(`failed posts keep their lines and retry, up to ${String(MAX_FAILURES)} failures`, async () => {
  const s = forwarder([500, 500, 500]);
  s.f.line("UE_RUN ERROR {}");
  for (let i = 0; i < 4; i++) {
    await flush();
    s.fire();
  }
  await flush();
  assert.equal(s.posts.length, MAX_FAILURES);
  assert.ok(s.posts.every((p) => p === "UE_RUN ERROR {}\n"));
});

test("the keep-alive reconnects to the same server after a drop", () => {
  const opened: string[] = [];
  const sources: { s: EventSourceLike; fire: (d: string) => void }[] = [];
  keepSessionOpen((url) => {
    opened.push(url);
    let listener: (e: { data?: unknown }) => void = () => undefined;
    const s: EventSourceLike = {
      url,
      readyState: 0,
      onerror: null,
      addEventListener: (_t, l) => {
        listener = l;
      },
      close: () => undefined,
    };
    sources.push({ s, fire: (d) => listener({ data: d }) });
    return s;
  });
  sources[0]?.fire("server-7");
  sources[0]?.s.onerror?.();
  assert.deepEqual(opened, ["__ue/session", "__ue/session?server=server-7"]);
});
