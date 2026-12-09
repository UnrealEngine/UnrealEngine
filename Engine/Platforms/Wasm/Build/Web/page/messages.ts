// Every sentence a player reads, keyed by the reason the page found. Each fixed sentence goes through the translation
// table as a whole (strings.ts); names and numbers are put in after.
import type { StringTable } from "../strings.ts";
import type { CheckId, StopKind } from "./capabilities.ts";
import { MIN_CHROMIUM } from "./capabilities.ts";
import type { Device } from "./device.ts";
import type { GpuProblem, Rendering, WarningId } from "./gpu.ts";
import type { ErrorKind, FileProblem } from "./stop.ts";
import { APPLE_SHADER_FIXES } from "./gpu-recovery.ts";

export type Translate = (text: string) => string;

/** The browser's language as lookup order: the full tag first ("fr-CA"), then its language ("fr"). */
export const languagesOf = (language: string): string[] => {
  const tag = (language || "en").toLowerCase();
  return [tag, tag.split("-")[0] ?? tag];
};

export function makeTranslate(languages: readonly string[], table: StringTable): Translate {
  return (text) => {
    for (const language of languages) {
      const found = table[language]?.[text];
      if (found) return found;
    }
    return text;
  };
}

/** Fills each %s in order; a $ in a value stays literal. */
export const fill = (template: string, ...values: readonly (string | number)[]): string => {
  let i = 0;
  return template.replace(/%s/g, () => String(values[i++] ?? ""));
};

export interface Words {
  readonly t: Translate;
  readonly device: Device;
  readonly game: string;
  readonly nativeBuild: string;
  readonly swIsolation: boolean;
  /** The page runs in a frame (and on which site, when the browser says). */
  readonly frame: { readonly framed: boolean; readonly parent: string };
  /** For the file:// message: the project and the stage folder's name. */
  readonly project: string;
  readonly folder: string;
}

const HOSTING_HELP = 'Hosting help: Engine/Platforms/Wasm/Docs/Deploy.md, "Cross-origin isolation by host".';
const ISOLATION_HEADERS = "Cross-Origin-Opener-Policy: same-origin and Cross-Origin-Embedder-Policy: require-corp";
const HOST_OPTION =
  "turn on the host's cross-origin isolation option (on itch.io: Edit game > Embed options > SharedArrayBuffer support)";

/** The line that tells a player what to do about this browser. */
function browserHint(w: Words): string {
  const d = w.device;
  if (d.os === "iOS")
    return w.t(
      "This build cannot run on iPhone and iPad: it needs 64-bit WebAssembly memory (Memory64). Try it on a computer.",
    );
  if (d.browser === "Safari")
    return w.t(
      "Safari cannot run this build yet: it has no 64-bit WebAssembly memory (Memory64). Try it in Chrome on a desktop.",
    );
  return w.t(d.browser === "Chrome" ? "Update Chrome to the current version." : "Try it in Chrome.");
}

const withHint = (w: Words, text: string): string => w.t(text) + " " + browserHint(w);

const linuxAdvice = (w: Words): string =>
  w.t(
    'Chrome on Linux keeps WebGPU off. To play here, open chrome://flags, set "Vulkan" (#enable-vulkan) to Enabled and "Choose ANGLE graphics backend" (#use-angle) to Vulkan, restart the browser and reload this page (on a Steam Deck, in Desktop Mode).',
  ) +
  " " +
  (w.nativeBuild
    ? fill(w.t("On Linux and the Steam Deck the native Windows build runs better, through Proton: %s."), w.nativeBuild)
    : w.t("On Linux and the Steam Deck the native Windows build runs better, through Proton."));

function isolationMessage(w: Words): string {
  if (w.frame.framed) {
    return (
      fill(
        w.t(
          "The game runs in a frame%s, and the browser isolates a frame only when the page around it is cross-origin isolated too, so the game cannot start its threads (SharedArrayBuffer).",
        ),
        w.frame.parent ? " on " + w.frame.parent : "",
      ) +
      " " +
      fill(
        w.t('To fix it, %s, or send %s with both pages and add allow="cross-origin-isolated" to the iframe.'),
        w.t(HOST_OPTION),
        ISOLATION_HEADERS,
      ) +
      " " +
      HOSTING_HELP
    );
  }
  const fallback = w.swIsolation
    ? ""
    : " " +
      w.t(
        "A host that offers neither: turn on Inject isolation headers (Project Settings > Platforms > Wasm), and the page's service worker adds them.",
      );
  return (
    w.t("The page is not cross-origin isolated, so the game cannot start its threads (SharedArrayBuffer).") +
    " " +
    fill(
      w.t("To fix it, send %s with the page from the server (nginx, Apache, Cloudflare Pages' _headers, ...), or %s."),
      ISOLATION_HEADERS,
      w.t(HOST_OPTION),
    ) +
    fallback +
    " " +
    HOSTING_HELP
  );
}

/** play-<project>[_folder].sh, quoted for the shell when it needs it. */
function diskMessage(w: Words): string {
  const project = w.project || "<Project>";
  const suffix = w.folder && !/^Wasm(?:Client)?$/i.test(w.folder) ? "_" + w.folder : "";
  const script = `play-${project.toLowerCase()}${suffix}.sh`;
  const shell = /^[A-Za-z0-9._-]+$/.test(script) ? script : "'" + script.replace(/'/g, "'\\''") + "'";
  return fill(
    w.t(
      "This page must be served over http(s): opening index.html from disk (file://) does not work. Run %s next to the game's folder (on Mac or Linux: sh %s), or serve the folder that holds index.html with serve.py (python serve.py --root <that folder>), and open the address it prints.",
    ),
    `Play_${project}${suffix}.bat`,
    shell,
  );
}

function webgpuMessage(w: Words): string {
  const d = w.device;
  if (d.os === "Android" && d.browser === "Firefox")
    return w.t("Firefox for Android has no WebGPU, which the game draws with. Try it in Chrome.");
  if (d.os === "Android") return androidNoWebGpu(w);
  if (d.browser === "Firefox")
    return w.t(
      "WebGPU is off in this Firefox. Firefox has it on Windows from version 141; elsewhere, try it in Chrome.",
    );
  if (d.linux) return w.t("WebGPU is off in this browser.") + " " + linuxAdvice(w);
  return withHint(w, "This browser has no WebGPU.");
}

const handheld = (d: Device): string => (d.formFactor === "tablet" ? "tablet" : "phone");

function androidNoWebGpu(w: Words): string {
  const what = handheld(w.device);
  if (!/^(Chrome|Chromium)$/.test(w.device.browser))
    return fill(w.t("This browser gives the page no WebGPU on this %s. Try it in Chrome."), what);
  if (w.device.version && w.device.version < 121)
    return fill(
      w.t("WebGPU on Android needs Chrome 121 or newer; this is Chrome %s. Update Chrome."),
      w.device.version,
    );
  return fill(
    w.t(
      "Chrome on this %s gives the page no WebGPU. Chrome turns it on from version 121 on Android 12 or newer for Qualcomm Adreno and Arm Mali GPUs and for some others on newer Android versions, and keeps it off for the rest (see chrome://gpu).",
    ),
    what,
  );
}

const CHECK_MESSAGES: Readonly<Record<CheckId, (w: Words) => string>> = {
  served: diskMessage,
  secure_context: (w) =>
    w.t("Open the game over https or from localhost: browsers turn off WebGPU and shared memory on plain http pages."),
  webassembly: (w) => withHint(w, "This browser has no WebAssembly."),
  memory64: (w) =>
    w.device.os === "iOS" || w.device.browser === "Safari"
      ? browserHint(w)
      : withHint(w, "This browser has no 64-bit WebAssembly memory (Memory64)."),
  threads: (w) => withHint(w, "This browser cannot share WebAssembly memory between threads."),
  simd: (w) => withHint(w, "This browser has no WebAssembly SIMD."),
  cross_origin_isolated: isolationMessage,
  webgpu: webgpuMessage,
  mobile: (w) => w.t("This game needs a desktop or laptop computer: phones and tablets are not supported."),
  chromium_version: (w) =>
    fill(
      w.t("This browser is too old for the game (its engine is Chromium %s; the game needs %s or later)."),
      w.device.chromium,
      MIN_CHROMIUM,
    ) +
    " " +
    (w.device.browser === "Chrome"
      ? w.t("Update Chrome to the current version.")
      : fill(
          w.t("Update %s, or try it in Chrome."),
          w.device.browser === "Chromium" ? "this browser" : w.device.browser,
        )),
};

export const checkMessage = (id: CheckId, w: Words): string => CHECK_MESSAGES[id](w);

const APPLE_BC_DEVICES = "iPhones from the iPhone 15 Pro on, and iPads with an M-series or A17 Pro chip, have it.";

export function gpuMessage(p: GpuProblem, w: Words): string {
  switch (p.id) {
    case "no-bc":
      if (!p.handheld)
        return w.t(
          "This GPU has no BC texture compression in WebGPU, which the game's textures use. Use a desktop or laptop with an NVIDIA, AMD, Intel or Apple silicon GPU.",
        );
      return (
        fill(
          w.t("This %s's GPU has no BC texture compression in WebGPU, which this build's textures use."),
          handheld(w.device),
        ) +
        (p.hasAstc ? " " + w.t("It has ASTC, which a build cooked with ASTC textures can use.") : "") +
        (w.device.os === "iOS" ? " " + w.t(APPLE_BC_DEVICES) : "")
      );
    case "missing-formats":
      return fill(w.t("This GPU lacks WebGPU features the game's textures need (%s)."), p.missing.join(", "));
    case "short-limits":
      return fill(
        w.t(
          "This GPU's WebGPU limits are below what the game's shaders need (%s). A newer browser or GPU driver may report higher limits.",
        ),
        p.short.map(([k, has, need]) => `${k} ${String(has)}, needs ${String(need)}`).join("; "),
      );
    case "phone-build":
      return fill(
        w.t(
          "This page hosts the phone build of the game (ASTC textures), and this GPU lacks the ASTC texture features it needs in WebGPU (%s). Desktop browsers need the build with BC textures, which this GPU supports.",
        ),
        p.missing.join(", "),
      );
  }
}

/**
 * A pipeline no frame can draw without failed on the tier with no fallback. On Apple's WebKit before its shader fixes
 * (or an iOS version the user agent hides) an update is the fix, not another GPU.
 */
export function pipelineStop(w: Words, what: string, entry: string): { message: string; stop: StopKind } {
  const d = w.device;
  if (!beforeAppleShaderFixes(d))
    return {
      message: fill(w.t("This GPU can't run %s: it could not build %s (%s)."), w.game || "the game", what, entry),
      stop: "gpu",
    };
  const system = d.os === "iOS" ? (d.formFactor === "tablet" ? "iPadOS" : "iOS") : "Safari";
  const where = d.os === "iOS" ? "Settings > General > Software Update" : "System Settings > General > Software Update";
  const message = fill(
    w.t("%s could not build %s (%s). %s %s fixed shader bugs that can cause this: update it in %s."),
    d.webkit ? `${system} ${String(d.webkit[0])}` : `This ${d.formFactor === "tablet" ? "iPad" : "iPhone"}`,
    what,
    entry,
    system,
    APPLE_SHADER_FIXES,
    where,
  );
  return { message, stop: "browser" };
}

function beforeAppleShaderFixes(d: Device): boolean {
  const apple = d.os === "iOS" || (d.browser === "Safari" && d.os === "macOS");
  return apple && (d.webkit === null ? d.os === "iOS" : d.webkit[0] < APPLE_SHADER_FIXES);
}

/** How to turn hardware acceleration on, per browser. */
const ACCELERATION_STEPS: Readonly<Record<string, string>> = {
  Firefox:
    'To turn it on in Firefox: Settings > General > Performance, clear "Use recommended performance settings", tick "Use hardware acceleration when available", then restart Firefox.',
  Edge: 'To turn it on in Edge: Settings > System and performance > "Use graphics acceleration when available", then Restart.',
  Opera:
    'To turn it on in Opera: Settings > Advanced > Browser > System, turn on "Use hardware acceleration when available", then Relaunch.',
};

function accelerationSteps(w: Words): string {
  const name = w.device.browser;
  const steps = ACCELERATION_STEPS[name];
  if (steps) return w.t(steps);
  if (name === "Chrome" || name === "Chromium")
    return fill(
      w.t('To turn it on in %s: Settings > System > "Use graphics acceleration when available", then Relaunch.'),
      name,
    );
  return w.t(
    "To turn it on: in the browser's settings, turn on hardware (graphics) acceleration, then restart the browser.",
  );
}

const GPU_PAGES: Readonly<Record<string, string>> = {
  Firefox: "about:support",
  Edge: "edge://gpu",
  Chrome: "chrome://gpu",
  Chromium: "chrome://gpu",
};

/** WebGPU found no adapter: what WebGL's renderer says about why. */
export function noAdapterMessage(rendering: Rendering, rendererName: string, w: Words): string {
  const d = w.device;
  if (d.os === "Android") return androidNoWebGpu(w);
  if (d.os === "iOS" || d.browser === "Safari")
    return w.t(
      "The browser gave this page no GPU to use. This can follow several page ends in a row: close this tab, or quit the browser and open the page again.",
    );
  if (d.linux) return linuxAdvice(w);
  const page = GPU_PAGES[d.browser];
  const see = page ? ` (see ${page})` : "";
  if (rendering === "software") {
    return (
      fill(
        w.t(
          "The browser's hardware acceleration is off: it draws without the GPU (software rendering%s), and WebGPU needs the GPU.",
        ),
        rendererName ? ", " + rendererName : "",
      ) +
      " " +
      accelerationSteps(w) +
      " " +
      fill(w.t("If it is already on, the browser has blocked the GPU or its driver%s."), see)
    );
  }
  if (rendering === "hardware") {
    return fill(
      w.t(
        "WebGPU has no GPU to use here, although the browser's hardware acceleration is on (WebGL draws with %s): the GPU or its driver may be blocked for WebGPU by the browser%s. Updating the GPU driver or the browser may help.",
      ),
      rendererName,
      see,
    );
  }
  return (
    w.t("WebGPU has no GPU to use here. The browser's hardware acceleration may be off.") +
    " " +
    accelerationSteps(w) +
    " " +
    fill(w.t("If it is on, the GPU or its driver may be blocked by the browser%s."), see)
  );
}

/** The card's headline for a stop that is the browser's, GPU's, device's, site's or the file's, not the game's fault. */
const STOP_TITLES: Readonly<Record<StopKind, string>> = {
  browser: "%s can't run in this browser",
  gpu: "%s can't run on this GPU",
  device: "%s can't run on this device",
  site: "%s can't run on this site",
  file: "%s can't run from a file on disk",
};
const ACCELERATION_TITLES: Partial<Record<Rendering, string>> = {
  software: "%s needs the browser's hardware acceleration",
  none: "%s can't use the GPU in this browser",
  unknown: "%s can't use the GPU in this browser",
};

export const stopTitle = (stop: StopKind, rendering: Rendering | null, w: Words): string =>
  fill(w.t((stop === "gpu" && rendering && ACCELERATION_TITLES[rendering]) || STOP_TITLES[stop]), w.game || "The game");

export const ERROR_CARDS: Readonly<Record<ErrorKind, string>> = {
  "device-lost":
    "The graphics device stopped (the GPU driver reset or the browser took the GPU back). Reload the page to play on.",
  "no-gpu-device":
    "The browser could not give the game the graphics card. Its memory is most likely full: close other tabs that run games or 3D pages (and other programs that use the graphics card), then reload.",
  "out-of-memory":
    "The game ran out of memory in this tab. Close other tabs or programs and reload; a computer with more memory helps.",
  abort: "The game stopped with an error.",
  network:
    "The connection to the game server was lost while the game was downloading. Reload to continue the download.",
  mismatch:
    "The game files on this site do not match their list, so the game was not started. Reload the page; if this repeats, the site has an incomplete or mixed upload.",
};
export const ERROR_TITLES: Partial<Record<ErrorKind, string>> = {
  network: "The connection was lost.",
  "no-gpu-device": "The graphics card is busy.",
};

export function fileProblemText(files: readonly FileProblem[], t: Translate): string {
  const [first, ...rest] = files;
  if (!first) return "";
  const why =
    first.status >= 400 && first.status !== 416
      ? "HTTP " + String(first.status)
      : first.got >= 0 && first.expected
        ? fill(t("%s of %s bytes"), first.got, first.expected)
        : t("incomplete");
  const more = rest.slice(0, 3).map((f) => f.path);
  const also = more.length
    ? "\n" + fill(t("Also missing or incomplete: %s"), more.join(", ") + (rest.length > 3 ? ", ..." : ""))
    : "";
  return (
    fill(
      t("A file of the game is missing (or incomplete) on this site: %s. Upload it again."),
      `${first.path} (${why})`,
    ) + also
  );
}

export const truncatedModuleText = (module: string, t: Translate): string =>
  fill(t("The game's module is incomplete on this site: %s. Upload it again."), module || t("its .wasm file"));

export const WARNINGS: Readonly<Record<WarningId, string>> = {
  mobile:
    "Phones and tablets are not supported: the game needs a keyboard and mouse or a gamepad, and more memory than most phones give a page.",
  memory: "This device reports less memory than the game is made for, so it may run out.",
  cpus: "This device reports fewer logical CPUs than the game is made for, so it may not keep up.",
  integrated:
    "The game is running on the integrated GPU. If this computer also has an NVIDIA or AMD graphics card, open Windows Settings > System > Display > Graphics, add the browser, set it to High performance, and restart the browser.",
  software: "WebGPU is running on a software renderer (no GPU), so the game will be very slow.",
};

/** The other-browser line under the bar, or null. Chromium browsers on a Mac play fine; iOS has only WebKit. A Chromium
 *  build (one without Chrome's brand, as test and Linux builds are) runs Chrome's WebGPU, so it gets no advice either. */
export function browserAdvice(w: Words, projectAdvice: string): string | null {
  const d = w.device;
  if (d.os === "iOS" || /^(Chrome|Chromium)$/.test(d.browser) || projectAdvice === "none") return null;
  if (projectAdvice) return projectAdvice;
  if (d.os === "macOS") return null;
  const game = w.game || "This game";
  return d.browser === "Firefox"
    ? fill(
        w.t(
          "%s plays much better in Chrome: try it there. Firefox compiles its shaders one at a time, so this first start takes longer.",
        ),
        game,
      )
    : fill(w.t("%s plays best in Chrome: try it there."), game);
}

export const NOTICES = {
  storageLow: "This browser has no room to keep the game, so it downloads again on the next visit.",
  dataMismatch:
    "Some game files on this site do not match their list, so parts of the game may be missing or wrong. Reload the page later; if this repeats, tell the site.",
  iosThreads:
    "This game runs single-threaded on iPhone and iPad: the threaded version needs more memory than Safari gives a tab.",
  tapToStart: "Tap to start",
  linkPreview: "Seeing this in a link preview? Open the page in Safari to play.",
  reportNote:
    "Sends this to %s: where the error happened and its call stack, the game's name and version, your browser's name and version, the web graphics tier, memory figures, the game files' checksums and random IDs for this report.",
  endedTitle: "The game stopped.",
  unansweredQuestion: "The game asked a question that cannot be answered in the browser, so it ended.",
  switching: "Switching to the forward renderer...",
} as const;
