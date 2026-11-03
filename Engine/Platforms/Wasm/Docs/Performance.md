# Wasm performance

## The two renderer tiers

| Tier | Shader platform | Renderer | Picked for |
|---|---|---|---|
| Mobile | `SP_WEBGPU_ES3_1` | the mobile renderer (forward) | every WebGPU GPU; Firefox (no subgroups); slower GPUs |
| Desktop | `SP_WEBGPU_SM5` | the deferred renderer: GPU Scene, software Lumen (Medium is the validated level), distance fields, TSR | GPUs with `subgroups`, `clip-distances`, `texture-formats-tier2` that pass the page's GPU check (0.42 ms per draw or faster: an NVIDIA L4 and up) |

Cook the desktop tier with **Target desktop tier** (`bTargetDesktopTier=True`); one cook serves both, and `wasm-tiers.json`
tells the page. The pick: `?tier=desktop|mobile` in the link, then a game's own saved choice
(`localStorage ue.<project>.renderer`), then the GPU check. The mobile tier's first start is Low on slow GPUs and High on fast
ones; a game menu's choice stands afterwards.

## Frame pacing

The RHI keeps the CPU at most a few frames ahead of the GPU (`-WebGPUGpuPacingSlack=<n>`, default 4). On EMA L4 hosts pacing
roughly doubled frame rate on both tiers against no slack (gpu lane, 2026-11-01). Measure with `t.MaxFPS=0` and `r.VSync=0`
(`-dpcvars=`), and only compare runs made in one session on one machine: browsers and hosts drift.

## Threads

The game runs on a pthread (`PROXY_TO_PTHREAD`), with a pool of Web Workers made at start
(`2*max(2, min(cores-4, 12))+32`): Chrome stops at about 76 Workers, so the task graph creates threads on demand
(`-TaskGraphUseDynamicThreadCreation=1 -oversubscriptionratio=1` in the page's default `ue-args`). Threads need a
cross-origin isolated page ([Deploy.md](Deploy.md)).

## Memory

wasm64 (Memory64) with a 1 GB initial and a 4 GB maximum heap (`WasmTargetRules`), the `emmalloc` allocator by default
(smaller peaks than mimalloc in long runs). The page reports memory with the harness's `--mem-every`.

## Start-up

The boot phases are in the markers (`UE_RUN BOOT ...`). What moves them: the bytes before READY (trim, relayout, Brotli on
the wire), the wasm compile (streaming, so `application/wasm` matters), shader pipelines on first use (prewarm lists), and
the service worker's cache on the second visit. `webrun.py run --profile pair --net 50mbit` measures a cold and a warm load
on one origin.
