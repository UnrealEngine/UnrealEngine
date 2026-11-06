# Wasm troubleshooting

Each row is a known trap of the web platform, by what you see.

## The page does not start

| Symptom | Cause | Fix |
|---|---|---|
| A blank page or "SharedArrayBuffer is not defined" from `file://` | the game needs a cross-origin isolated page | serve it: `Build/Tools/web/serve.py --root <stage>\Wasm`, or UAT `-run` |
| "The page is not cross-origin isolated" or `crossOriginIsolated` is `false` on a host | COOP/COEP headers missing, or the game runs in an iframe of a page that is not isolated (a portal) | the host's row in [Cross-origin isolation by host](Deploy.md#cross-origin-isolation-by-host): headers, the host's option (itch.io: Embed options > SharedArrayBuffer support), or the isolation fallback (`bInjectIsolationHeaders`, top-level pages only) |
| "This browser has no WebGPU" in Chrome on Linux | stock Chrome on Linux has no WebGPU adapter | start Chrome with `--enable-features=Vulkan --use-angle=vulkan` |
| The page says the browser cannot run the game | a check failed (WebGPU, cross-origin isolation, texture formats, memory) | open `?compat=1` for the reason; use a current Chrome, Edge or Safari |
| A message about texture formats | the GPU lacks `texture-compression-bc` (Apple GPUs, phones) | the cook's texture formats decide it; `RequiredTextureFeatures` in the settings must name what the cook needs |
| The wasm compiles slowly or not streaming | the host sends the `.wasm` with a type other than `application/wasm` | fix the MIME type |
| Stops at "script" or a loader error after a deploy | an old `index.html` or page script cached by the host | `Cache-Control: no-cache` on every URL ([Deploy.md](Deploy.md)) |

## It starts, then fails

| Symptom | Cause | Fix |
|---|---|---|
| IoStore read errors, "bad header", corrupt data | a host compressed a Range response (`Content-Encoding` on a 206), or answered a Range with 200 | no on-the-fly compression; `.br` only for whole-file GETs; check with `webdoctor.py` |
| Pauses or a hang early in boot with many threads | Chrome stops at about 76 Workers | keep `-TaskGraphUseDynamicThreadCreation=1 -oversubscriptionratio=1.25` in `ue-args` |
| `SW CACHE_PUT_FAILED`, `SW STORE_BROKEN` in the console | the origin's storage quota is full | the files come from the network; ask for persistent storage (`ue-persist`) or free space |
| The forward tier on a fast desktop GPU, or the deferred tier never picked | the stage was not cooked for it (the deferred tier is off by default, and `wasm-tiers.json` does not list it), or the device cannot run it or is below the GPU check's speed | set `bTargetMobileDeferredTier=True` and do a full cook; test with `?tier=deferred` and read the engine's tier line in the console |
| The desktop tier never picked | expected: it is experimental, not part of Preview 1, and the page never picks it by itself | for a test only: `bTargetDesktopTier=True`, then `?tier=desktop` |
| A content-only project (Blueprint-only) does not package for the web | Preview 1's web needs a C++ project; content-only projects are not supported for the web in this preview | add one C++ class to the project, on the installed build (from this preview on) or a source build; then use an agent with the `web-deploy` skill |
| Missing fog or shadows, geometry hidden by fog | a depth texture read in a pass that may write stencil gets a stand-in | a WebGPU RHI fix is in progress; until it lands, `ShowFlag.Fog 0` hides the fog symptom |
| Development stack traces show `wasm-function[123]` | Development links keep no name section | `symbolize.py` with the `.js.symbols` from `<stage>-Debug` |
| Firefox takes much longer on first start | Firefox compiles shaders one at a time | expected; the page advises Chrome |

## Build and cook

| Symptom | Cause | Fix |
|---|---|---|
| "Wasm needs emscripten 6.0.10" | the SDK is not found | set `WASM_EMSDK_ROOT` and restart the editor |
| Undefined `opus_*` at link | the prebuilt libOpus archive for the target's architecture is missing (`Build/ThirdParty/libOpus/wasm32` or `wasm64`, linked by `libOpus_Wasm.Build.cs`; Voice and the Opus audio decoder use it) | restore the archive from the depot, or rebuild it with `Build/BuildThirdParty.py libOpus` |
| The Wasm cook crashes in a toolset (`ToolsetRegistry`, `FObjectFunctionToolCall`) | editor AI toolset plugins enabled in the project | disable `AIAssistant`, `AllToolsets` and `ToolsetRegistry` in the project for the cook (**Edit > Plugins**, or `"Enabled": false` in the `.uproject`) |
| A link runs out of memory or takes very long | the game links into one large wasm | link one target at a time; trim modules (the trim skill) |
| `Unable to find project file` for a template under `Templates/` | stock templates are not projects you build directly (their shared content lives in `TemplateResources`) | make a project first: in the editor, **File > New Project** (GettingStarted.md), or headless with `Engine/Platforms/Wasm/Skills/web-deploy/scripts/new_template_project.py` (Blueprint or C++ templates) |
| The deploy plan is blocked by the release scan | a Development build carries source paths; a debug file in the public folder | package Shipping; keep debug files in `<stage>-Debug` |
