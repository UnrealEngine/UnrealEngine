// Threading, sound and the pthread pool for this device class, from the Project Settings and ?threads= / ?sound=.
import type { DeviceClass } from "./device.ts";
import type { Settings } from "./config.ts";

export interface ThreadInputs {
  readonly cls: DeviceClass;
  readonly settings: Settings;
  readonly linkThreads: "1" | "0" | null;
  readonly linkSound: "1" | "0" | null;
  /** WebKit before 27 has no WebAssembly.Suspending; its audio worklet thread then costs memory a phone tab lacks. */
  readonly webkitBefore27: boolean;
  /** navigator.hardwareConcurrency, 0 when the browser does not say. */
  readonly cpus: number;
}

export interface Threading {
  readonly threads: "single" | "threaded";
  readonly sound: boolean;
  /** One pthread renders the sound (-WebAudioThread) on a single-threaded iOS engine. */
  readonly audioThread: boolean;
  /** The pthread Workers the glue starts before main (globalThis.ueProfile.poolSize; the link falls back to 1). */
  readonly pool: number;
  readonly args: string[];
  /** ?threads=1 was refused: the threaded engine needs more memory than an iPhone or iPad gives a tab. */
  readonly refused: boolean;
}

/** The engine's own thread on a single-threaded engine, plus one for the audio thread when it runs. */
const SINGLE_POOL = 1;
/** An iOS engine set threaded starts this many and more on demand. */
const IOS_THREADED_POOL = 3;
/** Android's peak pthread count on both mobile tiers, plus two; each idle Worker holds its own module instance. */
const ANDROID_POOL = 24;
export const MAX_POOL = 128;

export function decideThreads(i: ThreadInputs): Threading {
  const setThreads = i.settings[`ue-threads-${i.cls}`] === "single" ? "single" : "threaded";
  const refused = i.cls === "ios" && i.linkThreads === "1" && setThreads === "single";
  const threads = refused || !i.linkThreads ? setThreads : i.linkThreads === "1" ? "threaded" : "single";
  const soundAsked = i.linkSound ? i.linkSound === "1" : i.settings[`ue-sound-${i.cls}`] !== "0";
  const audioThread = threads === "single" && soundAsked && iosAudioThread(i);
  return {
    threads,
    sound: soundAsked,
    audioThread,
    pool: poolOf(i, threads, audioThread),
    args: threadArgs(threads, soundAsked, audioThread),
    refused,
  };
}

/** The audio-thread setting applies on iOS, and on WebKit before 27 only where its own setting allows it. */
function iosAudioThread(i: ThreadInputs): boolean {
  if (i.cls !== "ios" || i.settings["ue-audio-thread"] !== "1") return false;
  return !i.webkitBefore27 || i.settings["ue-audio-thread-ios26"] === "1";
}

function poolOf(i: ThreadInputs, threads: "single" | "threaded", audioThread: boolean): number {
  const setting = Math.min(MAX_POOL, Math.max(0, Math.floor(Number(i.settings[`ue-pool-${i.cls}`]) || 0)));
  if (setting > 0) return setting;
  if (threads === "single") return SINGLE_POOL + (audioThread ? 1 : 0);
  if (i.cls === "ios") return IOS_THREADED_POOL;
  return i.cls === "android" ? ANDROID_POOL : desktopPool(i.cpus);
}

/** The task graph's workers (all cores but four, 2 to 12) plus the engine's fixed threads, all started by ready. */
export const desktopPool = (cpus: number): number => Math.max(2, Math.min(cpus - 4, 12)) + 27;

function threadArgs(threads: "single" | "threaded", sound: boolean, audioThread: boolean): string[] {
  const single = threads === "single" ? ["-nothreading"] : [];
  if (!sound) return [...single, "-nosound"];
  if (audioThread) return [...single, "-WebAudioThread"];
  return threads === "single" ? [...single, "-NoWebAudioThread"] : single;
}
