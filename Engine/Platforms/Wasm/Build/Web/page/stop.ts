// The page's stop: the one error card a load can show, which card it is, what it says first, and the report and
// clean-up that follow. Later errors are the first one's echo and change nothing. The engine's own lines are classified by
// an anchored table, so a line that merely quotes "device lost" or a browser's out-of-memory text opens nothing.
import type { StopKind } from "./capabilities.ts";
import { ERROR_CARDS, ERROR_TITLES, fileProblemText, truncatedModuleText, type Translate } from "./messages.ts";
import type { CrashReporter } from "./crash-report.ts";
import type { Card } from "./view.ts";

export type ErrorKind = "device-lost" | "no-gpu-device" | "out-of-memory" | "network" | "mismatch" | "abort";

/** How a fatal message was led in: bare, after "Fatal error:" (with or without its [File:] [Line:] location), after a
 *  "LogX: Error:" prefix, or inside "Aborted(". The harness prefixes bare and fatal lines with "HARNESS ABORT ". */
export type Lead = "bare" | "fatal" | "log" | "aborted";

export interface LineParts {
  readonly lead: Lead;
  readonly harness: boolean;
  /** For a "log" lead: the category and severity ("LogWebGPU", "Error"). */
  readonly category: string;
  readonly severity: string;
  readonly body: string;
}

const HARNESS_PREFIX = /^HARNESS ABORT /;
const FATAL_PREFIX = /^(?:Fatal error: ){1,2}(?:\[File:[^\]\n]*\] \[Line: \d+\]\s+)?/;
const LOG_PREFIX = /^(?:\[[^\]\n]*\])*(Log\w+): (Error|Fatal(?: error)?): /;
const ABORT_PREFIX = /^Aborted\(/;

export function parseLine(line: string): LineParts {
  const harness = HARNESS_PREFIX.test(line);
  const rest = line.replace(HARNESS_PREFIX, "");
  const fatal = FATAL_PREFIX.exec(rest);
  if (fatal) return { lead: "fatal", harness, category: "", severity: "", body: rest.slice(fatal[0].length) };
  const log = harness ? null : LOG_PREFIX.exec(rest);
  if (log)
    return { lead: "log", harness, category: log[1] ?? "", severity: log[2] ?? "", body: rest.slice(log[0].length) };
  if (!harness && ABORT_PREFIX.test(rest))
    return { lead: "aborted", harness, category: "", severity: "", body: rest.slice(8) };
  return { lead: "bare", harness, category: "", severity: "", body: rest };
}

interface LineRule {
  readonly name: string;
  readonly kind: ErrorKind;
  /** The body must start with this. */
  readonly starts: RegExp;
  readonly leads: readonly Lead[];
  /** For a "log" lead: the categories and severities that count. */
  readonly categories?: readonly string[];
  readonly severities?: RegExp;
  /** The harness prefix may stand before it. */
  readonly harness?: boolean;
}

export const LINE_RULES: readonly LineRule[] = [
  {
    name: "the RHI lost its device",
    kind: "device-lost",
    starts: /^(?:WEBGPU ERROR device lost|WebGPU device lost)/,
    leads: ["bare", "fatal", "log", "aborted"],
    categories: ["LogWebGPU"],
    severities: /^(?:Error|Fatal(?: error)?)$/,
    harness: true,
  },
  {
    // The browser refused WebGPU an adapter or a device at start-up; most often the GPU's memory is full (other tabs
    // running games or 3D pages), which Chrome reports as a D3D12 out-of-memory error (WebRHIDeviceWasm.cpp prints it).
    name: "the browser gave the RHI no graphics device",
    kind: "no-gpu-device",
    starts: /^WebRHI: request(?:Device|Adapter) failed/,
    leads: ["bare", "fatal", "log", "aborted"],
    categories: ["LogWebRHI"],
    severities: /^(?:Error|Fatal(?: error)?)$/,
    harness: true,
  },
  {
    name: "the engine ran out of memory",
    kind: "out-of-memory",
    starts: /^(?:Ran out of memory|OOM allocating \d)/,
    leads: ["bare", "fatal", "log"],
    categories: ["LogMemory", "LogTrace"],
    severities: /^Fatal(?: error)?$/,
    harness: true,
  },
  {
    name: "the heap could not grow",
    kind: "out-of-memory",
    starts: /^Cannot enlarge memory/,
    leads: ["bare", "aborted"],
  },
  { name: "the runtime aborted on OOM", kind: "out-of-memory", starts: /^OOM\b/, leads: ["aborted"] },
];

/** The card a printed engine line opens, or null for a line that is not a stop. */
export function classifyLine(line: string): ErrorKind | null {
  const parts = parseLine(line);
  return LINE_RULES.find((rule) => matches(rule, parts))?.kind ?? null;
}

function matches(rule: LineRule, parts: LineParts): boolean {
  if (!rule.leads.includes(parts.lead) || (parts.harness && !rule.harness) || !rule.starts.test(parts.body))
    return false;
  if (parts.lead !== "log") return true;
  return !!rule.categories?.includes(parts.category) && !!rule.severities?.test(parts.severity);
}

/** What the browser says when it cannot reserve the module's memory (WebKit, V8, SpiderMonkey). */
const MEMORY_REFUSAL =
  /^(?:Uncaught )?(?:The game could not start: )?(?:RangeError: (?:Out of memory|WebAssembly\.Memory\(\): could not allocate memory)|out of memory)$/;

/** The card for an abort or start error's message (not a printed line). */
export function abortKind(message: string): ErrorKind | null {
  if (/WEBGPU ERROR device lost|WebGPU device lost/.test(message)) return "device-lost";
  if (/Ran out of memory|Out of memory|Cannot enlarge memory|\bOOM\b/.test(message) || MEMORY_REFUSAL.test(message)) {
    return "out-of-memory";
  }
  return null;
}

/** A fetch that failed because the connection went, in each browser's words. */
const NETWORK_LOST =
  /\bTypeError: (?:Failed to fetch|NetworkError when attempting to fetch resource|Load failed|network error|Error in input stream)/i;
export const networkLost = (message: string): boolean => NETWORK_LOST.test(message);

/** A module the host cut short fails to compile with one of these. */
export const truncatedModule = (message: string): boolean =>
  /CompileError/.test(message) &&
  /past end|fell off end|unexpected end|end of (?:the )?(?:module|stream|file)|not enough data|truncated/i.test(
    message,
  );

/** A message that names a trap or an abort: the game's code stopped. */
export const isAbort = (message: string): boolean => /\b(Aborted|abort|RuntimeError|unreachable|trap)\b/i.test(message);

/** The "Fatal error: [File:...] [Line: n] message" a line carries after its log prefix, as the card's first line. */
export function fatalLead(line: string): string | null {
  if (HARNESS_PREFIX.test(line)) return null;
  const at = /^(?:\[[^\]\n]*\])*(?:Log\w+: )?(?=Fatal error:)/.exec(line);
  if (!at) return null;
  return line
    .slice(at[0].length)
    .replace(/^(?:Fatal error:\s*)+/, "Fatal error: ")
    .split("\n")
    .map((l) => l.trim())
    .filter((l) => l && !/^at\s/.test(l))
    .slice(0, 2)
    .join(" ")
    .slice(0, 400);
}

/** A game file the host answered with an error or cut short (from the service worker, the IO worker or the page). */
export interface FileProblem {
  readonly path: string;
  readonly status: number;
  /** The listed size, and the bytes that came (-1: none counted). */
  readonly expected: number;
  readonly got: number;
}

/** A report for another game on the same origin is not this page's. */
export function isOwnFile(path: string, project: string): boolean {
  if (!project || !/^[^/]+\//.test(path)) return true;
  return path.startsWith(project + "/") || path.startsWith("Engine/");
}

/** Which kinds keep their own card in place of a file problem's lead. */
export const OWN_CARD: readonly ErrorKind[] = ["device-lost", "no-gpu-device", "out-of-memory", "network"];

export interface StopHost {
  readonly t: Translate;
  readonly project: string;
  /** The module's URL, for the "module is incomplete" lead. */
  readonly moduleUrl: () => string;
  showCard(card: Card): void;
  updateCardText(text: string): void;
  /** Offers (or sends, with consent "always") the stop's report. */
  offerReport(report: ReturnType<CrashReporter["build"]>): void;
  /** Tells the page's listeners and the log (UE_RUN ERROR). */
  announce(detail: { kind: string; message: string; stop?: StopKind; file?: FileProblem }): void;
  /** Ends the game after the card shows: Workers, audio, pointer lock, fullscreen. */
  endGame(): void;
  /** Stops downloads this page asked for (the game cannot get past this stop). */
  stopLoads(why: string): void;
  titleFor(stop: StopKind): string;
  readonly crash: CrashReporter;
  redact(line: string): string;
}

export class PageStop {
  private stopped = false;
  /** A GPU-fallback reload is under way: errors from here on are its echo. */
  recovering = false;
  private readonly files: FileProblem[] = [];
  private lastFatal = "";
  /** The card's text under its lead (a file problem that arrives later replaces the lead). */
  private body = "";
  /** The card is a stop of the game, not of this browser, GPU, device or site (which file problems do not explain). */
  private gameStopped = false;

  private readonly host: StopHost;

  constructor(host: StopHost) {
    this.host = host;
  }

  /** Every printed engine line: remembers the last fatal line and opens the card a fatal one names. */
  line(text: string): void {
    const lead = fatalLead(text);
    if (lead) this.lastFatal = this.host.redact(lead);
    const kind = classifyLine(text);
    if (kind) this.failKind(kind, text);
  }

  /** A stop from the page itself (a start error, an abort): the card its message names, else the plain one. */
  fail(message: string): void {
    if (this.over()) return;
    const kind = classifyLine(message) ?? abortKind(message) ?? (networkLost(message) ? "network" : null);
    if (kind) {
      this.failKind(kind, message);
      return;
    }
    const lead = this.lead("page", message);
    this.gameStopped = true;
    this.show(null, lead, message, null);
    this.host.announce({ kind: "page", message, ...(lead?.file ? { file: lead.file } : {}) });
    this.host.offerReport(this.host.crash.build(isAbort(message) ? "abort" : "page", message));
  }

  /** A stop that is this browser's, GPU's, device's, site's or file's: the game cannot get past it, so its loads stop. */
  unsupported(message: string, stop: StopKind): void {
    if (this.over()) return;
    const kind = stop === "file" ? null : classifyLine(message);
    if (kind) {
      this.failKind(kind, message);
      return;
    }
    this.host.stopLoads(stop);
    this.gameStopped = false;
    this.show(this.host.titleFor(stop), null, message, stop);
    this.host.announce({ kind: "page", message, stop });
    if (stop !== "file") this.host.offerReport(this.host.crash.build("page", message));
  }

  failKind(kind: ErrorKind, detail: string): void {
    if (this.over()) return;
    const card = this.host.t(ERROR_CARDS[kind]);
    const lead = this.lead(kind, detail);
    // A file problem leads the whole card; the engine's own fatal line comes under the card's sentence.
    const body = [card, lead && !lead.file ? lead.text : "", detail].filter(Boolean).join("\n\n");
    const title = ERROR_TITLES[kind];
    this.gameStopped = !OWN_CARD.includes(kind);
    this.show(title ? this.host.t(title) : null, lead?.file ? lead : null, body, null);
    // After show: the page's own ue-error listener sees the stop is over instead of starting it again.
    this.host.announce({ kind, message: detail, ...(lead?.file ? { file: lead.file } : {}) });
    this.host.offerReport(this.host.crash.build(kind, detail));
  }

  /** A file the host answered with an error or cut short; once the game stopped, it leads the card. */
  fileProblem(p: FileProblem): void {
    if (!p.path || !isOwnFile(p.path, this.host.project) || this.files.some((f) => f.path === p.path)) return;
    this.files.push(p);
    if (!this.stopped || !this.gameStopped) return;
    this.host.updateCardText(fileProblemText(this.files, this.host.t) + "\n\n" + this.body);
  }

  isStopped(): boolean {
    return this.stopped;
  }

  private over(): boolean {
    return this.stopped || this.recovering;
  }

  private show(title: string | null, lead: { text: string } | null, body: string, unsupported: StopKind | null): void {
    this.stopped = true;
    this.body = body;
    this.host.showCard({ title, text: lead ? `${lead.text}\n\n${body}` : body, unsupported });
    queueMicrotask(() => {
      this.host.endGame();
    });
  }

  /** What the card says before the error itself: a file problem, a cut-short module, or the engine's fatal line. */
  private lead(kind: ErrorKind | "page", message: string): { text: string; file?: FileProblem } | null {
    const file = this.files[0];
    if (file && !(OWN_CARD as readonly string[]).includes(kind))
      return { text: fileProblemText(this.files, this.host.t), file };
    if (truncatedModule(message)) return { text: truncatedModuleText(this.host.moduleUrl(), this.host.t) };
    if ((kind === "abort" || isAbort(message)) && this.lastFatal) return { text: this.lastFatal };
    return null;
  }
}
