// The stage lists UAT writes: wasm-cache.json (what the service worker stores) and wasm-manifest.json (engine mounts).
import { MANIFESTS } from "./contract.gen.ts";

export type Tier = (typeof MANIFESTS.tiers)[number];

export interface CacheEntry {
  readonly url: string;
  readonly size: number;
  readonly sha256: string;
  /** SHA-256 of each PIECE_BYTES slice, in order; the last piece may be shorter. */
  readonly pieces: readonly string[];
  readonly br?: number;
  readonly code?: string;
  readonly late?: boolean;
  readonly tier?: Tier;
  readonly cold?: boolean;
}

export type CacheList = { readonly kind: "files"; readonly files: readonly CacheEntry[] } | { readonly kind: "off" };

export const PIECE_BYTES = MANIFESTS.cacheEntry.pieceBytes;

export class ManifestError extends Error {}

const SHA256 = /^[0-9a-f]{64}$/;

/** Parses wasm-cache.json. Throws ManifestError naming the first bad entry. */
export function parseCacheList(json: unknown): CacheList {
  if (isKillSwitch(json)) {
    return { kind: "off" };
  }
  if (!Array.isArray(json)) {
    throw new ManifestError("wasm-cache.json is neither a list nor the kill switch");
  }
  return { kind: "files", files: json.map((entry, i) => parseEntry(entry, i)) };
}

function isKillSwitch(json: unknown): boolean {
  return typeof json === "object" && json !== null && !Array.isArray(json) && (json as { sw?: unknown }).sw === "off";
}

const isSha256 = (v: unknown): boolean => typeof v === "string" && SHA256.test(v);
const isSize = (v: unknown): boolean => typeof v === "number" && Number.isSafeInteger(v) && v >= 0;
const isTier = (v: unknown): boolean => v === undefined || (MANIFESTS.tiers as readonly unknown[]).includes(v);

/** Each rule a cache entry must pass, with the message for the first one it fails. */
const ENTRY_RULES: readonly (readonly [string, (e: Record<string, unknown>) => boolean])[] = [
  ["url missing", (e) => typeof e["url"] === "string" && e["url"] !== ""],
  ["size is not a whole number of bytes", (e) => isSize(e["size"])],
  ["sha256 is not 64 hex digits", (e) => isSha256(e["sha256"])],
  ["pieces is not a list of sha256 values", (e) => Array.isArray(e["pieces"]) && e["pieces"].every(isSha256)],
  ["piece count does not match size", (e) => (e["pieces"] as unknown[]).length === pieceCount(e["size"] as number)],
  ["unknown tier", (e) => isTier(e["tier"])],
];

function parseEntry(value: unknown, index: number): CacheEntry {
  if (typeof value !== "object" || value === null) {
    throw new ManifestError(`wasm-cache.json entry ${String(index)}: not an object`);
  }
  const entry = value as Record<string, unknown>;
  const failed = ENTRY_RULES.find(([, ok]) => !ok(entry));
  if (failed) {
    throw new ManifestError(`wasm-cache.json entry ${String(index)}: ${failed[0]}`);
  }
  return entry as unknown as CacheEntry;
}

/** Number of pieces a file of this size is hashed in. An empty file still has one (empty) piece. */
export function pieceCount(size: number): number {
  return Math.max(1, Math.ceil(size / PIECE_BYTES));
}

/** Byte range [start, end) of piece `index` in a file of `size` bytes. */
export function pieceRange(size: number, index: number): { start: number; end: number } {
  const start = index * PIECE_BYTES;
  return { start, end: Math.min(size, start + PIECE_BYTES) };
}
