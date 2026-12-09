// The crash context a report carries: the engine's XML (or one the page writes when the engine wrote none), reduced to an
// allow-list of fields whose values match their rule. Nothing outside the list reaches the endpoint.

export const xmlEscape = (s: string): string =>
  s
    // XML 1.0 forbids these characters, so they are dropped
    .replace(/[\u0000-\u0008\u000B\u000C\u000E-\u001F\uFFFE\uFFFF]/g, "")
    .replace(/&/g, "&amp;")
    .replace(/</g, "&lt;")
    .replace(/>/g, "&gt;")
    .replace(/"/g, "&quot;")
    .replace(/'/g, "&apos;");

const UNESCAPES: Readonly<Record<string, string>> = { lt: "<", gt: ">", quot: '"', apos: "'", amp: "&" };
export const xmlUnescape = (s: string): string =>
  s.replace(/&(lt|gt|quot|apos|amp);/g, (_, name: string) => UNESCAPES[name] ?? "");

const tag = (name: string): string => name.replace(/[.*+?^${}()|[\]\\]/g, "\\$&");

export function xmlField(xml: string, name: string): string {
  const m = new RegExp(`<${tag(name)}>([^]*?)</${tag(name)}>`).exec(xml);
  return m ? xmlUnescape(m[1] ?? "") : "";
}

export const xmlSet = (xml: string, name: string, escaped: string): string =>
  xml.replace(new RegExp(`<${tag(name)}>[^]*?</${tag(name)}>`), () => `<${name}>${escaped}</${name}>`);

/** Browser traps keep their text as the error message; a script's own RuntimeError text does not. */
const TRAPS = new Set([
  "unreachable",
  "unreachable executed",
  "unreachable code should not be executed",
  "memory access out of bounds",
  "out of bounds memory access",
  "index out of bounds",
  "divide by zero",
  "integer divide by zero",
  "division by zero",
  "remainder by zero",
  "integer overflow",
  "invalid conversion to integer",
  "float unrepresentable in integer range",
  "out of bounds trunc operation",
  "null function or function signature mismatch",
  "indirect call to null",
  "indirect call signature mismatch",
  "table index is out of bounds",
  "out of bounds call_indirect",
  "call_indirect to a null table entry",
  "call_indirect to a signature that does not match",
  "operation does not support unaligned accesses",
  "data segment out of bounds",
  "array element access out of bounds",
  "dereferencing a null pointer",
  "illegal cast",
]);

/** The error message reduced to its location line ("Fatal error: [File:...] [Line: n]") or a browser trap's text. */
export function reportError(text: string): string {
  const first = (text.split("\n")[0] ?? "").trim();
  const located =
    /^(Fatal error:|Assertion failed:|Ensure condition failed:)(?: .*?)? ?(\[File:[\w ./\\:+()-]{1,300}\] \[Line: \d+\])(?:\s|$)/.exec(
      first,
    );
  if (located) return `${located[1] ?? ""} ${located[2] ?? ""}`;
  const trap = /^(?:Uncaught )?RuntimeError: (.{1,80})$/.exec(first);
  return trap && TRAPS.has((trap[1] ?? "").toLowerCase()) ? first : "";
}

const urlFile = (u: string): string =>
  u
    .replace(/[?#].*$/, "")
    .replace(/\/+$/, "")
    .split("/")
    .pop() ?? "";
const frameName = (n: string | undefined): string => (n && /^(?:async |new )?[\w$.<>[\]:~-]{1,200}$/.test(n) ? n : "");
const LOCATION = String.raw`(\S+?)(:\d+(?::\d+)?|:wasm-function\[\d+\]:0x[0-9a-f]+)`;
const V8_FRAME = new RegExp(String.raw`^at (?:(.+?) \()?(?:${LOCATION}|(<anonymous>|native))(\)?)$`, "i");
const OTHER_FRAME = new RegExp(String.raw`^(.*?)@(?:${LOCATION}|(\[(?:wasm|native) code\]))$`, "i");

/** A JavaScript stack with every URL cut to its file name and every frame not in a known shape dropped. */
export function reportStack(stack: string): string {
  return stack
    .split("\n")
    .map((raw) => reportFrame(raw.trim().replace(/\?[^\s:)]*/g, "")))
    .filter((frame): frame is string => frame !== null)
    .slice(0, 200)
    .join("\n");
}

/** A frame's location: its file name and position, or the engine's word for code with no file. */
const where = (m: RegExpExecArray): string => m[4] ?? urlFile(m[2] ?? "") + (m[3] ?? "");

/** One frame in V8's "at name (file:line:col)" or the "name@file:line:col" shape of Firefox and Safari. */
function reportFrame(line: string): string | null {
  const v8 = V8_FRAME.exec(line);
  const named = v8?.[1] !== undefined;
  // A named frame closes its parenthesis and an anonymous one has none; anything else is not a frame.
  if (v8 && named === (v8[5] === ")"))
    return named ? `at ${frameName(v8[1]) || "<function>"} (${where(v8)})` : "at " + where(v8);
  const other = OTHER_FRAME.exec(line);
  return other ? frameName(other[1]) + "@" + where(other) : null;
}

const NUM = /^-?\d{1,20}(?:\.\d{1,6})?$/;
const FLAG = /^(?:true|false|0|1)$/i;
const WORD = /^[\w .+*:()/-]{0,128}$/;
const VERSION = /^[^\s"'<>=?&]{0,256}$/;
type Rule = RegExp | ((value: string) => string);

const PCALLSTACK_LINE = /^\s*[\w.+-]{1,128}\s+0x[0-9a-f]{16} \+ [0-9a-f]{1,16}\s*$/i;

/** The allow-list (Docs/CrashReporting.md): each field kept and the rule its value must pass. */
export const REPORT_FIELDS: Readonly<Record<string, Readonly<Record<string, Rule>>>> = {
  RuntimeProperties: {
    CrashVersion: NUM,
    ExecutionGuid: /^[0-9A-F]{32}$/i,
    CrashGUID: /^UECC-\w+-[0-9A-F]{32}_\d+$/,
    IsEnsure: FLAG,
    IsStall: FLAG,
    IsAssert: FLAG,
    CrashType: WORD,
    ErrorMessage: reportError,
    CrashReporterMessage: /^(?:Attended|Unattended)?$/,
    SecondsSinceStart: NUM,
    IsInternalBuild: FLAG,
    IsPerforceBuild: FLAG,
    IsWithDebugInfo: FLAG,
    IsSourceDistribution: FLAG,
    IsUERelease: FLAG,
    IsRequestingExit: FLAG,
    GameName: WORD,
    ExecutableName: WORD,
    BuildConfiguration: WORD,
    PlatformName: WORD,
    PlatformFullName: WORD,
    PlatformNameIni: WORD,
    EngineMode: WORD,
    EngineModeEx: WORD,
    EngineVersion: VERSION,
    EngineCompatibleVersion: VERSION,
    BuildVersion: VERSION,
    Symbols: VERSION,
    CrashDumpMode: NUM,
    NumMinidumpFramesToIgnore: NUM,
    "MemoryStats.*": NUM,
    CallStack: reportStack,
    PCallStack: (v) =>
      "\n" +
      v
        .split("\n")
        .filter((l) => PCALLSTACK_LINE.test(l))
        .join("\n") +
      "\n",
    PCallStackHash: /^(?:[0-9A-F]{40})?$/i,
  },
  PlatformProperties: {
    "Wasm.Module": WORD,
    "Wasm.Symbols": WORD,
    "Wasm.ContextSource": WORD,
    "Wasm.PageKind": WORD,
    "Wasm.JsThread": WORD,
    "Wasm.Browser": WORD,
    "Wasm.Pointer64": NUM,
    "Wasm.IsGameThread": NUM,
    "Wasm.IsOutOfMemory": NUM,
    "Wasm.HeapBytes": NUM,
    "Wasm.HeapMaxBytes": NUM,
  },
  EngineData: { "RHI.RHIName": WORD, "RHI.FeatureLevel": WORD },
};

function ruleFor(fields: Readonly<Record<string, Rule>>, name: string): Rule | null {
  if (Object.hasOwn(fields, name)) return fields[name] ?? null;
  return name.startsWith("MemoryStats.") ? (fields["MemoryStats.*"] ?? null) : null;
}

function keep(rule: Rule, value: string): string | null {
  if (typeof rule === "function") return rule(value);
  return rule.test(value) ? value : null;
}

/** The context with only the allow-listed fields whose values pass their rule; GameData is always empty. */
export function allowListed(xml: string): string {
  const out = ['<?xml version="1.0" encoding="UTF-8"?>', "<FGenericCrashContext>"];
  for (const [section, fields] of Object.entries(REPORT_FIELDS)) {
    out.push(`<${section}>`);
    const body = new RegExp(`<${section}>([^]*?)</${section}>`).exec(xml)?.[1] ?? "";
    for (const m of body.matchAll(/<([\w.]+)>([^<]*)<\/\1>/g)) {
      const name = m[1] ?? "";
      const rule = ruleFor(fields, name);
      const kept = rule ? keep(rule, xmlUnescape(m[2] ?? "")) : null;
      if (kept !== null) out.push(`<${name}>${xmlEscape(kept)}</${name}>`);
    }
    out.push(`</${section}>`);
  }
  out.push("<GameData>", "</GameData>", "</FGenericCrashContext>", "");
  return out.join("\n");
}

/** The wasm code offsets of a stack ("wasm-function[12]:0x1a2b"), as the symbolizer reads them. */
export const stackOffsets = (stack: string): bigint[] =>
  [...stack.matchAll(/wasm-function\[\d+\]:0x([0-9a-f]+)/gi)].map((m) => BigInt("0x" + (m[1] ?? "0")));

/** The portable call stack: one "<module> 0x0000000000000000 + <offset>" line per frame. */
export function portableStack(offsets: readonly bigint[], module: string): string {
  const name = xmlEscape(module || "game.wasm");
  const lines = offsets.map((o) => `${name}  0x0000000000000000 + ${o.toString(16).padEnd(16)}`);
  return offsets.length ? `<PCallStack>\n${lines.join("\n")}\n</PCallStack>` : "<PCallStack></PCallStack>";
}

/** The bytes PCallStackHash is the SHA-1 of: each offset as a little-endian 64-bit word. */
export function offsetBytes(offsets: readonly bigint[]): Uint8Array {
  const bytes = new Uint8Array(offsets.length * 8);
  const view = new DataView(bytes.buffer);
  offsets.forEach((o, i) => {
    view.setBigUint64(i * 8, o, true);
  });
  return bytes;
}

/** The crash type a page-built context names for the card it opened. */
const PAGE_CRASH_TYPES: Readonly<Record<string, string>> = {
  "out-of-memory": "OutOfMemory",
  "device-lost": "GPUCrash",
};

export interface PageContextFacts {
  readonly kind: string;
  readonly guid: string;
  readonly project: string;
  readonly game: string;
  readonly message: string;
  readonly stack: string;
  readonly portable: string;
  readonly hash: string;
  readonly secondsSinceStart: number;
}

/** The context the page writes when the engine wrote none (a trap before the engine's handler ran). */
export function pageContext(f: PageContextFacts): string {
  const field = (name: string, value: string): string => `<${name}>${value}</${name}>`;
  return [
    '<?xml version="1.0" encoding="UTF-8"?>',
    "<FGenericCrashContext>",
    "<RuntimeProperties>",
    field("CrashVersion", "3"),
    field("CrashGUID", f.guid),
    field("IsEnsure", "false"),
    field("IsAssert", "false"),
    field("CrashType", PAGE_CRASH_TYPES[f.kind] ?? "Crash"),
    field("ErrorMessage", xmlEscape(f.message)),
    field("GameName", "UE-" + xmlEscape(f.project)),
    field("ExecutableName", xmlEscape(f.game)),
    field("SecondsSinceStart", String(f.secondsSinceStart)),
    field("MemoryStats.bIsOOM", f.kind === "out-of-memory" ? "1" : "0"),
    field("PlatformName", "Wasm"),
    field("PlatformNameIni", "Wasm"),
    field("CallStack", xmlEscape(f.stack)),
    f.portable,
    field("PCallStackHash", f.hash),
    "</RuntimeProperties>",
    "<PlatformProperties>",
    "</PlatformProperties>",
    "</FGenericCrashContext>",
    "",
  ].join("\n");
}

/** Sets the page's own PlatformProperties fields, replacing any the context already had. */
export function withPageFields(xml: string, fields: readonly (readonly [string, string])[]): string {
  let out = xml;
  for (const [name] of fields) out = out.replace(new RegExp(`<${tag(name)}>[^<]*</${tag(name)}>\\n?`, "g"), "");
  const extra = fields.map(([k, v]) => `<${k}>${xmlEscape(v)}</${k}>\n`).join("");
  return out.includes("</PlatformProperties>")
    ? out.replace("</PlatformProperties>", () => extra + "</PlatformProperties>")
    : out;
}

/** A random crash id in the engine's form. */
export const crashGuid = (random: Uint8Array): string =>
  "UECC-Wasm-" +
  [...random]
    .map((b) => b.toString(16).padStart(2, "0"))
    .join("")
    .toUpperCase() +
  "_0000";
