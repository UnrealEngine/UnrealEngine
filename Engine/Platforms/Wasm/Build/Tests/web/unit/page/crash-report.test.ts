import { test } from "node:test";
import assert from "node:assert/strict";
import { createHash } from "node:crypto";
import {
  CrashReporter,
  STACK_BYTES,
  trimStack,
  type CrashBlock,
  type CrashHost,
} from "../../../../Web/page/crash-report.ts";
import { xmlField } from "../../../../Web/page/crash-context.ts";

function fakeHost(block: CrashBlock | null, statuses: number[] = [200]) {
  let now = 0;
  const posts: { url: string; body: Uint8Array }[] = [];
  const lines: string[] = [];
  const host: CrashHost = {
    readBlock: () => block,
    now: () => now,
    after: async (ms) => {
      now += ms;
    },
    random: (n) => new Uint8Array(n).fill(0xab),
    sha1: async (bytes) => createHash("sha1").update(bytes).digest("hex"),
    deflate: async () => null,
    post: async (url, _type, body) => {
      posts.push({ url, body });
      return { status: statuses.shift() ?? 200, requestId: "req-1" };
    },
    log: (l) => lines.push(l),
  };
  return { host, posts, lines };
}

const facts = (endpoint = "https://c.example.com/submit", format: "json" | "crc" = "json") => ({
  policy: { endpoint, consent: "ask" as const, reportOutOfMemory: false, reportEnsures: false },
  format,
  project: "Lyra",
  game: "LyraGame",
  browser: "Chrome 140 Windows",
  binaries: () => [{ url: "Lyra/Binaries/Wasm/LyraGame.wasm", sha256: "b".repeat(64) }],
  args: () => [] as string[],
});

const decode = (body: Uint8Array) =>
  JSON.parse(new TextDecoder().decode(body)) as { context: string; crash_type: string; error_message: string };

test("a trap with no engine context gets a page-written Crash context with its portable stack", async () => {
  const { host } = fakeHost(null);
  const r = new CrashReporter(host, facts());
  r.noteStack("RuntimeError: unreachable\n at LyraGame.wasm:wasm-function[3]:0x2a", "main");
  const built = await r.build("abort", "RuntimeError: unreachable");
  assert.ok(built);
  const json = decode(built.body);
  assert.equal(json.crash_type, "Crash");
  assert.equal(json.error_message, "RuntimeError: unreachable");
  assert.equal(xmlField(json.context, "Wasm.JsThread"), "main");
  assert.match(json.context, /LyraGame\.wasm {2}0x0{16} \+ 2a/);
  assert.equal(xmlField(json.context, "PCallStackHash").length, 40);
});

test("one report per page load: a second stop gets the first one's", async () => {
  const { host } = fakeHost(null);
  const r = new CrashReporter(host, facts());
  assert.equal(r.build("abort", "a"), r.build("page", "b"));
});

test("the engine's own context is used when it finished writing it", async () => {
  const context =
    "<FGenericCrashContext><RuntimeProperties><CrashType>Assert</CrashType><CommandLine>-x</CommandLine></RuntimeProperties><PlatformProperties></PlatformProperties></FGenericCrashContext>";
  const { host } = fakeHost({ state: 2, flags: 0, context, session: "", started: 0 });
  const built = await new CrashReporter(host, facts()).build("abort", "x");
  const xml = decode(built?.body ?? new Uint8Array()).context;
  assert.equal(xmlField(xml, "CrashType"), "Assert");
  assert.equal(xmlField(xml, "Wasm.ContextSource"), "engine");
  assert.equal(xmlField(xml, "CommandLine"), "");
});

test("no endpoint builds nothing and sends nothing", async () => {
  const { host, posts } = fakeHost(null);
  assert.equal(await new CrashReporter(host, facts("")).build("abort", "x"), null);
  assert.equal(posts.length, 0);
});

test("a refused upload throws, and a retry sends the same bytes", async () => {
  const { host, posts, lines } = fakeHost(null, [500, 200]);
  const r = new CrashReporter(host, facts());
  const built = await r.build("abort", "x");
  assert.ok(built);
  await assert.rejects(r.send(built), /HTTP 500/);
  await r.send(built);
  assert.deepEqual(posts[0]?.body, posts[1]?.body);
  assert.match(
    lines.find((l) => l.startsWith("PAGE CRASH_REPORT sent")) ?? "",
    /CrashGUID UECC-Wasm-[0-9A-F]{32}_0000, endpoint https:\/\/c\.example\.com\/submit, request id req-1$/,
  );
});

test("the CRC format posts a zlib CR1 container to the DataRouter query", async () => {
  const { host } = fakeHost(null);
  const built = await new CrashReporter(host, facts("https://c.example.com/submit", "crc")).build("abort", "x");
  assert.equal(built?.type, "application/octet-stream");
  assert.match(built?.target ?? "", /AppID=CrashReporter/);
  assert.deepEqual([...(built?.body.slice(0, 2) ?? [])], [0x78, 0x01]);
});

const FRAMES = "\n    at Game.wasm.Tick (wasm://wasm/Game.wasm:wasm-function[12]:0x40)".repeat(40);

test("crash stack: a short stack is kept whole", () => {
  const stack = "RuntimeError: unreachable" + FRAMES;
  assert.equal(trimStack(stack, 25), stack);
});

test("crash stack: a long message keeps its head and then the frames", () => {
  const message = "Assertion failed: " + "x".repeat(40_000);
  const trimmed = trimStack(message + FRAMES, message.length);
  assert.ok(trimmed.length <= STACK_BYTES);
  assert.ok(trimmed.startsWith("Assertion failed: xxxx"));
  assert.ok(trimmed.endsWith(FRAMES));
});

test("crash stack: a frame-shaped line inside the message is not taken for the frames", () => {
  const message = "Error: " + "y".repeat(5_000) + "\n    at fake" + "z".repeat(40_000);
  const trimmed = trimStack(message + FRAMES, message.length);
  assert.ok(trimmed.endsWith(FRAMES));
  assert.ok(!trimmed.includes("at fake"));
});

test("crash stack: a long stack without frames is cut at the limit", () => {
  assert.equal(trimStack("q".repeat(STACK_BYTES + 10), 0).length, STACK_BYTES);
});
