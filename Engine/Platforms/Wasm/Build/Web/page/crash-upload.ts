// The crash report's wire formats (JSON, or the CrashReportClient's CR1 container) and the rules for when one is sent.
import { xmlField } from "./crash-context.ts";

/** The endpoint, when it is one a report may go to: https, or http on this machine for testing. */
export function crashEndpoint(url: string): string {
  return /^https:\/\//i.test(url) || /^http:\/\/(localhost|127\.0\.0\.1)(:\d+)?([/?#]|$)/i.test(url) ? url : "";
}

export interface ReportPolicy {
  readonly endpoint: string;
  readonly consent: "ask" | "always";
  readonly reportOutOfMemory: boolean;
  readonly reportEnsures: boolean;
}

/** Why no report is built for a stop, or null when one is (consent decides whether it is sent). */
export function noReportBecause(
  p: ReportPolicy,
  kind: string,
  args: readonly string[],
  blockFlags: number,
): string | null {
  if (!p.endpoint) return "no endpoint";
  if (kind === "out-of-memory" && !p.reportOutOfMemory) return "out of memory (ue-crash-oom 0)";
  // The machine's state (a full GPU, a blocked adapter), not the game's fault
  if (kind === "no-gpu-device") return "no graphics device";
  // The engine's crash block sets bit 0 for -nocrashreports; the page reads the switch too, for a stop before the engine.
  if (blockFlags & 1 || args.some((a) => /^-nocrashreports$/i.test(a))) return "-nocrashreports";
  return null;
}

/** An ensure (a non-fatal engine check) is reported only when the project asks and the player need not be asked. */
export const sendsEnsures = (p: ReportPolicy): boolean => !!p.endpoint && p.reportEnsures && p.consent === "always";

export interface StageBinary {
  readonly url: string;
  readonly sha256?: string;
}

/** The game's binaries a report names: the module, the symbol file for the glue, and each binary's checksum. */
export function crashBinaries(
  files: readonly StageBinary[],
  game: string,
): { files: StageBinary[]; module: string; symbols: string } {
  const base = (f: StageBinary): string => f.url.split("/").pop() ?? "";
  const wasm = files.find((f) => f.url.endsWith(".wasm"));
  const script = files.find(
    (f) => base(f) === game + ".js" || (base(f).startsWith(game + "-Wasm-") && base(f).endsWith(".js")),
  );
  return {
    files: files.slice(0, 20),
    module: wasm ? base(wasm) : "",
    symbols: script ? base(script) + ".symbols" : "",
  };
}

export interface CrashJson {
  readonly version: 3;
  readonly project: string;
  readonly kind: string;
  readonly crash_type: string;
  readonly crash_guid: string;
  readonly error_message: string;
  readonly callstack: string;
  readonly context_source: string;
  readonly files: readonly { url: string; sha256?: string }[];
  readonly symbols: string;
}

export function crashJson(
  kind: string,
  xml: string,
  project: string,
  binaries: ReturnType<typeof crashBinaries>,
): CrashJson {
  return {
    version: 3,
    project,
    kind,
    crash_type: xmlField(xml, "CrashType"),
    crash_guid: xmlField(xml, "CrashGUID"),
    error_message: xmlField(xml, "ErrorMessage"),
    callstack: xmlField(xml, "CallStack"),
    context_source: xmlField(xml, "Wasm.ContextSource") || (kind === "ensure" ? "engine" : "page"),
    files: binaries.files.map((f) => ({
      url: f.url.split("/").pop() ?? "",
      ...(f.sha256 && /^[0-9a-f]{64}$/i.test(f.sha256) ? { sha256: f.sha256 } : {}),
    })),
    symbols: binaries.symbols,
  };
}

/** The CR1 container the CrashReportClient uploads: folder, file name, then each file with its index, name and size. */
export function crashContainer(folder: string, files: readonly { name: string; data: Uint8Array }[]): Uint8Array {
  const parts: Uint8Array[] = [];
  const int = (v: number): void => {
    const b = new Uint8Array(4);
    new DataView(b.buffer).setInt32(0, v, true);
    parts.push(b);
  };
  const text = (s: string): void => {
    const b = new Uint8Array(Math.max(s.length, 260));
    for (let i = 0; i < s.length; i++) b[i] = s.charCodeAt(i) < 128 ? s.charCodeAt(i) : 63;
    int(b.length);
    parts.push(b);
  };
  parts.push(new Uint8Array([67, 82, 49])); // "CR1"
  text(folder);
  text(folder + ".uecrash");
  const sizeAt = parts.length;
  int(0);
  int(files.length);
  files.forEach((f, i) => {
    int(i);
    text(f.name);
    int(f.data.length);
    parts.push(f.data);
  });
  const total = parts.reduce((n, p) => n + p.length, 0);
  const sizePart = parts[sizeAt];
  if (sizePart) new DataView(sizePart.buffer).setInt32(0, total, true);
  const out = new Uint8Array(total);
  let at = 0;
  for (const p of parts) {
    out.set(p, at);
    at += p.length;
  }
  return out;
}

/** A zlib stream of stored (uncompressed) blocks, for a browser without CompressionStream. */
export function zlibStored(bytes: Uint8Array): Uint8Array {
  const blocks = Math.max(1, Math.ceil(bytes.length / 65535));
  const out = new Uint8Array(2 + bytes.length + blocks * 5 + 4);
  out.set([0x78, 0x01]);
  let at = 2;
  for (let i = 0; i < blocks; i++) {
    const chunk = bytes.subarray(i * 65535, (i + 1) * 65535);
    out.set(
      [
        i === blocks - 1 ? 1 : 0,
        chunk.length & 255,
        chunk.length >> 8,
        ~chunk.length & 255,
        (~chunk.length >> 8) & 255,
      ],
      at,
    );
    out.set(chunk, at + 5);
    at += 5 + chunk.length;
  }
  new DataView(out.buffer).setUint32(at, adler32(bytes), false);
  return out;
}

function adler32(bytes: Uint8Array): number {
  let a = 1;
  let b = 0;
  for (const byte of bytes) {
    a = (a + byte) % 65521;
    b = (b + a) % 65521;
  }
  return ((b << 16) | a) >>> 0;
}

/** The DataRouter query a CR1 upload carries. */
export function crcTarget(endpoint: string, xml: string): string {
  const url = new URL(endpoint);
  url.hash = "";
  const params: Record<string, string> = {
    AppID: "CrashReporter",
    AppVersion: xmlField(xml, "EngineVersion") || "Wasm-unknown",
    AppEnvironment: /^(true|1)$/i.test(xmlField(xml, "IsInternalBuild")) ? "Dev" : "Release",
    UploadType: "crashreports",
    UserID: "||",
  };
  for (const [k, v] of Object.entries(params)) url.searchParams.set(k, v);
  return url.toString();
}

/** A value that may go into a log line: no query, key or user id can pass. */
export const logToken = (s: string | null): string => (s ?? "").replace(/[^\w.:-]/g, "").slice(0, 100) || "none";

/** The endpoint as the log may show it: origin and path, never the query. */
export function endpointForLog(target: string): string {
  try {
    const u = new URL(target);
    return u.origin + u.pathname;
  } catch {
    return "none";
  }
}
