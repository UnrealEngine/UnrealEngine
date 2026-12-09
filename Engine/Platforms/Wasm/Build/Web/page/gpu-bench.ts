// The GPU check: a full-screen fragment pass timed on the GPU, which places this GPU against the tiers' classes and, with
// ue-gpucheck on, picks the starting resolution. The pure reducers come first; runGpuBench is the only part that draws.

/** Rounds after the warm-up, and draws per round. */
export const ROUNDS = 5;
export const DRAWS = 6;
/** A timestamp span longer than the wall time by more than this is stale (some drivers freeze the begin stamp). */
export const STALE_MARGIN_MS = 1;

export type Timer = "timestamp" | "wall" | "wall (stale timestamps)";

export interface BenchResult {
  /** ms per draw of the fastest round (0: no reading). */
  readonly ms: number;
  readonly timer: Timer;
  readonly samples: readonly number[];
}

/** One round's ms per draw: the GPU's own span when it is believable, else the wall time. */
export function roundMs(wallMs: number, spanMs: number | null): { ms: number; stale: boolean } {
  if (spanMs === null) return { ms: wallMs / DRAWS, stale: false };
  if (spanMs > wallMs + STALE_MARGIN_MS) return { ms: wallMs / DRAWS, stale: true };
  return { ms: (spanMs > 0 ? spanMs : wallMs) / DRAWS, stale: false };
}

/** The fastest round: a busy GPU slows some rounds, never speeds one up. Mostly-zero rounds are no reading. */
export function fastest(samples: readonly number[]): number {
  const real = samples.filter((x) => x > 0);
  return real.length && real.length * 2 >= samples.length ? Math.min(...real) : 0;
}

export function benchResult(rounds: readonly { ms: number; stale: boolean }[], timed: boolean): BenchResult {
  const samples = rounds.map((r) => Number(r.ms.toFixed(3)));
  const timer: Timer = rounds.some((r) => r.stale) ? "wall (stale timestamps)" : timed ? "timestamp" : "wall";
  return { ms: Number(fastest(samples).toFixed(3)), timer, samples };
}

/** The resolution steps (screen percentage) and the model that maps a draw's cost to the one that fits a frame budget. */
const RESOLUTION_STEPS = [72.9, 85, 100, 115, 133];
const SCENE_FACTOR = 9;
const BUDGET_MS = 6;

export function screenPercentage(ms: number): number | null {
  if (!(ms > 0)) return null;
  const fit = (RESOLUTION_STEPS[0] ?? 0) * Math.sqrt(BUDGET_MS / (SCENE_FACTOR * ms));
  return RESOLUTION_STEPS.filter((step) => step <= fit).pop() ?? RESOLUTION_STEPS[0] ?? null;
}

/** The parts of WebGPU the check uses (TypeScript's DOM types do not include WebGPU). */
export interface BenchAdapter {
  readonly features: { has(name: string): boolean };
  requestDevice(descriptor: { requiredFeatures: string[] }): Promise<BenchDevice>;
}
export interface BenchDevice {
  readonly queue: { submit(buffers: unknown[]): void; onSubmittedWorkDone(): Promise<void> };
  createTexture(d: object): { createView(): unknown };
  createShaderModule(d: { code: string }): unknown;
  createRenderPipelineAsync(d: object): Promise<unknown>;
  createQuerySet(d: object): unknown;
  createBuffer(d: object): BenchBuffer;
  createCommandEncoder(): BenchEncoder;
  destroy(): void;
}
export interface BenchBuffer {
  mapAsync(mode: number): Promise<void>;
  getMappedRange(): ArrayBuffer;
  unmap(): void;
}
export interface BenchEncoder {
  beginRenderPass(d: object): { setPipeline(p: unknown): void; draw(n: number): void; end(): void };
  resolveQuerySet(q: unknown, first: number, count: number, b: BenchBuffer, offset: number): void;
  copyBufferToBuffer(a: BenchBuffer, ao: number, b: BenchBuffer, bo: number, size: number): void;
  finish(): unknown;
}

const SHADER = `
@vertex fn vs(@builtin(vertex_index) i: u32) -> @builtin(position) vec4f {
  let p = vec2f(f32((i << 1u) & 2u), f32(i & 2u));
  return vec4f(p * 2.0 - 1.0, 0.0, 1.0);
}
@fragment fn fs(@builtin(position) c: vec4f) -> @location(0) vec4f {
  var v = vec3f(c.xy * 0.001, 0.5);
  for (var k = 0; k < 48; k++) {
    v = fract(sin(v.yzx * 12.9898 + v.zxy * 78.233) * 43758.5453) * 0.5 + v * 0.5;
    v = fma(v, vec3f(1.0001), vec3f(0.0001));
  }
  return vec4f(v, 1.0);
}`;

/** WebGPU's usage bits, by value (the page has no GPUTextureUsage types). */
const USAGE = { renderAttachment: 0x10, queryResolve: 0x200, copySrc: 0x4, copyDst: 0x8, mapRead: 0x1 } as const;

export async function runGpuBench(adapter: BenchAdapter, now: () => number): Promise<BenchResult> {
  const timed = adapter.features.has("timestamp-query");
  const device = await adapter.requestDevice({ requiredFeatures: timed ? ["timestamp-query"] : [] });
  try {
    const target = device.createTexture({ size: [1920, 1080], format: "rgba8unorm", usage: USAGE.renderAttachment });
    const module = device.createShaderModule({ code: SHADER });
    const pipeline = await device.createRenderPipelineAsync({
      layout: "auto",
      vertex: { module, entryPoint: "vs" },
      fragment: { module, entryPoint: "fs", targets: [{ format: "rgba8unorm" }] },
      primitive: { topology: "triangle-list" },
    });
    const stamps = timed ? timestampReader(device) : null;
    const rounds: { ms: number; stale: boolean }[] = [];
    for (let round = 0; round <= ROUNDS; round++) {
      const encoder = device.createCommandEncoder();
      const pass = encoder.beginRenderPass({
        colorAttachments: [{ view: target.createView(), loadOp: "clear", storeOp: "store" }],
        ...(stamps ? { timestampWrites: stamps.writes } : {}),
      });
      pass.setPipeline(pipeline);
      for (let d = 0; d < DRAWS; d++) pass.draw(3);
      pass.end();
      stamps?.resolve(encoder);
      const start = now();
      device.queue.submit([encoder.finish()]);
      await device.queue.onSubmittedWorkDone();
      const wall = now() - start;
      const span = stamps ? await stamps.read() : null;
      if (round > 0) rounds.push(roundMs(wall, span)); // round 0 warms up the pipeline
    }
    return benchResult(rounds, timed);
  } finally {
    device.destroy();
  }
}

function timestampReader(device: BenchDevice): {
  writes: object;
  resolve: (e: BenchEncoder) => void;
  read: () => Promise<number>;
} {
  const querySet = device.createQuerySet({ type: "timestamp", count: 2 });
  const resolved = device.createBuffer({ size: 16, usage: USAGE.queryResolve | USAGE.copySrc });
  const readable = device.createBuffer({ size: 16, usage: USAGE.mapRead | USAGE.copyDst });
  return {
    writes: { querySet, beginningOfPassWriteIndex: 0, endOfPassWriteIndex: 1 },
    resolve: (encoder) => {
      encoder.resolveQuerySet(querySet, 0, 2, resolved, 0);
      encoder.copyBufferToBuffer(resolved, 0, readable, 0, 16);
    },
    read: async () => {
      await readable.mapAsync(1);
      const [begin = 0n, end = 0n] = new BigUint64Array(readable.getMappedRange());
      readable.unmap();
      return Number(end - begin) / 1e6;
    },
  };
}
