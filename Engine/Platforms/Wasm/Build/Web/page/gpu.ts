// What the WebGPU adapter offers and whether the game can run on it: the one adapter request at start, and the pure
// decisions it feeds (facts in, a problem id out; messages.ts words it).
import { numberOf } from "./config.ts";
import type { Device } from "./device.ts";
import { gpuMessage, noAdapterMessage, WARNINGS } from "./messages.ts";
import type { PageRuntime } from "./runtime.ts";

export interface AdapterSummary {
  readonly vendor: string;
  readonly architecture: string;
  readonly device: string;
  readonly description: string;
  /** A software adapter (no GPU). */
  readonly fallback: boolean;
  readonly features: readonly string[];
  readonly limits: Readonly<Record<string, number>>;
  /** Intel's integrated GPUs (not Arc); null when the adapter does not say. */
  readonly integrated: boolean | null;
}

export interface AdapterInfoLike {
  readonly vendor?: string;
  readonly architecture?: string;
  readonly device?: string;
  readonly description?: string;
  readonly isFallbackAdapter?: boolean;
}

export function summarizeAdapter(
  info: AdapterInfoLike,
  features: Iterable<string>,
  limits: Readonly<Record<string, number>>,
): AdapterSummary {
  const vendor = info.vendor ?? "";
  const architecture = info.architecture ?? "";
  return {
    vendor,
    architecture,
    device: info.device ?? "",
    description: info.description ?? "",
    fallback: info.isFallbackAdapter === true,
    features: [...features].sort(),
    limits,
    integrated: integratedOf(vendor.toLowerCase(), architecture.toLowerCase()),
  };
}

function integratedOf(vendor: string, architecture: string): boolean | null {
  if (vendor === "intel") return !/hpg|alchemist|battlemage/.test(architecture);
  if (vendor === "nvidia") return false;
  return null;
}

/** The RHI's own floor: its shaders bind this many storage buffers per stage. */
export const ENGINE_MIN_LIMITS: Readonly<Record<string, number>> = { maxStorageBuffersPerShaderStage: 9 };

export type GpuProblem =
  | { readonly id: "no-bc"; readonly handheld: boolean; readonly hasAstc: boolean }
  | { readonly id: "missing-formats"; readonly missing: readonly string[] }
  | { readonly id: "short-limits"; readonly short: readonly (readonly [string, number, number])[] }
  | { readonly id: "phone-build"; readonly missing: readonly string[] };

const BC = "texture-compression-bc";
const ASTC = "texture-compression-astc";

/** The first reason this adapter cannot run the game's textures and shaders, or null. */
export function adapterProblem(
  adapter: AdapterSummary,
  required: readonly string[],
  device: Device,
): GpuProblem | null {
  const has = (f: string): boolean => adapter.features.includes(f);
  const missing = required.filter((f) => !has(f));
  const handheld = device.os === "Android" || device.os === "iOS";
  // A desktop on an ASTC-only stage has the BC twin of every missing feature: the host staged the phone build.
  const phoneBuild =
    !handheld &&
    missing.length > 0 &&
    !required.some((f) => f.startsWith(BC)) &&
    missing.every((f) => f.startsWith(ASTC) && has(f.replace(ASTC, BC)));
  if (missing.length && !phoneBuild) {
    return missing.includes(BC) ? { id: "no-bc", handheld, hasAstc: has(ASTC) } : { id: "missing-formats", missing };
  }
  const short = Object.entries(ENGINE_MIN_LIMITS)
    .filter(([k, need]) => (adapter.limits[k] ?? need) < need)
    .map(([k, need]) => [k, adapter.limits[k] ?? 0, need] as const);
  if (short.length) return { id: "short-limits", short };
  return phoneBuild ? { id: "phone-build", missing } : null;
}

export type Rendering = "none" | "software" | "hardware" | "unknown";

const SOFTWARE_RENDERER =
  /swiftshader|llvmpipe|softpipe|lavapipe|(microsoft )?basic render driver|\bwarp\b|software (rasterizer|renderer|adapter)|gdi generic/i;
/** Names a browser reports in place of the real one. */
export const HIDDEN_RENDERER = /^(webkit webgl|mozilla|generic renderer)$/i;

/** How WebGL draws (when WebGPU found no adapter): it tells hardware acceleration turned off from a blocked GPU. */
export interface WebGlProbe {
  /** The WebGL renderer string ("" when hidden), or null when the page got no WebGL context at all. */
  readonly renderer: string | null;
  /** A context that refuses a major performance caveat could be made (null: not asked). */
  readonly fastContext: boolean | null;
}

export function classifyRendering(probe: WebGlProbe): { rendering: Rendering; name: string } {
  if (probe.renderer === null) return { rendering: "none", name: "" };
  const software = SOFTWARE_RENDERER.exec(probe.renderer);
  if (software) return { rendering: "software", name: software[0] };
  if (probe.renderer && !HIDDEN_RENDERER.test(probe.renderer))
    return { rendering: "hardware", name: gpuName(probe.renderer) };
  if (probe.fastContext === null) return { rendering: "unknown", name: "" };
  return { rendering: probe.fastContext ? "unknown" : "software", name: "" };
}

/** "ANGLE (NVIDIA, NVIDIA GeForce RTX 3080 (0x2206) Direct3D11 ...)" -> "NVIDIA GeForce RTX 3080". */
export function gpuName(renderer: string): string {
  const angle = /^ANGLE \((.*)\)$/.exec(renderer);
  const device = angle ? (angle[1]?.split(", ")[1] ?? angle[1] ?? "") : renderer;
  const name = device
    .replace(/ \(0x[0-9a-f]+\).*$/i, "")
    .replace(/ (Direct3D|OpenGL|Vulkan|Metal)\b.*$/, "")
    .trim();
  return name || renderer;
}

export type WarningId = "mobile" | "memory" | "cpus" | "integrated" | "software";

export interface WarningFacts {
  readonly device: Device;
  readonly warnMobile: boolean;
  readonly deviceMemoryGb: number | null;
  readonly minMemoryGb: number;
  readonly cpus: number;
  readonly minCpus: number;
  readonly adapter: AdapterSummary | null;
}

/** Things that let the game start but may make it run badly; logged, never a stop. */
const WARNING_RULES: readonly (readonly [WarningId, (f: WarningFacts) => boolean])[] = [
  ["mobile", (f) => f.device.mobile && f.warnMobile],
  ["memory", (f) => f.deviceMemoryGb !== null && f.minMemoryGb > 0 && f.deviceMemoryGb < f.minMemoryGb],
  ["cpus", (f) => f.minCpus > 0 && f.cpus < f.minCpus],
  ["integrated", (f) => f.adapter?.integrated === true && f.device.os === "Windows"],
  ["software", (f) => f.adapter?.fallback === true],
];

export const warningsOf = (f: WarningFacts): WarningId[] =>
  WARNING_RULES.filter(([, applies]) => applies(f)).map(([id]) => id);

// The adapter request.
/** WebGPU limits are getters on the adapter's prototype; copy the numeric ones. */
function limitsOf(limits: object): Record<string, number> {
  const out: Record<string, number> = {};
  for (const key in limits) {
    const value = (limits as Record<string, unknown>)[key];
    if (typeof value === "number") out[key] = value;
  }
  return out;
}

/** The adapter's summary, or null after a stop (no adapter, or one the game cannot use). */
export async function probeGpu(rt: PageRuntime): Promise<AdapterSummary | null> {
  const adapter = await rt.host.requestAdapter().catch((error: unknown) => {
    rt.step("gpu", "warn", "none usable");
    rt.stop.unsupported(rt.t("The browser refused a WebGPU adapter:") + " " + String(error), "gpu");
    return "refused" as const;
  });
  if (adapter === "refused") return null;
  if (!adapter) {
    noAdapter(rt);
    return null;
  }
  const summary = summarizeAdapter(adapter.info ?? {}, adapter.features, limitsOf(adapter.limits));
  const formats = rt.config.settings["ue-texture-formats"]
    .split(",")
    .map((f) => f.trim())
    .filter(Boolean);
  const problem = adapterProblem(summary, formats, rt.device);
  rt.step("gpu", problem ? "warn" : "done", gpuLabel(summary));
  if (problem) {
    rt.stop.unsupported(gpuMessage(problem, rt.words), problem.id === "phone-build" ? "site" : "gpu");
    return null;
  }
  for (const id of warningsOf(warningFacts(rt, summary))) rt.host.log("WEB_COMPAT warning: " + WARNINGS[id]);
  return summary;
}

function gpuLabel(a: AdapterSummary): string {
  const name = [a.vendor, a.architecture, a.device || a.description].filter(Boolean).join(" ");
  return (name || "the browser does not name it") + (a.integrated ? ", integrated" : "");
}

function warningFacts(rt: PageRuntime, adapter: AdapterSummary): Parameters<typeof warningsOf>[0] {
  const s = rt.config.settings;
  return {
    device: rt.device,
    warnMobile: s["ue-mobile"] === "warn",
    deviceMemoryGb: rt.host.facts.deviceMemoryGb,
    minMemoryGb: numberOf(s, "ue-min-memory-gb"),
    cpus: rt.host.facts.cpus,
    minCpus: numberOf(s, "ue-min-cpus"),
    adapter,
  };
}

/** No adapter: WebGL's renderer tells hardware acceleration turned off from a GPU the browser blocked. */
function noAdapter(rt: PageRuntime): void {
  // iOS gives WebGL a hidden renderer, so the probe would say nothing there.
  const probe = rt.device.os === "iOS" ? { renderer: "", fastContext: null } : rt.host.probeWebGl();
  const seen = classifyRendering(probe);
  rt.host.log(`WEB_COMPAT no adapter: rendering ${seen.rendering}${probe.renderer ? ` (${probe.renderer})` : ""}`);
  rt.rendering = seen.rendering;
  rt.step("gpu", "warn", "none usable");
  rt.stop.unsupported(noAdapterMessage(seen.rendering, seen.name, rt.words), rt.device.linux ? "browser" : "gpu");
}
