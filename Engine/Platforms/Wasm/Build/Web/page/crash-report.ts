// Builds and sends the one crash report a page load may make. The report is built at the stop, so a later click sends
// exactly what the stop saw; with consent "ask" nothing leaves before that click.
import {
  allowListed,
  crashGuid,
  offsetBytes,
  pageContext,
  portableStack,
  stackOffsets,
  withPageFields,
  xmlEscape,
  xmlField,
  xmlSet,
} from "./crash-context.ts";
import {
  crashBinaries,
  crashContainer,
  crashJson,
  crcTarget,
  endpointForLog,
  logToken,
  noReportBecause,
  zlibStored,
  type ReportPolicy,
  type StageBinary,
} from "./crash-upload.ts";
import type { Host } from "./host.ts";

export const STACK_BYTES = 32768;
const MESSAGE_HEAD_BYTES = 4096;
/** The first frame line, V8's "    at ..." or WebKit and Firefox's "name@url:line:column". */
const FRAME_LINE = /\n\s*at |\n[^\n\s]*@[^\n\s]*:\d+(?::\d+)?(?:\n|$)/;

/**
 * A stack the report can hold. A long message comes first in a stack, so it keeps the message's head and then the
 * frames; the search starts past the message so a frame-shaped line inside it is not taken for the first frame.
 */
export function trimStack(stack: string, messageLength: number): string {
  if (stack.length <= STACK_BYTES) return stack;
  const skip = Math.min(stack.length, messageLength);
  const found = stack.slice(skip).search(FRAME_LINE);
  const frames = found < 0 ? -1 : found + skip;
  if (frames <= MESSAGE_HEAD_BYTES) return stack.slice(0, STACK_BYTES);
  return stack.slice(0, MESSAGE_HEAD_BYTES) + stack.slice(frames, frames + STACK_BYTES - MESSAGE_HEAD_BYTES);
}

/** What the engine's crash block (Module.ueCrash) holds once read. */
export interface CrashBlock {
  /** 2: the engine finished writing its context. */
  readonly state: number;
  readonly flags: number;
  readonly context: string;
  /** The session template the engine keeps for a crash it cannot write up itself. */
  readonly session: string;
  /** performance.now() at the engine's start. */
  readonly started: number;
}

export type CrashHost = Pick<Host, "now" | "random" | "deflate" | "post" | "log"> & {
  readBlock(): CrashBlock | null;
  after(ms: number): Promise<void>;
  sha1(bytes: Uint8Array): Promise<string>;
};

export interface CrashFacts {
  readonly policy: ReportPolicy;
  readonly format: "json" | "crc";
  readonly project: string;
  readonly game: string;
  /** "Chrome 133 Windows". */
  readonly browser: string;
  readonly binaries: () => readonly StageBinary[];
  readonly args: () => readonly string[];
}

export interface BuiltReport {
  readonly kind: string;
  readonly guid: string;
  readonly target: string;
  readonly type: string;
  readonly body: Uint8Array;
}

/** The engine writes its context within this; a page with no engine context waits less. */
const SETTLE_MS = 2000;
const NO_BLOCK_MS = 300;
const KEEPALIVE_LIMIT = 60000;

export class CrashReporter {
  private readonly stacks: string[] = [];
  private abortText = "";
  private firstAt = 0;
  private thread = "";
  private pending: Promise<BuiltReport | null> | null = null;

  private readonly host: CrashHost;
  private readonly facts: CrashFacts;

  constructor(host: CrashHost, facts: CrashFacts) {
    this.host = host;
    this.facts = facts;
  }

  /** A stack seen on the way to a stop: the main thread's error, a pthread's UE_CRASH_STACK line, or a start error. */
  noteStack(stack: string, thread: "main" | "pthread", message = ""): void {
    this.firstAt ||= this.host.now();
    if (!stack || this.stacks.length >= 8 || this.stacks.includes(stack)) return;
    this.stacks.push(trimStack(stack, message.length));
    this.thread ||= thread;
  }

  noteAbort(text: string): void {
    this.firstAt ||= this.host.now();
    this.abortText ||= text;
  }

  /** Builds the stop's report; resolves null when none is sent. Only the first stop of a load builds one. */
  build(kind: string, message: string): Promise<BuiltReport | null> {
    if (this.pending) return this.pending;
    const why = noReportBecause(this.facts.policy, kind, this.facts.args(), 0);
    if (why) {
      if (this.facts.policy.endpoint) this.host.log("PAGE CRASH_REPORT not sent: " + why);
      this.pending = Promise.resolve(null);
      return this.pending;
    }
    this.firstAt ||= this.host.now();
    this.pending = this.assemble(kind, message).catch((error: unknown) => {
      this.host.log("PAGE CRASH_REPORT failed: " + String(error));
      return null;
    });
    return this.pending;
  }

  private async assemble(kind: string, message: string): Promise<BuiltReport | null> {
    const block = await this.settle();
    const why = noReportBecause(this.facts.policy, kind, this.facts.args(), block?.flags ?? 0);
    if (why) {
      this.host.log("PAGE CRASH_REPORT not sent: " + why);
      return null;
    }
    const xml = await this.context(block, kind, message);
    if (xmlField(xml, "CrashType") === "OutOfMemory" && !this.facts.policy.reportOutOfMemory) {
      this.host.log("PAGE CRASH_REPORT not sent: out of memory (ue-crash-oom 0)");
      return null;
    }
    this.host.log(
      `PAGE CRASH_CONTEXT ${JSON.stringify({ type: xmlField(xml, "CrashType"), guid: xmlField(xml, "CrashGUID") })}`,
    );
    return this.encode(kind, xml);
  }

  /** Waits for the engine to finish its context, as long as there is one coming. */
  private async settle(): Promise<CrashBlock | null> {
    for (;;) {
      const block = this.host.readBlock();
      const waited = this.host.now() - this.firstAt;
      if (
        block?.state === 2 ||
        waited > SETTLE_MS ||
        (waited > NO_BLOCK_MS && (!block || (this.stacks.length && block.state === 0)))
      ) {
        return block;
      }
      await this.host.after(50);
    }
  }

  private async context(block: CrashBlock | null, kind: string, message: string): Promise<string> {
    const source = block?.context ? "engine" : block?.session ? "session" : "page";
    const xml = block?.context || (await this.pageWritten(block, kind, message, this.binaries().module));
    return allowListed(withPageFields(xml, this.pageFields(source, kind)));
  }

  private binaries(): ReturnType<typeof crashBinaries> {
    return crashBinaries(this.facts.binaries(), this.facts.game);
  }

  /** The page's own PlatformProperties fields; a context the engine did not write names the thread that failed. */
  private pageFields(source: string, kind: string): [string, string][] {
    const binaries = this.binaries();
    return [
      ["Wasm.ContextSource", source],
      ["Wasm.PageKind", kind],
      ...(source === "engine" ? [] : [["Wasm.JsThread", this.thread || "unknown"] as [string, string]]),
      ["Wasm.Browser", this.facts.browser],
      ["Wasm.Module", binaries.module],
      ["Wasm.Symbols", binaries.symbols],
    ];
  }

  private async pageWritten(block: CrashBlock | null, kind: string, message: string, module: string): Promise<string> {
    const stack = this.stacks[0] ?? "";
    const offsets = stackOffsets(stack);
    const facts = {
      kind,
      guid: crashGuid(this.host.random(16)),
      project: this.facts.project,
      game: this.facts.game,
      message: this.abortText ? `Aborted(${this.abortText})` : message,
      stack,
      portable: portableStack(offsets, module),
      hash: offsets.length ? (await this.host.sha1(offsetBytes(offsets))).toUpperCase() : "",
      secondsSinceStart: Math.max(0, Math.round((this.firstAt - (block?.started ?? 0)) / 1000)),
    };
    if (!block?.session) return pageContext(facts);
    // The engine's session template already names the build; the page fills in what the crash itself says.
    const filled = xmlSet(
      xmlSet(block.session, "ErrorMessage", xmlEscape(facts.message)),
      "CallStack",
      xmlEscape(stack),
    );
    return xmlSet(filled, "PCallStackHash", facts.hash).replace(
      /<PCallStack>[^]*?<\/PCallStack>/,
      () => facts.portable,
    );
  }

  private async encode(kind: string, xml: string): Promise<BuiltReport> {
    const report = crashJson(kind, xml, this.facts.project, this.binaries());
    const guid = logToken(xmlField(xml, "CrashGUID"));
    const encode = (s: string): Uint8Array => new TextEncoder().encode(s);
    if (this.facts.format === "json") {
      return {
        kind,
        guid,
        target: this.facts.policy.endpoint,
        type: "application/json",
        body: encode(JSON.stringify({ ...report, context: xml })),
      };
    }
    const folder = xmlField(xml, "CrashGUID") || "UECC-Wasm-unknown_0000";
    const files = [
      { name: "CrashContext.runtime-xml", data: encode(xml) },
      { name: "WasmCrashInfo.json", data: encode(JSON.stringify(report, null, 1)) },
    ];
    const container = crashContainer(folder, files);
    const body = (await this.host.deflate(container)) ?? zlibStored(container);
    return { kind, guid, target: crcTarget(this.facts.policy.endpoint, xml), type: "application/octet-stream", body };
  }

  /** Sends a built report; a refused upload throws so the button can offer it again (the same bytes). */
  async send(report: BuiltReport): Promise<void> {
    const keepalive = report.kind !== "ensure" && report.body.length < KEEPALIVE_LIMIT;
    const response = await this.host.post(report.target, report.type, report.body, keepalive);
    this.host.log(
      `PAGE CRASH_REPORT sent ${this.facts.format} ${report.kind} ${String(report.body.length)} bytes, status ${String(response.status)}, ` +
        `CrashGUID ${report.guid}, endpoint ${endpointForLog(report.target)}, request id ${logToken(response.requestId)}`,
    );
    if (response.status < 200 || response.status >= 300)
      throw new Error("the endpoint answered HTTP " + String(response.status));
  }

  /** An ensure the engine reports with its own context: sent at once, no card. */
  async ensure(context: string): Promise<void> {
    const xml = allowListed(withPageFields(context, this.pageFields("engine", "ensure")));
    await this.send(await this.encode("ensure", xml));
  }
}

interface CrashBlockReader {
  readonly words: () => Int32Array;
  readonly bytes: (offset: number, length: number) => Uint8Array;
  readonly context: number;
  readonly session: number;
  readonly started: number;
}

const isReader = (v: unknown): v is CrashBlockReader =>
  typeof v === "object" && v !== null && typeof (v as { words?: unknown }).words === "function";

/** Reads the engine's crash block through the reader it put on Module.ueCrash (magic "UEWC"). */
export function readCrashBlock(ueCrash: unknown): CrashBlock | null {
  if (!isReader(ueCrash)) return null;
  const words = ueCrash.words();
  if (words[0] !== 0x43574555) return null;
  const text = (offset: number, length: number): string =>
    new TextDecoder().decode(ueCrash.bytes(offset, Math.min(length, 1 << 20)));
  const word = (i: number): number => Atomics.load(words, i);
  const state = word(2);
  const sequence = word(4);
  // The session template is written under an even sequence number; an odd one is a write in progress.
  const session = sequence > 0 && sequence % 2 === 0 ? text(ueCrash.session, word(5)) : "";
  return {
    state,
    flags: word(7),
    context: state === 2 ? text(ueCrash.context, word(3)) : "",
    session: word(4) === sequence ? session : "",
    started: ueCrash.started || 0,
  };
}
