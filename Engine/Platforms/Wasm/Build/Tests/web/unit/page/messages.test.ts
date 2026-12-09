import { test } from "node:test";
import assert from "node:assert/strict";
import { describeDevice } from "../../../../Web/page/device.ts";
import {
  browserAdvice,
  checkMessage,
  fileProblemText,
  fill,
  gpuMessage,
  noAdapterMessage,
  pipelineStop,
  stopTitle,
  type Words,
} from "../../../../Web/page/messages.ts";
import { UA } from "./fixtures.ts";

const words = (ua: string, change: Partial<Words> = {}): Words => ({
  t: (s) => s,
  device: describeDevice({ userAgent: ua, maxTouchPoints: ua === UA.iphone ? 5 : 0 }),
  game: "Lyra",
  nativeBuild: "",
  swIsolation: false,
  frame: { framed: false, parent: "" },
  project: "MyGame",
  folder: "Wasm",
  ...change,
});

test("fill keeps a $ in a value literal", () => {
  assert.equal(fill("a %s b %s", "$&", 2), "a $& b 2");
});

test("the file:// message names the .bat and the quoted .sh for the folder", () => {
  assert.match(checkMessage("served", words(UA.chromeWin)), /Run Play_MyGame\.bat .*sh play-mygame\.sh\)/);
  assert.match(
    checkMessage("served", words(UA.chromeWin, { folder: "Jam Build" })),
    /Play_MyGame_Jam Build\.bat .*sh 'play-mygame_Jam Build\.sh'/,
  );
});

test("the isolation message names the headers, the host option and the fallback, or the frame's parent", () => {
  const plain = checkMessage("cross_origin_isolated", words(UA.chromeWin));
  assert.match(plain, /Cross-Origin-Opener-Policy: same-origin/);
  assert.match(plain, /itch\.io/);
  assert.match(plain, /Inject isolation headers/);
  assert.doesNotMatch(
    checkMessage("cross_origin_isolated", words(UA.chromeWin, { swIsolation: true })),
    /Inject isolation headers/,
  );
  assert.match(
    checkMessage(
      "cross_origin_isolated",
      words(UA.chromeWin, { frame: { framed: true, parent: "https://itch.zone" } }),
    ),
    /in a frame on https:\/\/itch\.zone/,
  );
});

test("Memory64 on iOS says the build cannot run on iPhone and iPad", () => {
  assert.match(checkMessage("memory64", words(UA.iphone)), /cannot run on iPhone and iPad/);
});

test("an old Chromium names its version and the floor", () => {
  assert.match(
    checkMessage("chromium_version", words(UA.oldChrome)),
    /Chromium 120; the game needs 133 or later\)\. Update Chrome/,
  );
});

test("the other-browser advice: none for Chrome or a Chromium build, the project's own, and 'none' removes it", () => {
  assert.equal(browserAdvice(words(UA.chromeWin), ""), null);
  const chromium = describeDevice({
    userAgent: UA.chromeWin,
    maxTouchPoints: 0,
    brands: [{ brand: "Chromium", version: "158" }],
  });
  assert.equal(chromium.browser, "Chromium");
  assert.equal(browserAdvice(words(UA.chromeWin, { device: chromium }), ""), null);
  assert.match(browserAdvice(words(UA.firefoxLinux), "") ?? "", /^Lyra plays much better in Chrome/);
  assert.match(browserAdvice(words(UA.edgeWin), "") ?? "", /^Lyra plays best in Chrome/);
  assert.equal(browserAdvice(words(UA.edgeWin), "Play it in Edge!"), "Play it in Edge!");
  assert.equal(browserAdvice(words(UA.edgeWin), "none"), null);
  assert.equal(browserAdvice(words(UA.safariMac), ""), null);
});

test("no adapter: software rendering says acceleration is off and gives the browser's steps", () => {
  const m = noAdapterMessage("software", "SwiftShader", words(UA.chromeWin));
  assert.match(m, /hardware acceleration is off: .*SwiftShader.*To turn it on in Chrome: .*\(see chrome:\/\/gpu\)/);
  assert.match(noAdapterMessage("unknown", "", words(UA.edgeWin)), /edge:\/\/gpu/);
});

test("the stop's headline names the game and the cause", () => {
  assert.equal(stopTitle("gpu", "software", words(UA.chromeWin)), "Lyra needs the browser's hardware acceleration");
  assert.equal(stopTitle("site", null, words(UA.chromeWin, { game: "" })), "The game can't run on this site");
});

test("a frame-critical failure on an older iOS names the update, not the GPU", () => {
  assert.deepEqual(pipelineStop(words(UA.iphone), "GPU scene culling", "InstanceCull").stop, "browser");
  assert.match(
    pipelineStop(words(UA.iphone), "GPU scene culling", "InstanceCull").message,
    /iOS 26 could not build .* iOS 27 fixed/,
  );
  assert.equal(pipelineStop(words(UA.chromeWin), "the light grid", "LightGrid").stop, "gpu");
});

test("a cut-short file reads its bytes, a missing one its status", () => {
  assert.match(
    fileProblemText([{ path: "a", status: 206, expected: 10, got: 4 }], (s) => s),
    /a \(4 of 10 bytes\)/,
  );
  assert.match(
    fileProblemText([{ path: "a", status: 404, expected: 10, got: -1 }], (s) => s),
    /a \(HTTP 404\)/,
  );
});

test("a phone without BC says which phones have it", () => {
  assert.match(
    gpuMessage({ id: "no-bc", handheld: true, hasAstc: true }, words(UA.iphone)),
    /This phone's GPU .* It has ASTC.*iPhone 15 Pro/,
  );
});
