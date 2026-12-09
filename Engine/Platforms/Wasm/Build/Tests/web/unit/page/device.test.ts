import { test } from "node:test";
import assert from "node:assert/strict";
import { describeDevice, type UaSources } from "../../../../Web/page/device.ts";
import { UA } from "./fixtures.ts";

interface Row {
  name: string;
  s: UaSources;
  browser: string;
  os: string;
  cls: string;
  formFactor: string;
  webkit?: [number, number] | null;
  chromium?: number;
}

const ROWS: Row[] = [
  {
    name: "Chrome on Windows",
    s: { userAgent: UA.chromeWin, maxTouchPoints: 0 },
    browser: "Chrome",
    os: "Windows",
    cls: "desktop",
    formFactor: "desktop",
    chromium: 140,
  },
  {
    name: "Edge",
    s: { userAgent: UA.edgeWin, maxTouchPoints: 0 },
    browser: "Edge",
    os: "Windows",
    cls: "desktop",
    formFactor: "desktop",
  },
  {
    name: "Firefox on Linux",
    s: { userAgent: UA.firefoxLinux, maxTouchPoints: 0 },
    browser: "Firefox",
    os: "Linux",
    cls: "desktop",
    formFactor: "desktop",
    chromium: 0,
  },
  {
    name: "Safari on a Mac",
    s: { userAgent: UA.safariMac, maxTouchPoints: 0 },
    browser: "Safari",
    os: "macOS",
    cls: "desktop",
    formFactor: "desktop",
    webkit: [26, 1],
  },
  {
    name: "an iPad asking for the desktop site",
    s: { userAgent: UA.safariMac, maxTouchPoints: 5 },
    browser: "Safari",
    os: "iOS",
    cls: "ios",
    formFactor: "tablet",
    webkit: [26, 1],
  },
  {
    name: "an iPhone",
    s: { userAgent: UA.iphone, maxTouchPoints: 5 },
    browser: "Safari",
    os: "iOS",
    cls: "ios",
    formFactor: "phone",
    webkit: [26, 0],
  },
  {
    name: "Chrome on iOS names no WebKit version",
    s: { userAgent: UA.chromeIos, maxTouchPoints: 5 },
    browser: "Safari",
    os: "iOS",
    cls: "ios",
    formFactor: "phone",
    webkit: null,
    chromium: 0,
  },
  {
    name: "an Android phone",
    s: { userAgent: UA.pixel, maxTouchPoints: 5 },
    browser: "Chrome",
    os: "Android",
    cls: "android",
    formFactor: "phone",
  },
  {
    name: "an Android tablet",
    s: { userAgent: UA.androidTablet, maxTouchPoints: 5 },
    browser: "Chrome",
    os: "Android",
    cls: "android",
    formFactor: "tablet",
  },
  {
    name: "a Chromium build by its brands",
    s: { userAgent: UA.chromeWin, maxTouchPoints: 0, brands: [{ brand: "Chromium", version: "140" }] },
    browser: "Chromium",
    os: "Windows",
    cls: "desktop",
    formFactor: "desktop",
  },
];

for (const row of ROWS) {
  test(`device: ${row.name}`, () => {
    const d = describeDevice(row.s);
    assert.deepEqual([d.browser, d.os, d.cls, d.formFactor], [row.browser, row.os, row.cls, row.formFactor]);
    if (row.webkit !== undefined) assert.deepEqual(d.webkit, row.webkit);
    if (row.chromium !== undefined) assert.equal(d.chromium, row.chromium);
  });
}

test("Linux means a Linux browser, not ChromeOS or Android", () => {
  assert.equal(describeDevice({ userAgent: UA.firefoxLinux, maxTouchPoints: 0 }).linux, true);
  assert.equal(describeDevice({ userAgent: UA.pixel, maxTouchPoints: 5 }).linux, false);
  assert.equal(describeDevice({ userAgent: UA.firefoxLinux, maxTouchPoints: 0, uaPlatform: "Chrome OS" }).linux, false);
});
