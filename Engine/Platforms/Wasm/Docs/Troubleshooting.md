# Wasm troubleshooting

Each row is a known trap of the web platform, by what you see.

## The page does not start

| Symptom | Cause | Fix |
|---|---|---|
| "<Game> can't run from a file on disk" ('This page must be served over http(s)'), or on an older page a blank page or the isolation card, from `file://` | the browser loads no game file from disk and never isolates a `file://` page | serve it: the archive's `Play_<Project>.bat` / `play-<project>.sh`, `Build/Tools/web/serve.py --root <stage>\Wasm`, or UAT `-run` |
| The game in an iframe on a cross-origin isolated page shows the browser's blocked-frame icon and no message | the game's host sends `Cross-Origin-Resource-Policy: same-origin` (templates and serve.py before 5.9 Preview 2), which a page on another origin may not frame under COEP | send `Cross-Origin-Resource-Policy: cross-origin` on the game's files (the current `_headers`, `.htaccess`, nginx, Netlify, IIS and R2 templates do) |
| "The page is not cross-origin isolated" or `crossOriginIsolated` is `false` on a host | COOP/COEP headers missing, or the game runs in an iframe of a page that is not isolated (a portal) | the host's row in [Cross-origin isolation by host](Deploy.md#cross-origin-isolation-by-host): headers, the host's option (itch.io: Embed options > SharedArrayBuffer support), or the isolation fallback (`bInjectIsolationHeaders`, top-level pages only) |
| "This browser has no WebGPU" in Chrome on Linux | stock Chrome on Linux has no WebGPU adapter | start Chrome with `--enable-features=Vulkan --use-angle=vulkan` |
| The page says the browser cannot run the game | a check failed (WebGPU, cross-origin isolation, texture formats, memory) | open `?compat=1` for the reason; use a current Chrome, Edge or Safari |
| "<Game> needs the browser's hardware acceleration" or "<Game> can't use the GPU in this browser" (no WebGPU adapter) | the browser's hardware acceleration is off (the card says "is off" when WebGL draws in software: SwiftShader, llvmpipe, WARP; "may be off" when there is no WebGL either), or the browser blocks the GPU or its driver | Chrome: Settings > System > "Use graphics acceleration when available", then Relaunch (Edge: Settings > System and performance); Firefox: Settings > General > Performance, "Use hardware acceleration when available"; else `chrome://gpu` / `edge://gpu` / `about:support`. A WebGL that names a GPU keeps "<Game> can't run on this GPU": acceleration is on and only WebGPU has no GPU |
| A message about texture formats | the GPU lacks `texture-compression-bc` (Apple GPUs, phones) | the cook's texture formats decide it; `RequiredTextureFeatures` in the settings must name what the cook needs |
| The wasm compiles slowly or not streaming | the host sends the `.wasm` with a type other than `application/wasm` | fix the MIME type |
| Stops at "script" or a loader error after a deploy | an old `index.html` or page script cached by the host | `Cache-Control: no-cache` on every URL ([Deploy.md](Deploy.md)) |

## It starts, then fails

| Symptom | Cause | Fix |
|---|---|---|
| IoStore read errors, "bad header", corrupt data | a host compressed a Range response (`Content-Encoding` on a 206), or answered a Range with 200 | no on-the-fly compression; `.br` only for whole-file GETs; check with `webdoctor.py` |
| Pauses or a hang early in boot with many threads | Chrome stops at about 76 Workers | keep `-TaskGraphUseDynamicThreadCreation=1 -oversubscriptionratio=1.25` in `ue-args` |
| `SW CACHE_PUT_FAILED`, `SW STORE_BROKEN` in the console | the origin's storage quota is full | the files come from the network; ask for persistent storage (`ue-persist`) or free space |
| The forward tier on a fast desktop GPU, or the deferred tier never picked | the stage was not cooked for it (`wasm-tiers.json` does not list the deferred tier), or the device cannot run it or is below the GPU check's speed | remove `bTargetMobileDeferredTier=False` and cook again; test with `?tier=deferred` and read the engine's tier line in the console |
| The desktop tier never picked | expected: it is experimental, not part of Preview 1, and the page never picks it by itself | for a test only: `bTargetDesktopTier=True`, then `?tier=desktop` |
| A content-only project (Blueprint-only) does not package for the web | Preview 1's web needs a C++ project; content-only projects are not supported for the web in this preview | add one C++ class to the project, on the installed build (from this preview on) or a source build; then use an agent with the `web-deploy` skill |
| Missing fog or shadows, geometry hidden by fog | a depth texture read in a pass that may write stencil gets a stand-in | a WebGPU RHI fix is in progress; until it lands, `ShowFlag.Fog 0` hides the fog symptom |
| Development stack traces show `wasm-function[123]` | Development links keep no name section | `symbolize.py` with the `.js.symbols` from `<stage>-Debug` |
| Firefox takes much longer on first start | Firefox compiles shaders one at a time | expected; the page advises Chrome |
| AI does not move and navigation queries fail in a World Partition level, or the navmesh holds a large share of the heap | the navmesh's tile pool is the one saved with the RecastNavMesh actor, sized from the bounds the editor registered when the level was last saved (the editor clips them to the loaded regions): a large level can save hundreds of thousands of tiles, and with Runtime Generation set to Dynamic a pool is rebuilt bigger when bounds that stream in later need more tiles than it holds, which drops the navigation data streamed in so far; before this preview a load that saw only part of the bounds also shrank the pool (`LogNavigation: Warning: Recreating dtNavMesh instance ... maxTiles`) | turn on **Fixed Tile Pool Size** on the RecastNavMesh, set **Tile Pool Size** to the most navmesh tiles loaded at once (the navigation data that streams in around the player, times the layers per tile, plus headroom; for example 4096), rebuild paths and save; the fixed pool applies from the next load. A pool that is too small logs `LogNavigation ... Failed to add tile ... tile limit reached` while tiles stream in ([Performance.md](Performance.md#memory)) |
| A `TypeError` about a BigInt and an unsigned right shift (Chrome: `BigInts have no unsigned right shift, use >> instead`) from your own JavaScript in the glue (EM_JS, EM_ASM, a JS library, --pre-js or --post-js) | on wasm64 every 64-bit value that emscripten does not turn into a Number arrives as a BigInt (an EM_JS pointer or 64-bit parameter, an EM_ASM `long`, `size_t` or `int64` argument, a JS library `j` parameter without `__i53abi`, a pointer your own exports return, a `HEAP64` or `getValue(Ptr, 'i64')` read; GettingStarted.md lists what it converts), and with 2 GB heap addressing emscripten writes your heap index as `x >>> 0` (the `>>>` is emscripten's, not in your source); it rewrites the index of any variable named `heap` or `HEAP` the same way, without an error | take the address as double, or convert it with `Number()` before indexing a heap view or calling `UTF8ToString`, and give other objects names other than `heap` and `HEAP`; see [GettingStarted.md](GettingStarted.md), Known limitations |

## Build and cook

| Symptom | Cause | Fix |
|---|---|---|
| "Wasm needs emscripten 6.0.10" | the SDK is not found | set `WASM_EMSDK_ROOT` and restart the editor |
| Undefined `opus_*` at link | the prebuilt libOpus archive for the target's architecture is missing (`Build/ThirdParty/libOpus/wasm32` or `wasm64`, linked by `libOpus_Wasm.Build.cs`; Voice and the Opus audio decoder use it) | restore the archive from the depot, or rebuild it with `Build/BuildThirdParty.py libOpus` |
| The Wasm cook crashes in a toolset (`ToolsetRegistry`, `FObjectFunctionToolCall`) | editor AI toolset plugins enabled in the project | disable `AIAssistant`, `AllToolsets` and `ToolsetRegistry` in the project for the cook (**Edit > Plugins**, or `"Enabled": false` in the `.uproject`) |
| A link runs out of memory or takes very long | the game links into one large wasm | link one target at a time; trim modules (the trim skill) |
| `Unable to find project file` for a template under `Templates/` | stock templates are not projects you build directly (their shared content lives in `TemplateResources`) | make a project first: in the editor, **File > New Project** (GettingStarted.md), or headless with `Engine/Platforms/Wasm/Skills/web-deploy/scripts/new_template_project.py` (Blueprint or C++ templates) |
| The deploy plan is blocked by the release scan | a Development build carries source paths; a debug file in the public folder | package Shipping; keep debug files in `<stage>-Debug` |
