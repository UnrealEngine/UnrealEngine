import { test } from "node:test";
import assert from "node:assert/strict";
import {
  asMessage,
  Clients,
  inScopeFolder,
  mayClaim,
  newestLive,
  savedBinding,
} from "../../../Web/service-worker/clients.ts";
import {
  isolate,
  isolationRequested,
  needsIsolation,
  type IsolationFacts,
} from "../../../Web/service-worker/isolation.ts";
import { indexFiles } from "../../../Web/service-worker/manifest.ts";
import { SCOPE } from "./fakes.ts";

const H = "0".repeat(64);
const list = (url: string) => [{ url, size: 1, sha256: H, pieces: [H] }];

test("a Worker client is matched to the newest live page", () => {
  const bound = new Map([
    ["old", { list: [], files: new Map(), at: 1 }],
    ["new", { list: [], files: new Map(), at: 2 }],
    ["gone", { list: [], files: new Map(), at: 3 }],
  ]);
  assert.equal(newestLive(bound, new Set(["old", "new"])), "new");
  assert.equal(newestLive(bound, new Set()), undefined);
});

test("each page keeps its own build, and a Worker keeps the page it was matched to", () => {
  const clients = new Clients(SCOPE);
  clients.bind("a", { list: list("Game/one.pak"), at: 1 });
  clients.bind("b", { list: list("Game/two.pak"), at: 2 });
  assert.ok(clients.filesFor("a")?.has(`${SCOPE}Game/one.pak`));
  assert.ok(
    clients
      .matchWorker("worker-1", new Set(["a", "b"]))
      ?.has(`${SCOPE}Game/two.pak`),
  );
  clients.bind("c", { list: list("Game/three.pak"), at: 3 });
  assert.ok(clients.filesFor("worker-1")?.has(`${SCOPE}Game/two.pak`));
  assert.equal(clients.pageOf("worker-1"), "b");
});

test("only windows that spoke to the worker can stop a load; other clients never stop", () => {
  const clients = new Clients(SCOPE);
  clients.sawWindow("page-1");
  assert.equal(clients.wanterOf("page-1"), "page-1");
  assert.equal(clients.wanterOf("worker-1"), "");
});

test("a saved binding read back from the cache is checked", () => {
  assert.deepEqual(savedBinding({ list: list("a"), at: 5 }), {
    list: list("a"),
    at: 5,
  });
  assert.equal(savedBinding({ list: [{ url: "a" }], at: 5 }), undefined);
  assert.equal(savedBinding(undefined), undefined);
});

test("gone pages lose their binding", () => {
  const clients = new Clients(SCOPE);
  clients.bind("a", { list: list("a"), at: 1 });
  clients.bind("b", { list: list("b"), at: 1 });
  assert.deepEqual(clients.dropGone(new Set(["b"])), ["a"]);
  assert.equal(clients.boundLists().length, 1);
});

const CLAIMS: [string, string[], boolean][] = [
  ["no bypassing page", [`${SCOPE}index.html`], true],
  ["a ?sw=0 page in scope", [`${SCOPE}index.html?sw=0`], false],
  [
    "a ?sw=0 page of another stage",
    ["https://game.test/other/index.html?sw=0"],
    true,
  ],
];

for (const [name, urls, expected] of CLAIMS) {
  test(`claim: ${name}`, () => {
    assert.equal(
      mayClaim(
        urls.map((url) => ({ url })),
        SCOPE,
      ),
      expected,
    );
  });
}

test("`off` counts only from the worker's own folder", () => {
  assert.equal(inScopeFolder(`${SCOPE}index.html`, SCOPE), true);
  assert.equal(inScopeFolder(`${SCOPE}deeper/index.html`, SCOPE), false);
});

test("only shared/messages.ts message types are accepted", () => {
  assert.deepEqual(asMessage({ type: "claim" }), { type: "claim" });
  assert.equal(asMessage({ type: "prefetch-file", url: "x" }), undefined);
  assert.equal(asMessage(null), undefined);
});

test("isolation is asked for by the registration URL", () => {
  assert.equal(isolationRequested(`${SCOPE}sw.js?isolate=1`), true);
  assert.equal(isolationRequested(`${SCOPE}sw.js`), false);
});

const ISOLATION: [string, IsolationFacts, boolean][] = [
  [
    "the game page",
    { url: SCOPE, mode: "navigate", destination: "document" },
    true,
  ],
  [
    "the game page by name",
    { url: `${SCOPE}index.html`, mode: "navigate", destination: "document" },
    true,
  ],
  [
    "another page in scope",
    { url: `${SCOPE}docs/`, mode: "navigate", destination: "document" },
    false,
  ],
  [
    "a same-origin Worker script",
    { url: `${SCOPE}a.js`, mode: "same-origin", destination: "worker" },
    true,
  ],
  [
    "a plain script",
    { url: `${SCOPE}a.js`, mode: "no-cors", destination: "script" },
    false,
  ],
  [
    "a cross-origin Worker script",
    { url: "https://cdn.test/a.js", mode: "cors", destination: "worker" },
    false,
  ],
];

for (const [name, request, expected] of ISOLATION) {
  test(`isolation: ${name}`, () => {
    assert.equal(needsIsolation(request, SCOPE), expected);
  });
}

test("isolation adds COOP, COEP and CORP and keeps the body", async () => {
  const response = isolate(
    new Response("page", { headers: { "Content-Type": "text/html" } }),
  );
  assert.equal(
    response.headers.get("Cross-Origin-Opener-Policy"),
    "same-origin",
  );
  assert.equal(
    response.headers.get("Cross-Origin-Embedder-Policy"),
    "require-corp",
  );
  assert.equal(
    response.headers.get("Cross-Origin-Resource-Policy"),
    "cross-origin",
  );
  assert.equal(await response.text(), "page");
});

test("files index by the scope they are listed under", () => {
  assert.ok(indexFiles(list("Game/a.pak"), SCOPE).has(`${SCOPE}Game/a.pak`));
});
