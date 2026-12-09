// The page while the game loads and runs: the cover, its progress and steps, the stop, the ready flow and the crash
// report, held in one place so every source (boot, the engine's lines and events, the hooks) changes them the same way.
import { LOG } from "../shared/contract.gen.ts";
import type { Tier } from "../shared/manifest.ts";
import { STRINGS } from "../strings.ts";
import { isOn, readConfig, type PageConfig, type Settings } from "./config.ts";
import { AudioKeeper } from "./audio.ts";
import type { StopKind } from "./capabilities.ts";
import {
  coverNext,
  stepSet,
  stepsBegin,
  stepsStop,
  took,
  type CoverState,
  type StepId,
  type StepState,
  type Steps,
  progressBegin,
  progressStep,
  type Progress,
  type ProgressEvent,
} from "./cover.ts";
import { CrashReporter, readCrashBlock, type BuiltReport } from "./crash-report.ts";
import { crashEndpoint, type ReportPolicy, type StageBinary } from "./crash-upload.ts";
import type { CacheClient } from "./data-cache.ts";
import { describeDevice, type Device } from "./device.ts";
import type { Rendering } from "./gpu.ts";
import { hex } from "./module-loader.ts";
import { fill, languagesOf, makeTranslate, NOTICES, stopTitle, type Translate, type Words } from "./messages.ts";
import { ReadyFlow } from "./ready.ts";
import { KNOWN_MOUNTS, mountPointOf, redactLine } from "./redact.ts";
import { ShellSlot } from "./shell.ts";
import { PageStop } from "./stop.ts";
import type { Host, Terminable } from "./host.ts";

export class PageRuntime {
  cover: CoverState = "loading";
  progress: Progress;
  steps: Steps = stepsBegin();
  readonly stop: PageStop;
  readonly crash: CrashReporter;
  readonly ready: ReadyFlow;
  readonly audio: AudioKeeper;
  readonly shell: ShellSlot;
  readonly workers = new WorkerTracker();
  readonly marks: Marks;
  /** Set once the data cache controls this load. */
  cache: CacheClient | null = null;
  /** The engine's command line once built; the RHI hooks and the report read it. */
  args: string[] = [];
  binaries: StageBinary[] = [];
  moduleUrl = "";
  /** How WebGL draws, when WebGPU found no adapter (it names the GPU card's headline). */
  rendering: Rendering | null = null;
  /** The engine's own level progress (ue-progress), 0..1. */
  levelFraction: number | null = null;
  /** Adds a tier's own start files to the download's count once the tier is known. */
  countTier: (tier: Tier) => void = () => undefined;
  /** Why the pipeline hold is skipped (the download is not in), from the byte counts boot keeps; '' when it is in. */
  downloadPending: () => string = () => "";
  private readonly mounts = new Set(KNOWN_MOUNTS);
  private toastWaiting = "";
  private reportOffered = false;

  readonly host: Host;
  readonly config: PageConfig;
  readonly device: Device;
  readonly words: Words;
  readonly t: Translate;
  readonly policy: ReportPolicy;

  constructor(host: Host) {
    const config = readConfig(host.config);
    const device = describeDevice(host.facts.ua);
    this.host = host;
    this.config = config;
    this.device = device;
    this.t = makeTranslate(languagesOf(host.facts.language), STRINGS);
    this.words = {
      t: this.t,
      device,
      game: config.title,
      nativeBuild: config.settings["ue-native-build"],
      swIsolation: isOn(config.settings, "ue-sw-isolation"),
      frame: host.facts.frame,
      project: config.project,
      folder: host.facts.folder,
    };
    this.policy = reportPolicy(config.settings);
    this.marks = new Marks(host.now, host.log);
    this.progress = progressBegin(this.t("Starting..."));
    this.crash = new CrashReporter(this.crashHost(), {
      policy: this.policy,
      format: config.settings["ue-crash-format"] === "crc" ? "crc" : "json",
      project: config.project,
      game: config.game,
      browser: [device.browser, device.version || "", device.os].filter(Boolean).join(" "),
      binaries: () => this.binaries,
      args: () => this.args,
    });
    this.stop = new PageStop(this.stopHost());
    this.ready = new ReadyFlow(this.readyHost(), {
      startOnClick: config.settings["ue-start"] === "click",
      harness: config.params.harness,
    });
    this.audio = new AudioKeeper({
      context: () => host.engine()?.ueAudioContext ?? null,
      hidden: () => !host.visible(),
      mediaState: host.mediaState,
      every: host.every,
    });
    this.shell = new ShellSlot(
      (hideLoader) => host.view.shell(hideLoader),
      host.log,
      (ms) => new Promise((resolve) => host.after(ms, resolve)),
    );
  }

  redact(line: string): string {
    return redactLine(line, [...this.mounts]);
  }

  /** Every printed line: it may name a new mount point the mask must keep. */
  seeLine(line: string): void {
    const mount = mountPointOf(line);
    if (mount) this.mounts.add(mount);
  }

  coverTo(state: CoverState): void {
    const next = coverNext(this.cover, state);
    if (next === this.cover) return;
    this.cover = next;
    this.host.view.cover(next, this.config.params.harness);
    this.host.log(`PAGE COVER ${next} ${String(Math.round(this.host.now()))}`);
  }

  step(id: StepId, state: StepState, detail?: string): void {
    const change = {
      id,
      state,
      now: this.host.now(),
      stopped: this.stop.isStopped(),
      ...(detail === undefined ? {} : { detail }),
    };
    this.steps = stepSet(this.steps, change);
    this.host.view.steps(this.steps);
    if (state !== "active")
      this.host.log(`LOADSTEP ${id} ${state} ${String(Math.round(this.host.now()))}${detail ? " " + detail : ""}`);
  }

  tookStep(id: StepId): string {
    return took(this.steps[id], this.host.now());
  }

  show(event: ProgressEvent): void {
    if (this.stop.isStopped()) return;
    this.progress = progressStep(this.progress, event);
    this.host.view.progress(this.progress);
  }

  notice(text: string, toastToo = false, advice = false): void {
    this.host.view.notice(text, advice);
    if (toastToo && !this.config.params.harness) this.toast(text);
  }

  /** A toast shows on the playing page, so one asked for before the lift waits for it. */
  toast(text: string): void {
    this.toastWaiting = text;
    if (this.cover === "lifted") this.showToast();
  }

  private showToast(): void {
    if (!this.toastWaiting || this.stop.isStopped()) return;
    this.host.log("PAGE TOAST " + this.toastWaiting);
    this.host.view.toast(this.toastWaiting);
    this.toastWaiting = "";
  }

  /** Another browser would help: not for Chrome, iOS (WebKit only), a project's own advice, or a site or file stop. */
  private offersChrome(stop: StopKind): boolean {
    const d = this.device;
    const advice = this.config.settings["ue-browser-advice"];
    return d.browser !== "Chrome" && d.os !== "iOS" && !advice && stop !== "site" && stop !== "file";
  }

  private crashHost(): ConstructorParameters<typeof CrashReporter>[0] {
    const h = this.host;
    return {
      ...h,
      readBlock: () => readCrashBlock(h.engine()?.ueCrash),
      after: (ms) => new Promise((resolve) => h.after(ms, resolve)),
      sha1: async (bytes) => hex(await h.digest("SHA-1", bytes)),
    };
  }

  private stopHost(): ConstructorParameters<typeof PageStop>[0] {
    const host = this.host;
    return {
      t: this.t,
      project: this.config.project,
      moduleUrl: () => this.moduleUrl,
      showCard: (card) => {
        this.coverTo("failed");
        this.steps = stepsStop(this.steps);
        host.view.steps(this.steps);
        host.view.card(card);
        if (card.unsupported && this.offersChrome(card.unsupported))
          host.view.offerChrome(host.facts.href, (s) => host.copy(s));
        host.releaseInput();
      },
      updateCardText: (text) => {
        host.view.updateCardText(text);
      },
      offerReport: (report) => {
        this.offerReport(report);
      },
      announce: (detail) => {
        host.log(`${LOG.page.error} ${JSON.stringify(detail)}`);
        host.dispatch("ue-error", detail);
      },
      endGame: () => {
        const workers = this.workers.stopAll();
        const audio = this.audio.close();
        this.ready.stop();
        if (workers || audio !== "none") host.log(`PAGE STOP workers=${String(workers)} audio=${audio}`);
      },
      // Downloads only this page wanted end, and the worker starts no more.
      stopLoads: (why) => {
        if (host.loads.signal.aborted) return;
        host.loads.abort();
        host.log("PAGE LOADS_STOPPED " + why);
        this.cache?.stop(why);
      },
      titleFor: (stop) => stopTitle(stop, this.rendering, this.words),
      crash: this.crash,
      redact: (line) => this.redact(line),
    };
  }

  /** With consent "ask" the button sends the report built at the stop; with "always" it goes at once. */
  private offerReport(pending: Promise<BuiltReport | null>): void {
    if (this.reportOffered) return;
    this.reportOffered = true;
    const endpoint = this.policy.endpoint;
    if (!endpoint) return;
    let host = "";
    try {
      host = new URL(endpoint).host;
    } catch {
      return;
    }
    const note = fill(this.t(NOTICES.reportNote), host);
    const send = async (): Promise<void> => {
      this.host.view.reportButton("sending", note);
      const report = await pending;
      if (!report) {
        this.host.view.reportButton("not-sent", note);
        return;
      }
      try {
        await this.crash.send(report);
        this.host.view.reportButton("sent", note);
      } catch (error) {
        this.host.log(`PAGE CRASH_REPORT failed, CrashGUID ${report.guid}: ${String(error)}`);
        this.host.view.reportButton("offer", note, () => void send());
      }
    };
    void pending.then((report) => {
      if (!report) this.host.view.reportButton("hidden", "");
    });
    if (this.policy.consent === "always") void send();
    else this.host.view.reportButton("offer", note, () => void send());
  }

  private readyHost(): ConstructorParameters<typeof ReadyFlow>[0] {
    const h = this.host;
    return {
      after: h.after,
      log: h.log,
      showReady: (click) => {
        this.coverTo("ready");
        this.step("level", "done", this.tookStep("level"));
        if (this.steps.download.state === "active") this.step("download", "done");
        this.show({ type: "ready", text: this.t(click ? "Ready: click to play" : "Ready") });
        this.cache?.prefetchLate();
      },
      awaitClick: () => {
        this.coverTo("click");
        h.view.awaitClick(() => {
          this.audio.gesture();
          h.engine()?.ueWebPage?.lock();
          this.ready.clicked();
        });
      },
      lift: () => {
        this.coverTo("lifted");
        h.view.lift();
        this.showToast();
      },
      downloadPending: () => this.downloadPending(),
      shellHandoff: () => this.shell.handoff(h.now),
    };
  }

  /** The persistent-storage request, at the time ue-persist names. */
  persist(when: "load" | "ready"): void {
    if (this.config.settings["ue-persist"] !== when) return;
    void this.host.persistStorage().then((granted) => {
      this.host.log("PAGE STORAGE_PERSIST " + (granted ? "1" : "0"));
    });
  }
}

/** Every Worker the game makes, so a stop can end them all (the engine's pthreads would otherwise run on behind the card). */
export class WorkerTracker {
  private readonly live = new Set<Terminable>();
  private stopped = false;

  /** A new Worker; one made after the stop ends at once. */
  add<W extends Terminable>(worker: W): W {
    this.live.add(worker);
    const terminate = worker.terminate.bind(worker);
    worker.terminate = () => {
      this.live.delete(worker);
      terminate();
    };
    if (this.stopped) worker.terminate();
    return worker;
  }

  /** Ends every live Worker once; returns how many there were. */
  stopAll(): number {
    if (this.stopped) return 0;
    this.stopped = true;
    const count = this.live.size;
    for (const worker of [...this.live]) worker.terminate();
    return count;
  }
}

/** The load-time marks the tools read as UE_RUN BOOT <phase>, by mark name. */
const BOOT_PHASES: Readonly<Record<string, string>> = {
  page: "page",
  wasm_compiled: "wasm_compiled",
  runtime: "runtime_ready",
};

/** Load-time marks: LOADTIME <name> <ms> for every one, and UE_RUN BOOT <phase> <ms> for the boot phases. */
export class Marks {
  private readonly seen = new Set<string>();

  private readonly now: () => number;
  private readonly log: (line: string) => void;

  constructor(now: () => number, log: (line: string) => void) {
    this.now = now;
    this.log = log;
  }

  mark(name: string): void {
    if (this.seen.has(name)) return;
    this.seen.add(name);
    const at = Math.round(this.now());
    this.log(`LOADTIME ${name} ${String(at)}`);
    const phase = BOOT_PHASES[name];
    if (phase) this.log(`${LOG.page.boot} ${phase} ${String(at)}`);
  }
}

function reportPolicy(s: Settings): ReportPolicy {
  return {
    endpoint: crashEndpoint(s["ue-crash-url"]),
    consent: s["ue-crash-consent"] === "always" ? "always" : "ask",
    reportOutOfMemory: isOn(s, "ue-crash-oom"),
    reportEnsures: isOn(s, "ue-crash-ensures"),
  };
}
