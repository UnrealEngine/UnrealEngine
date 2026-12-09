// Which browser, operating system and kind of device the page runs on, worked out once from the user agent.

export type Os = "Windows" | "Android" | "iOS" | "macOS" | "ChromeOS" | "Linux" | "unknown";
export type DeviceClass = "ios" | "android" | "desktop";
export type FormFactor = "phone" | "tablet" | "desktop";

export interface UaSources {
  readonly userAgent: string;
  readonly maxTouchPoints: number;
  /** navigator.userAgentData, where the browser has it. */
  readonly brands?: readonly { readonly brand: string; readonly version: string }[];
  readonly uaMobile?: boolean;
  readonly uaPlatform?: string;
}

export interface Device {
  readonly browser: string;
  readonly version: number;
  readonly os: Os;
  readonly cls: DeviceClass;
  readonly formFactor: FormFactor;
  readonly mobile: boolean;
  /** Safari's (or any iOS browser's) WebKit version as [major, minor], or null when the user agent does not say. */
  readonly webkit: readonly [number, number] | null;
  /** The Chromium engine version (0 when the browser is not Chromium-based). */
  readonly chromium: number;
  /** True when the browser runs on Linux (not ChromeOS or Android). */
  readonly linux: boolean;
  readonly userAgent: string;
}

interface BrowserRow {
  readonly name: string;
  readonly ua: RegExp;
  readonly brand?: string;
}

/** First match wins. Each row names the browser from its user-agent token or its userAgentData brand. Every iOS
 *  browser is WebKit underneath, so its own token (CriOS, FxiOS) is not read and it counts as Safari. */
const BROWSERS: readonly BrowserRow[] = [
  { name: "Firefox", ua: /Firefox\/(\d+)/ },
  { name: "Samsung Internet", ua: /SamsungBrowser\/(\d+)/, brand: "Samsung Internet" },
  { name: "Edge", ua: /EdgA?\/(\d+)/, brand: "Microsoft Edge" },
  { name: "Opera", ua: /OPR\/(\d+)/, brand: "Opera" },
  { name: "Android WebView", ua: /; wv\).*Chrome\/(\d+)/, brand: "Android WebView" },
  { name: "Chrome", ua: /Chrome\/(\d+)/, brand: "Google Chrome" },
  { name: "Safari", ua: /(?:Version\/(\d+)[^]*)?Safari\// },
];

/** An iPad asks for the desktop site by default and then names itself a Mac; its touch points give it away. */
const isIpadAsMac = (s: UaSources): boolean => /Macintosh/.test(s.userAgent) && s.maxTouchPoints > 1;
const isAppleTouch = (s: UaSources): boolean => /iPhone|iPad|iPod/.test(s.userAgent) || isIpadAsMac(s);

const OSES: readonly (readonly [Os, (s: UaSources) => boolean])[] = [
  ["Windows", (s) => /Windows/.test(s.userAgent)],
  ["Android", (s) => /Android/.test(s.userAgent) || s.uaPlatform === "Android"],
  ["iOS", isAppleTouch],
  ["macOS", (s) => /Mac OS X/.test(s.userAgent)],
  ["ChromeOS", (s) => /CrOS/.test(s.userAgent)],
  ["Linux", (s) => /Linux/.test(s.userAgent)],
];

const CLASSES: Partial<Record<Os, DeviceClass>> = { iOS: "ios", Android: "android" };

export function describeDevice(s: UaSources): Device {
  const os = OSES.find(([, test]) => test(s))?.[0] ?? "unknown";
  const { name, version } = browserOf(s);
  const formFactor = formFactorOf(s, os);
  return {
    browser: name,
    version,
    os,
    cls: CLASSES[os] ?? "desktop",
    formFactor,
    mobile: formFactor !== "desktop",
    webkit: os === "iOS" || name === "Safari" ? webkitOf(s.userAgent) : null,
    chromium: chromiumOf(s.userAgent, os, name),
    linux: os === "Linux" && [undefined, "", "Linux"].includes(s.uaPlatform),
    userAgent: s.userAgent,
  };
}

function chromiumOf(ua: string, os: Os, name: string): number {
  if (os === "iOS" || name === "Firefox" || name === "Safari") return 0;
  return Number(/Chrome\/(\d+)/.exec(ua)?.[1] ?? 0);
}

function browserOf(s: UaSources): { name: string; version: number } {
  const brands = s.brands ?? [];
  for (const row of BROWSERS) {
    const brand = brands.find((b) => b.brand === row.brand);
    const match = row.ua.exec(s.userAgent);
    if (brand || match)
      return { name: chromiumOrName(row.name, !brand, brands), version: Number(brand?.version ?? match?.[1]) || 0 };
  }
  return { name: "unknown", version: 0 };
}

/** A Chromium build names itself Chrome in its user agent; its brands tell. */
const chromiumOrName = (name: string, noBrand: boolean, brands: readonly { brand: string }[]): string =>
  name === "Chrome" && noBrand && brands.some((b) => b.brand === "Chromium") ? "Chromium" : name;

function formFactorOf(s: UaSources, os: Os): FormFactor {
  if (os === "Android") return /Mobile/.test(s.userAgent) || s.uaMobile === true ? "phone" : "tablet";
  if (os === "iOS") return /iPad/.test(s.userAgent) || isIpadAsMac(s) ? "tablet" : "phone";
  return s.uaMobile === true || /Mobile/.test(s.userAgent) ? "tablet" : "desktop";
}

/** Safari's Version/ token, else the iOS version (which iOS 18 on froze in the user agent, so only older ones count). */
function webkitOf(ua: string): readonly [number, number] | null {
  const version = /Version\/(\d+)(?:\.(\d+))?/.exec(ua);
  if (version) return [Number(version[1]), Number(version[2] ?? 0)];
  const ios = /OS (\d+)_(\d+)/.exec(ua);
  return ios && Number(ios[1]) < 18 ? [Number(ios[1]), Number(ios[2])] : null;
}
