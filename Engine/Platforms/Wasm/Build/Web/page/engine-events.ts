// What the engine tells the page: its printed lines, its window events and its calls to the page's hooks, each routed to
// the runtime. The names come from the contract; the engine sends them (Source/Runtime/WasmPage, WebGPURHI, Core).
import { LOG } from "../shared/contract.gen.ts";
import type { Tier } from "../shared/manifest.ts";
import { storageKey } from "./config.ts";
import { sendsEnsures } from "./crash-upload.ts";
import {
  fallbackOnLoss,
  onPipelineFailed,
  type FallbackRecord,
  type Loss,
  type RestartMarker,
} from "./gpu-recovery.ts";
import { levelProgress, LEVEL_EASE_SECONDS, LEVEL_EASE_SECONDS_FIREFOX } from "./cover.ts";
import { NOTICES, pipelineStop } from "./messages.ts";
import type { PageRuntime } from "./runtime.ts";
import type { EndCard } from "./view.ts";
import { asksUpperTier } from "./tier.ts";
import type { EngineModule } from "./module-loader.ts";

type Detail = Record<string, unknown>;
const detailOf = (d: unknown): Detail => (typeof d === "object" && d !== null ? (d as Detail) : {});
const text = (v: unknown): string => (typeof v === "string" ? v : "");

/** A stack overflow throws a RangeError (InternalError in Firefox) rather than a trap, but ends the thread all the same. */
export const isStackOverflow = (message: string): boolean =>
  /Maximum call stack size exceeded|too much recursion/.test(message);

/** A pthread's UE_CRASH_STACK line ends the page for a trap, an abort or a stack overflow, not for other JavaScript errors. */
export function crashStackIsFatal(line: string): { fatal: boolean; message: string; stack: string } {
  try {
    const d = detailOf(JSON.parse(line.slice(LOG.engine.crashStack.length + 1)));
    const message = text(d["message"]);
    const trap = typeof d["trap"] === "boolean" ? d["trap"] : /^(?:Uncaught )?RuntimeError\b|Aborted\(/.test(message);
    return { fatal: trap || isStackOverflow(message), message, stack: text(d["stack"]) || message };
  } catch {
    return { fatal: false, message: "", stack: "" };
  }
}

export function engineCallbacks(
  rt: PageRuntime,
): Pick<EngineModule, "print" | "printErr" | "onAbort" | "onExit" | "onRuntimeInitialized"> {
  const h = rt.host;
  return {
    print: (line) => {
      rt.marks.mark("first_print");
      rt.seeLine(line);
      rt.ready.printed();
      rt.stop.line(line);
      readLifecycleLine(rt, line);
      h.log(line);
    },
    printErr: (line) => {
      rt.seeLine(line);
      if (line.startsWith(LOG.engine.crashStack + " ")) {
        const crash = crashStackIsFatal(line);
        if (crash.fatal) {
          rt.crash.noteStack(crash.stack, "pthread", crash.message);
          rt.stop.fail(crash.message || "A game thread stopped with an error.");
        }
      } else rt.stop.line(line);
      h.log(line);
    },
    onAbort: (what) => {
      h.log(`${LOG.page.abort} ${String(what)}`);
      rt.crash.noteAbort(String(what));
      rt.stop.fail(typeof what === "string" && what ? what : "aborted");
    },
    onExit: (code) => {
      ended(rt, { code });
    },
    onRuntimeInitialized: () => {
      rt.marks.mark("runtime");
      if (!rt.cache) rt.step("download", "done"); // no worker, no byte counts: the engine has its files
      rt.step("engine", "done", rt.tookStep("engine"));
      rt.coverTo("level");
      rt.show({ type: "download-over" });
      easeLevel(rt);
    },
  };
}

function readLifecycleLine(rt: PageRuntime, line: string): void {
  const hold = new RegExp(`${LOG.engine.hold} (\\d+)`).exec(line);
  if (hold) rt.ready.holdAnnounced(Number(hold[1]));
  const settled = new RegExp(`${LOG.engine.settled} (\\d+) (\\w+)`).exec(line);
  if (settled) rt.ready.holdSettled(settled[2] ?? "");
  if (line.includes(LOG.engine.gameReady)) rt.ready.gameReady();
  else if (line.includes(LOG.engine.ready)) rt.ready.engineReady();
}

/** The level's progress, eased in time until the engine reports its own fraction. */
function easeLevel(rt: PageRuntime): void {
  const h = rt.host;
  const start = h.now();
  const from = rt.progress.bar;
  const tau = rt.device.browser === "Firefox" ? LEVEL_EASE_SECONDS_FIREFOX : LEVEL_EASE_SECONDS;
  rt.step("level", "active");
  const stopEasing = h.every(250, () => {
    if (rt.cover !== "level") {
      stopEasing();
      return;
    }
    const p = levelProgress((h.now() - start) / 1000, from, tau, rt.levelFraction);
    rt.show({ type: "stage", text: rt.t(p.text), fraction: p.fraction });
  });
}

export function ended(rt: PageRuntime, d: Detail): void {
  if (rt.stop.isStopped() || rt.cover === "ended") return;
  const code = Number(d["code"]) || 0;
  const message = text(d["message"]).trim().slice(0, 1000);
  if (code) {
    rt.stop.failKind("abort", `The game ended with code ${String(code)}.` + (message ? "\n\n" + message : ""));
    return;
  }
  rt.coverTo("ended");
  rt.ready.stop();
  if (message) rt.host.log("PAGE END_MESSAGE " + JSON.stringify({ message, question: d["question"] === true }));
  if (d["done"] !== true) rt.host.log(`${LOG.page.done} 0`);
  if (rt.config.params.harness) return;
  rt.host.releaseInput();
  rt.host.view.endCard(endCard(rt, message, d["question"] === true));
}

/** The engine's own message is already in the player's language; an https end link is offered with its text. */
function endCard(rt: PageRuntime, message: string, question: boolean): EndCard {
  const link = rt.config.settings["ue-end-link"];
  const linkText = rt.config.settings["ue-end-link-text"] || link;
  return {
    title: message ? rt.t(NOTICES.endedTitle) : null,
    sub: message || null,
    why: message && question ? rt.t(NOTICES.unansweredQuestion) : null,
    link: /^https:\/\//.test(link) ? { href: link, text: linkText } : null,
  };
}

/** The engine's window events. */
export function listenToEngine(rt: PageRuntime): void {
  const h = rt.host;
  const on = (name: string, run: (d: Detail) => void): void => {
    h.on(name, (detail) => {
      run(detailOf(detail));
    });
  };
  on("ue-progress", (d) => {
    if (typeof d["fraction"] === "number")
      rt.levelFraction = Math.max(rt.levelFraction ?? 0, Math.min(1, d["fraction"]));
  });
  on("ue-first-frame", () => {
    rt.marks.mark("first_frame");
    // The bridge sends it after the first frame with the level loaded, which is the frame the cover waits for
    rt.ready.canvasFramed();
  });
  on("ue-ready", () => {
    rt.marks.mark("site_ready");
    rt.ready.readyEvent();
    rt.persist("ready");
  });
  on("ue-hold", (d) => {
    rt.ready.holdAnnounced(Number(d["capMs"]) || 0);
  });
  on("ue-settled", (d) => {
    rt.ready.holdSettled(text(d["reason"]));
  });
  on("ue-first-canvas-frame", () => {
    rt.marks.mark("first_canvas_frame");
    rt.ready.canvasFramed();
  });
  on("ue-game-ready", () => {
    rt.ready.gameReady();
  });
  on("ue-exit", (d) => {
    ended(rt, d);
  });
  on("ue-error", (d) => {
    if (d["kind"] === "network") rt.stop.failKind("network", text(d["message"]));
  });
  on("ue-open-url", (d) => {
    const url = text(d["url"]);
    if (d["blocked"] === true && /^https?:\/\//i.test(url)) h.view.openUrl(url);
  });
  on("ue-ensure", (d) => {
    if (sendsEnsures(rt.policy) && typeof d["context"] === "string") {
      void rt.crash.ensure(d["context"]).catch((e: unknown) => {
        h.log("PAGE CRASH_REPORT ensure failed: " + String(e));
      });
    }
  });
  on("ue-webgpu-device", (d) => {
    h.log(`PAGE WEBGPU_DEVICE page=${d["page"] === true ? "1" : "0"} ${text(d["why"])}`);
  });
  on("ue-webgpu-tier", (d) => {
    const tier = text(d["tier"]) as Tier;
    if (["forward", "deferred", "desktop"].includes(tier) && rt.cache?.prefetchTier(tier))
      h.log(`PAGE TIER the RHI runs ${tier}: its files load`);
  });
}

/** ueOnWebGPUPipelineFailed's arguments (WebGPUPipelines.cpp): the pipeline kind, its entry point, the browser's message,
 *  whether the RHI runs a tier it can fall back from, whether the pipeline exceeds the device's limits, and the tier. */
type PipelineHook = [
  kind: "render" | "compute",
  entry: string,
  message: string,
  fallback: boolean,
  limit: boolean,
  tier: string,
];

/** The three RHI hooks (contract "hooks"); the engine calls them on globalThis. */
export function gpuHooks(rt: PageRuntime, running: () => Tier): Record<string, unknown> {
  const h = rt.host;
  const failures = { render: 0, compute: 0 };
  const state = (): { fellBack: boolean; over: boolean; harness: boolean } => ({
    fellBack: h.session.get(storageKey(rt.config.project, "gpuFallback")) !== null,
    over: rt.stop.isStopped() || rt.stop.recovering || rt.cover === "ended",
    harness: rt.config.params.harness,
  });
  const record = (marker: RestartMarker, r: FallbackRecord): boolean =>
    h.session.set(storageKey(rt.config.project, "gpuFallback"), JSON.stringify(r)) &&
    h.session.set(storageKey(rt.config.project, "gpuRestart"), marker);
  const lost = (why: Loss["why"]): void => {
    const loss = fallbackOnLoss(
      { why, running: running(), asksUpperTier: asksUpperTier(rt.args), now: Date.now() },
      state(),
    );
    if (loss && record(loss.marker, loss.record)) h.log(`PAGE GPU_FALLBACK ${loss.marker} (from ${loss.record.from})`);
  };
  return {
    ueOnWebGPUPipelineFailed: (...hook: PipelineHook) => {
      const [kind, entry, message, fallback, limit, tier] = hook;
      failures[kind] += 1;
      const rhiTier = (tier || (fallback ? "deferred" : "forward")) as Tier;
      h.log(
        `PAGE PIPELINE_FAILED ${kind} ${entry || "-"} ${rhiTier}${limit ? " (device limit)" : ""}: ${message.slice(0, 300)}`,
      );
      const action = onPipelineFailed(
        { kind, entry, fallback, limit, tier: rhiTier, count: failures[kind] },
        state(),
        Date.now(),
      );
      if (action.type === "reload" && record(action.marker, action.record))
        restart(rt, `PAGE PIPELINE_FALLBACK forward from ${rhiTier} (${entry || kind})`);
      if (action.type !== "stop") return;
      const stop = pipelineStop(rt.words, action.what, entry || kind);
      rt.stop.unsupported(stop.message, stop.stop);
    },
    ueOnWebGPUDeviceLost: (reason: string, message: string) => {
      h.log(`PAGE DEVICE_LOST ${reason}: ${message}`.slice(0, 300));
      lost("device-lost");
      return false; // declined: the RHI stops with its own fatal error, which opens the device-lost card
    },
    ueOnWebGPUOutOfMemory: () => {
      lost("gpu-out-of-memory");
    },
  };
}

/** The GPU fallback's reload: the cover comes back with its reason, and the next load starts forward. */
const RESTART_DELAY_MS = 1500;
function restart(rt: PageRuntime, line: string): void {
  rt.stop.recovering = true;
  rt.host.log(line);
  rt.host.releaseInput();
  rt.host.view.restarting(rt.t(NOTICES.switching));
  rt.host.after(RESTART_DELAY_MS, () => {
    rt.host.reload();
  });
}
