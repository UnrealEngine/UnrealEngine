# Debugging an Wasm build

## Where the log goes

- **The browser console** (F12): the engine's log in Development, the page's lines, and the run markers
  `UE_RUN BOOT <phase> <ms>` (`page`, `wasm_compiled`, `runtime_ready`, `engine_preinit`, `engine_init`, `map_loaded`,
  `first_frame`, `ready`), `UE_RUN READY`, `UE_RUN DONE <code>`, `UE_RUN ERROR <json>`. They are printed in Shipping too.
- **Page events** on `window`: `ue-progress`, `ue-first-frame`, `ue-ready`, `ue-error`, `ue-exit`
  ([PageContract.md](PageContract.md)).
- **The harness** loads a stage in Chrome, keeps the console, the markers, the frame log and screenshots, and writes
  `result.json`:

```bat
python Engine\Platforms\Wasm\Build\Tools\web\webrun.py run --stage <stage>\Wasm --fixture boot --out <dir>
python Engine\Platforms\Wasm\Build\Tools\web\webrun.py run --stage <stage>\Wasm --fixture idle --out <dir>   :: frame times
```

Fixtures: `boot`, `idle`, `perf`, `soak`, `page`, `reload`, `smoke` (`Engine/Extras/AgentTools/run/fixtures.json`; a project
adds its own with `--fixtures <file>`, including scripted input steps: keys, mouse, screenshots).

## Game arguments

Development pages take UE switches from the link: `index.html?args=-WebGPUStats=60%20-dpcvars=t.MaxFPS=0`. The page puts
them after the project's own (`ue-args`); a first token naming a map loads that map.

## Crash stacks and symbols

Development links keep no wasm name section, so a stack shows function indexes. Either link with names (the UBT switch for
profiling functions in the game's target) or symbolize afterwards with the symbol map from `<stage>-Debug`:

```bat
python Engine\Platforms\Wasm\Build\Tools\deploy\symbolize.py --symbols <stage>-Debug\<Project>\Binaries\Wasm\<Game>.js.symbols stack.txt
```

## WebGPU

| Switch | What |
|---|---|
| `-WebGPUStats=<frames>` | draw, pipeline and bind-group counts and executor time every N frames |
| `-WebGPUTraceFrame=<frame>` / `-WebGPUTraceDump=` | one frame's command trace |
| `-WebGPUPipelineLog`, `-WebGPUPipelineTimes`, `-WebGPUSyncPipelines` | pipeline creation (first-use hitches) |
| `-WebGPUGPUTime`, `-WebGPUTimestamps=` | GPU timings (timestamp queries where the browser allows) |
| `-WebGPUSM5` / `-WebGPUNoSM5` | ask for the desktop or the mobile tier (the page's `?tier=desktop|mobile` does the same before load). The desktop tier is not forced: the page keeps the mobile tier on a stage cooked without the desktop tier or a GPU without `subgroups`, `clip-distances` and `texture-formats-tier2`, and the RHI stays on the mobile tier if the device's limits fall short |
| `-WebGPUNoGpuPacing`, `-WebGPUGpuPacingSlack=<n>` | frame pacing (default slack 4) |
| `-WebGPUDumpTexture=`, `-WebGPUDumpBuffer=` | read a resource back |

`chrome://gpu` shows whether WebGPU is on and which adapter it uses. Shader errors print the WGSL and Tint's message.

## Native first

Most engine problems reproduce in a Win64 build of the same project; a crash in game code is faster to find there. Web-only
problems (threads, memory, loading, WebGPU) are what the switches above are for.
