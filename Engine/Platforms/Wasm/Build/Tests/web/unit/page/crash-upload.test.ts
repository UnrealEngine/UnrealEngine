import { test } from "node:test";
import assert from "node:assert/strict";
import { inflateSync } from "node:zlib";
import {
  crashBinaries,
  crashContainer,
  crashEndpoint,
  crashJson,
  crcTarget,
  endpointForLog,
  logToken,
  noReportBecause,
  sendsEnsures,
  zlibStored,
  type ReportPolicy,
} from "../../../../Web/page/crash-upload.ts";

const ENDPOINTS: [string, string][] = [
  ["https://crash.example.com/submit", "https://crash.example.com/submit"],
  ["http://crash.example.com/submit", ""],
  ["http://localhost/x", "http://localhost/x"],
  ["http://127.0.0.1:8080", "http://127.0.0.1:8080"],
  ["http://localhost.evil.com/", ""],
  ["", ""],
];
for (const [url, kept] of ENDPOINTS) {
  test(`endpoint ${url || "(none)"} is ${kept ? "used" : "never used"}`, () => {
    assert.equal(crashEndpoint(url), kept);
  });
}

const policy: ReportPolicy = {
  endpoint: "https://c.example.com/",
  consent: "ask",
  reportOutOfMemory: false,
  reportEnsures: false,
};
const NO_REPORT: [string, Partial<ReportPolicy>, string, string[], number, string | null][] = [
  ["a stop with an endpoint", {}, "abort", [], 0, null],
  ["no endpoint", { endpoint: "" }, "abort", [], 0, "no endpoint"],
  ["out of memory by default", {}, "out-of-memory", [], 0, "out of memory (ue-crash-oom 0)"],
  ["out of memory when asked", { reportOutOfMemory: true }, "out-of-memory", [], 0, null],
  ["no graphics device", {}, "no-gpu-device", [], 0, "no graphics device"],
  ["-nocrashreports on the command line", {}, "abort", ["-NoCrashReports"], 0, "-nocrashreports"],
  ["-nocrashreports in the engine's block", {}, "abort", [], 1, "-nocrashreports"],
];
for (const [name, change, kind, args, flags, why] of NO_REPORT) {
  test(`report: ${name}`, () => {
    assert.equal(noReportBecause({ ...policy, ...change }, kind, args, flags), why);
  });
}

test("ensures are sent only with consent always and the ensure setting", () => {
  assert.equal(sendsEnsures({ ...policy, reportEnsures: true }), false);
  assert.equal(sendsEnsures({ ...policy, reportEnsures: true, consent: "always" }), true);
});

test("the CR1 container holds the folder and each file, and its size field is its length", () => {
  const files = [{ name: "CrashContext.runtime-xml", data: new TextEncoder().encode("<x/>") }];
  const box = crashContainer("UECC-Wasm-AB_0000", files);
  assert.deepEqual([...box.slice(0, 3)], [67, 82, 49]);
  const view = new DataView(box.buffer);
  assert.equal(view.getInt32(3, true), 260);
  assert.equal(view.getInt32(3 + 4 + 260 + 4 + 260, true), box.length);
});

test("the stored zlib stream inflates back to its bytes", () => {
  const bytes = new Uint8Array(70000).map((_, i) => i % 251);
  assert.deepEqual(new Uint8Array(inflateSync(zlibStored(bytes))), bytes);
});

test("the CRC upload carries the DataRouter query and never the endpoint's hash", () => {
  const target = new URL(
    crcTarget(
      "https://c.example.com/submit#x",
      "<EngineVersion>5.9.0</EngineVersion><IsInternalBuild>true</IsInternalBuild>",
    ),
  );
  assert.equal(target.hash, "");
  assert.deepEqual(Object.fromEntries(target.searchParams), {
    AppID: "CrashReporter",
    AppVersion: "5.9.0",
    AppEnvironment: "Dev",
    UploadType: "crashreports",
    UserID: "||",
  });
  assert.equal(new URL(crcTarget("https://c.example.com/", "")).searchParams.get("AppVersion"), "Wasm-unknown");
});

test("the JSON report names each binary with its sha256", () => {
  const sha = "a".repeat(64);
  const bins = crashBinaries(
    [{ url: "Lyra/Binaries/Wasm/LyraGame.js", sha256: sha }, { url: "Lyra/Binaries/Wasm/LyraGame.wasm" }],
    "LyraGame",
  );
  assert.deepEqual([bins.module, bins.symbols], ["LyraGame.wasm", "LyraGame.js.symbols"]);
  const json = crashJson("abort", "<CrashType>Crash</CrashType>", "Lyra", bins);
  assert.deepEqual(json.files, [{ url: "LyraGame.js", sha256: sha }, { url: "LyraGame.wasm" }]);
  assert.equal(json.version, 3);
});

test("log lines show no query, key or user id", () => {
  assert.equal(endpointForLog("https://c.example.com/submit?key=abc&UserID=||"), "https://c.example.com/submit");
  assert.equal(logToken("id=1&key=2"), "id1key2");
  assert.equal(logToken(null), "none");
});
