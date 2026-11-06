# Wasm (WebAssembly + WebGPU) in UE 5.9

The Wasm platform builds a project into a web page: a `.wasm` game (emscripten, wasm64 with threads), a WebGPU renderer with
two tiers, and a page that loads, caches and starts it. This folder is the user guide; the pages below go deeper.

**What Preview 1 supports.**

- **Two renderer tiers, both on the mobile renderer, each its own shader platform:** mobile forward (`SP_WEBGPU_ES3_1`,
  for phones and low-end GPUs) and mobile deferred (`SP_WEBGPU_ES3_1_DEFERRED`, for desktop-class GPUs). The forward
  tier is cooked by default; a project sets `bTargetMobileDeferredTier=True` to cook the deferred tier too, and the page
  then picks deferred on desktop-class GPUs and forward elsewhere (phones). See GettingStarted.md section 9 first.
- **The desktop tier is experimental and not part of Preview 1:** `SP_WEBGPU_SM5` (the deferred renderer, and with it
  Lumen on the web) stays in the engine behind `bTargetDesktopTier`, off by default.
- **A C++ project, an engine with the web libraries, and an agent:** shipping a game on the web in Preview 1 takes an
  agent (an LLM coding assistant) doing the work with the skills this platform ships (`Skills/web-deploy`, the trim
  skill). Preview 1's web needs a C++ project and an engine that has the web libraries: the installed (Launcher) build
  from this preview on (it ships the Wasm prebuilt libraries and headers), or a source build. A content-only
  (Blueprint-only) project is not supported for the web in this preview and needs one C++ class added.

| Page | What it covers |
|---|---|
| [GettingStarted.md](GettingStarted.md) | start here: the tiers, setup, building, running locally, fast iteration, hosting, multiplayer and troubleshooting, step by step |
| [README.md](README.md) | install, build, cook, package, run, deploy, debug: the whole path in one page |
| [Shipping.md](Shipping.md) | Development vs Shipping, what gets staged, the debug folder, download size |
| [Deploy.md](Deploy.md) | putting a stage on a static host: headers, Brotli, COOP/COEP, the service worker, `-deploy` |
| [Debugging.md](Debugging.md) | logs, markers, symbols, WebGPU traces, the harness |
| [Performance.md](Performance.md) | frame pacing, threads, the two renderer tiers, start-up time |
| [SupportMatrix.md](SupportMatrix.md) | browsers, GPUs, operating systems, phones |
| [Networking.md](Networking.md) | HTTP, sockets, multiplayer, cross-origin rules |
| [Troubleshooting.md] | known traps of the web platform, by symptom |
| [PageContract.md](PageContract.md) | the page's settings, query parameters, events, console lines and hooks |
| [THIRD-PARTY.md](THIRD-PARTY.md) | third-party code in the web kit and its licences |

Agents: the `web-deploy` skill (`Engine/Platforms/Wasm/Skills/web-deploy/SKILL.md`) is this guide as steps, with scripts.
Download size has its own skill: `Engine/Extras/AgentTools/Skills/unreal-trim/SKILL.md`.

## 1. Install

- **Engine:** UE 5.9 with the web libraries (Windows host): the installed (Launcher) build from this preview on, or a
  source build with `Engine/Platforms/Wasm`.
- **An agent:** an LLM coding assistant that reads this guide and follows the `web-deploy` skill. Preview 1's web path
  is written for an agent doing the work, with a person reviewing.
- **emscripten 6.0.10** (`Config/Wasm_SDK.json`; no other version is accepted). UBT and the editor look in this order:
  `WASM_EMSDK_ROOT`, `EMSDK`, then `$(UE_SDKS_ROOT)/HostWin64/Wasm/6.0.10`. To install: clone emsdk, `emsdk install 6.0.10`,
  `emsdk activate 6.0.10`, set `WASM_EMSDK_ROOT` to that folder, restart the editor (it reads the variable at start).
- **A browser with WebGPU:** desktop Chrome or Edge (see [SupportMatrix.md](SupportMatrix.md)).
- **Python 3** for the tools under `Build/Tools` (the engine's own `Engine/Binaries/ThirdParty/Python3/Win64/python.exe` works;
  the harness also needs Playwright, `Build/Tools/web/requirements.txt`).

## 2. Make a project that runs on the web

Any C++ project can target Wasm, from the installed build or a source build. A content-only (Blueprint-only) project is
not supported for the web in this preview and needs one C++ class added first. In the editor: **Project Settings >
Platforms > Wasm** holds every web option (section `/Script/WasmTargetPlatform.WasmTargetSettings` in
`Config/DefaultEngine.ini`): page title, start mode, key hint, branding, compatibility rules, the renderer tiers, Brotli
quality, container compression. UAT writes them into the staged page.

Headless (scripts, agents), a new project from a stock template, made the way the New Project dialog does it (template
files, its shared content packs, the new-project settings: Substrate and Lumen on). A C++ template (TP_ThirdPerson,
TP_FirstPerson, TP_TopDown, ...) gives a code project, the route for a web game: build its `<Name>Editor Win64 Development`
and `<Name>` game targets (or let `BuildCookRun -build` do it) before cooking. A Blueprint template (TP_ThirdPersonBP)
gives a content-only project, which needs one C++ class first:

```bat
python Engine\Platforms\Wasm\Skills\web-deploy\scripts\new_template_project.py --template TP_ThirdPerson --out D:\Work\MyWebGame --web-ready
```

The project it makes cooks the forward tier only (the script's default, as the engine's); `--mobile-deferred` sets
`bTargetMobileDeferredTier=True` to cook the deferred tier too (see GettingStarted.md section 9 for the current Niagara
issue with that),
and `--desktop-tier` adds the experimental desktop tier. `--web-ready` denies `OnlineSubsystemUtils` and
`OnlineSubsystemNull` on Wasm: online subsystems do not run in the browser ([Networking.md](Networking.md)). libOpus
ships prebuilt for wasm32 and wasm64, and the Opus audio decoder is on.

**Renderer tiers.** Every Wasm build cooks forward (`SP_WEBGPU_ES3_1`, "WebGPU Mobile Forward":
the mobile renderer, forward shading, works on every WebGPU GPU; phones and low-end GPUs run it). A project that sets
`bTargetMobileDeferredTier=True` (off by default for now; see GettingStarted.md section 9) also cooks deferred
(`SP_WEBGPU_ES3_1_DEFERRED`, "WebGPU Mobile Deferred": the same mobile renderer with deferred shading, multi-pass
because WebGPU has no framebuffer fetch) for desktop-class GPUs. One cook serves both, and a player downloads only the tier they run. The page picks per
device (desktop-class GPUs get deferred, phones and low-end GPUs get forward); `?tier=forward` (or `?tier=mobile`) and
`?tier=deferred` override it ([Performance.md](Performance.md)), and `?tier=deferred` still gets forward on a stage
cooked without the deferred tier or on a device that cannot run it.

The desktop tier (`SP_WEBGPU_SM5`, "WebGPU SM5 (experimental)": the deferred renderer with GPU Scene, software Lumen,
distance fields and TAA; no Nanite, no ray tracing, no 64-bit image atomics) is **experimental and not part of Preview 1**.
It is cooked only with **Target desktop tier** (`bTargetDesktopTier=True`, off by default) and runs only when asked for
(`?tier=desktop`).

**Target defaults (no Target.cs edits needed).** The platform turns off, for every Wasm target, what a browser tab cannot use:
ICU, CEF, ISPC, Live Coding, AutoRTFM, perf counters, the rewind debugger, trace's secure connection, the Chaos
Visual Debugger, Asio SSL and IoStore on demand (`UEBuildWasm.cs`). The ones after Live Coding are defaults: a game's
Target.cs can turn one back on inside `if (Platform.ToString() == "Wasm")`. Server code (`bWithServerCode`) stays on, as on
other platforms: `WITH_SERVER_CODE` also gates standalone authority code (game mode rules, damage, bots, session hosting); a
game that runs none of it can set `bWithServerCode = false` for Wasm to save code size. These stay the game's choice: navmesh
(`bCompileRecast`; Top Down uses it), the gameplay debugger, `bUseLoggingInShipping` (the web harness reads the log of a
Shipping run only with it) and `UE_ALLOW_MAP_OVERRIDE_IN_SHIPPING=1` (lets the page's `?args=` pick the map in Shipping).
A cook keeps the stationary lights' shadow maps on every tier, and mesh distance fields for a desktop-tier project only.
Without ICU nothing reads the ICU data, so the `[WasmICUData]` rule in `Config/BaseWasmPakFileRules.ini` keeps
`Engine/Content/Internationalization` out of the paks (about 8 MB of Brotli download with the `All` preset); a project that
builds ICU for Wasm sets `bDisabled=true` in that section of its `Config/DefaultPakFileRules.ini`.

## 3. Build, cook, package

From the editor: **Platforms > Wasm > Package Project**. From a shell:

```bat
Engine\Build\BatchFiles\RunUAT.bat BuildCookRun -project=<P>.uproject -platform=Wasm -clientconfig=Development ^
  -build -cook -stage -pak -iostore -package -archive -archivedirectory=<out> -unattended -utf8output
```

The staged folder (`<out>\Wasm`, or `<Project>\Saved\StagedBuilds\Wasm`) is the whole site: `index.html`, the page scripts,
`sw.js`, `<Project>/Binaries/Wasm/<Game>.{js,wasm}`, the containers in `<Project>/Content/Paks`, `.br` siblings,
`wasm-manifest.json` and `wasm-cache.json`. Files that must never go public (symbol map, UAT manifests) are moved to
`<out>\Wasm-Debug` ([Shipping.md](Shipping.md)). A code project builds `<Project> Wasm <Config>` with UBT first; a link
takes a few minutes and a large amount of memory.

## 4. Run locally

- **Editor:** pick **Local Browser** (or Chrome, Edge, Firefox when installed) in the Launch drop-down. The editor builds,
  cooks, stages, starts the engine's web server (`Build/Tools/web/serve.py`: cross-origin isolation, byte ranges, `.br`) on
  `http://127.0.0.1:8900` and opens the page. A named browser runs with its own profile under `<Project>/Saved/Wasm/BrowserProfile`.
- **Scripted, from the editor:** the console command `Wasm.LaunchOn [Wasm@<device>] [-ServeSeconds=N] [-NoBrowser] [-Exit]`
  runs the same Launch On and logs `Wasm LAUNCH DONE <ok|failed> code=<n>`; with `-Exit` the editor quits with that code.
- **UAT:** add `-run` to BuildCookRun (switches `-WasmPort=`, `-WasmBrowser=`, `-WasmNoBrowser`, `-WasmServeSeconds=`,
  `-WasmNet=300mbit|50mbit|10mbit|<mbit>:<ms>` to shape the network).
- **Any staged folder:** `python Engine\Platforms\Wasm\Build\Tools\web\serve.py --root <stage>\Wasm --port 8900`, then open
  `http://127.0.0.1:8900/index.html`. Game arguments go in `?args=` (Development pages accept all; Shipping only a safe list).

`file://` never works: the game needs a cross-origin isolated page (COOP + COEP headers) for its threads.

## 5. Deploy

`BuildCookRun ... -stage -deploy -WasmHost=static -WasmDeployPrefix=<id>` writes a deploy plan (it never uploads): the
release scan of the stage, every object with its content type and cache rule, the host's limits, the switch and rollback
steps and the host's configuration snippet. Hosts: `static` (nginx, Apache, IIS), `pages` (Cloudflare Pages), `r2worker`,
`s3cf` (S3 + CloudFront), `netlify`, `zip`. Full plan for a plain static host: [Deploy.md](Deploy.md).

## 6. Debug and measure

The page and the engine print `UE_RUN BOOT <phase> <ms>`, `UE_RUN READY` and `UE_RUN DONE <code>` in the browser console
([PageContract.md](PageContract.md)). `Build/Tools/web/webrun.py run --stage <stage>\Wasm --fixture boot --out <dir>` loads a
stage in Chrome and writes `result.json`. Symbols, WebGPU traces and the other switches: [Debugging.md](Debugging.md).

## 7. Make the download small

Containers are staged Oodle Kraken compressed by default (the web decodes Oodle; `bCompressContainers=False` stages them raw,
with Brotli on the wire);
the page caches every file in the service worker. To cut what a project downloads, follow the trim skill
(`Engine/Extras/AgentTools/Skills/unreal-trim/SKILL.md`).
