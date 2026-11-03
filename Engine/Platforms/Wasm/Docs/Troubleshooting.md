# Wasm troubleshooting

Each row is a trap one of the web ports (Excavator, the large-game web port, UE 5.9) hit, by what you see.

## The page does not start

| Symptom | Cause | Fix |
|---|---|---|
| A blank page or "SharedArrayBuffer is not defined" from `file://` | the game needs a cross-origin isolated page | serve it: `Build/Tools/web/serve.py --root <stage>\Wasm`, or UAT `-run` |
| `crossOriginIsolated` is `false` on a host | COOP/COEP headers missing | the host rules in [Deploy.md](Deploy.md), or the isolation fallback (`bInjectIsolationHeaders`) |
| "This browser has no WebGPU" in Chrome on Linux | stock Chrome on Linux has no WebGPU adapter | start Chrome with `--enable-features=Vulkan --use-angle=vulkan` |
| Safari: the page says it cannot run | no Memory64 in Safari | Chrome or Edge on a desktop |
| A message about texture formats | the GPU lacks `texture-compression-bc` (Apple GPUs, phones) | the cook's texture formats decide it; `RequiredTextureFeatures` in the settings must name what the cook needs |
| The wasm compiles slowly or not streaming | the host sends the `.wasm` with a type other than `application/wasm` | fix the MIME type |
| Stops at "script" or a loader error after a deploy | an old `index.html` or page script cached by the host | `Cache-Control: no-cache` on every URL ([Deploy.md](Deploy.md)) |

## It starts, then fails

| Symptom | Cause | Fix |
|---|---|---|
| IoStore read errors, "bad header", corrupt data | a host compressed a Range response (`Content-Encoding` on a 206), or answered a Range with 200 | no on-the-fly compression; `.br` only for whole-file GETs; check with `webdoctor.py` |
| Pauses or a hang early in boot with many threads | Chrome stops at about 76 Workers | keep `-TaskGraphUseDynamicThreadCreation=1 -oversubscriptionratio=1` in `ue-args` |
| `SW CACHE_PUT_FAILED`, `SW STORE_BROKEN` in the console | the origin's storage quota is full | the files come from the network; ask for persistent storage (`ue-persist`) or free space |
| A mobile-tier stage on a fast GPU, or the desktop tier never picked | the stage was not cooked for it (no `wasm-tiers.json`), or the GPU lacks a feature or is below the GPU check's speed | `bTargetDesktopTier=True`; test with `?tier=desktop` |
| Missing fog or shadows, geometry hidden by fog | a depth texture read in a pass that may write stencil gets a stand-in (QA-0052) | a WebGPU RHI fix (QA-0052) is in progress; until it lands, `ShowFlag.Fog 0` hides the fog symptom |
| Development stack traces show `wasm-function[123]` | Development links keep no name section | `symbolize.py` with the `.js.symbols` from `<stage>-Debug` |
| Firefox takes much longer on first start | Firefox compiles shaders one at a time | expected; the page advises Chrome |

## Build and cook

| Symptom | Cause | Fix |
|---|---|---|
| "Wasm needs emscripten 6.0.10" | the SDK is not found | set `WASM_EMSDK_ROOT` and restart the editor |
| Undefined `opus_*` at link (any project that keeps the default plugins, Blueprint templates included) | Voice through OnlineSubsystemUtils (enabled by default; OnlineSubsystemNull needs it); libOpus has no Wasm build yet | deny both plugins on Wasm in the `.uproject` (`"PlatformDenyList": ["Wasm"]`; `new_template_project.py --web-ready` writes it), or weak stubs in a code project |
| The Wasm cook crashes in a toolset (`ToolsetRegistry`, `FObjectFunctionToolCall`) | editor AI toolset plugins enabled in the project | disable `AIAssistant`, `AllToolsets` and `ToolsetRegistry` in the project for the cook |
| A link runs out of memory or takes very long | the game links into one large wasm | link one target at a time; trim modules (the trim skill) |
| `Unable to find project file` for a template under `Templates/` | stock templates are not projects you build directly (their shared content lives in `TemplateResources`) | make a project first: `Skills/web-deploy/scripts/new_template_project.py` |
| The deploy plan is blocked by the release scan | a Development build carries source paths; a debug file in the public folder | package Shipping; keep debug files in `<stage>-Debug` |
