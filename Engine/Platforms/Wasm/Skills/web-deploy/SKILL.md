---
name: web-deploy
description: Ship an Unreal Engine 5.9 project to the web (Wasm: WebAssembly + WebGPU). Use when asked to build, package, run, test, measure or deploy a project for the browser, to make a template project web-ready, to choose the mobile or desktop renderer tier, or to plan hosting (headers, Brotli, COOP/COEP, service worker). Covers the editor and the command line, and plans deploys without uploading.
---

# web-deploy: an Unreal project on the web

Read `Engine/Platforms/Wasm/Docs/README.md` once; this skill is its steps. Paths are relative to the engine root (the folder
holding `Engine/`). Every tool here is stdlib Python 3 (the engine's own `Engine/Binaries/ThirdParty/Python3/Win64/python.exe`
works) except the browser harness, which needs Playwright.

**Rules.** Never upload or publish anything: the tools only plan, and a person publishes with their own credentials after
reading the plan. Never handle credentials. Run editor and commandlet steps headless (`-unattended -nopause -nosplash`, plus
`-nullrhi` where nothing must render). A Development build is not for the public (the release scan blocks it).

## 1. Preflight

1. emscripten 6.0.10: `WASM_EMSDK_ROOT` (or `EMSDK`) points at an activated emsdk. Without it, stop and ask the user to
   install it (`emsdk install 6.0.10`, `emsdk activate 6.0.10`).
2. The project: an existing `.uproject`, or a new one from a stock Blueprint template (the New Project dialog's result, made
   headless; C++ templates need the editor):

   ```bat
   python Engine\Platforms\Wasm\Skills\web-deploy\scripts\new_template_project.py --template TP_ThirdPersonBP --out <dir>\<Name> --web-ready [--desktop-tier]
   ```
3. Plugins the web cannot run: editor AI toolsets (`AIAssistant`, `AllToolsets`, `ToolsetRegistry`) crash an Wasm cook;
   `OnlineSubsystemUtils` (enabled by default) and `OnlineSubsystemNull` no longer miss libOpus (it ships prebuilt for wasm32
   and wasm64), but online subsystems do not run in the browser: give those plugin entries `"PlatformDenyList": ["Wasm"]` in
   the `.uproject` (`--web-ready` does it).

## 2. Settings

Project Settings > Platforms > Wasm, or `Config/DefaultEngine.ini`:

```ini
[/Script/WasmTargetPlatform.WasmTargetSettings]
PageTitle=My Game
StartMode=Click            ; the click is the gesture browsers need for sound and pointer lock
bTargetDesktopTier=True    ; also cook the deferred renderer (Lumen, TSR) for fast GPUs; the mobile tier is always cooked
MobileDevices=Warn
```

Every key: `Docs/PageContract.md`. Renderer tiers and how the page picks one: `Docs/Performance.md`.

## 3. Package

```bat
Engine\Build\BatchFiles\RunUAT.bat BuildCookRun -project=<P>.uproject -platform=Wasm -clientconfig=Shipping ^
  -build -cook -stage -pak -iostore -package -archive -archivedirectory=<out> -unattended -utf8output ^
  -AdditionalCookerOptions="-unattended -nopause -nosplash -nullrhi"
python Engine\Platforms\Wasm\Build\Tools\deploy\check_stage.py <out>\Wasm
```

Use `-clientconfig=Development` while iterating (it accepts `?args=` from links). `check_stage.py` must pass before anything
else: manifests, sha1s, `.br` siblings, no debug files in the public folder, the release scan.

From the editor instead: the console command `Wasm.LaunchOn [Wasm@LocalBrowser] [-ServeSeconds=N] [-NoBrowser] [-Exit]`
runs the editor's own Launch On (build, cook, stage, serve, open the browser) and logs
`Wasm LAUNCH DONE <ok|failed> code=<n>`; it also logs whether the Platforms menu offers Wasm (`Wasm MENU: shown`).

## 4. Run and measure

```bat
:: one boot in Chrome to READY, then 10 s; result.json with the boot phases
python Engine\Platforms\Wasm\Build\Tools\web\webrun.py run --stage <out>\Wasm --fixture boot --out <dir>
:: frame times, a cold + warm pair at 50 Mbit/s, scripted play from a project fixture file
python Engine\Platforms\Wasm\Build\Tools\web\webrun.py run --stage <out>\Wasm --fixture idle --out <dir>
python Engine\Platforms\Wasm\Build\Tools\web\webrun.py run --stage <out>\Wasm --fixture boot --profile pair --net 50mbit --out <dir>
python Engine\Platforms\Wasm\Build\Tools\web\webrun.py run --stage <out>\Wasm --fixtures <file.json> --fixture <name> --out <dir>
```

Pass when `result.json` says `ready: true` and the console has no `UE_RUN ERROR`. A project fixture adds input steps
(`"page": ["--input-anchor", "READY", "--input", "1:click=960,540;2.5:down=KeyW;5:up=KeyW;5.6:key=Space;6:shot=jump"]`).
Ask for a tier with `--query tier=desktop` or `tier=mobile` (`tier=desktop` still runs the mobile tier on a GPU without
`subgroups`, `clip-distances` and `texture-formats-tier2`). Problems: `Docs/Troubleshooting.md`, then `Docs/Debugging.md`.

## 5. Make it small (when size matters)

Follow the trim skill: `Engine/Plugins/Experimental/Toolsets/SizeToolset/Skills/unreal-trim/SKILL.md` (plugins and modules,
cooked content, unread data, container order). Re-run steps 3 and 4 after each cut and compare `load_report.py` numbers.

## 6. Plan the deploy (never upload)

```bat
:: from UAT, after packaging (add to the BuildCookRun line of step 3)
-deploy -WasmHost=static -WasmDeployPrefix=<id> [-WasmDeployPrevious=<live id>]
:: or for any stage
python Engine\Platforms\Wasm\Build\Tools\deploy\deploy.py --stage <out>\Wasm --host static --prefix <id> --previous <live id> --out <plan dir>
```

Hosts: `static` (nginx, Apache, IIS), `pages`, `r2worker`, `s3cf`, `netlify`, `zip`. The plan lists every object with its
type and cache rule, checks the host's limits, gives the switch, rollback and cleanup steps, and copies the host's
configuration snippet. Hand the plan to the user; they publish. What a host must do and why: `Docs/Deploy.md`.

## 7. Verify a live host (read-only)

```bat
python Engine\Platforms\Wasm\Build\Tools\deploy\webdoctor.py https://<host>/<prefix>/
python Engine\Platforms\Wasm\Build\Tools\web\webrun.py run --url https://<host>/<prefix>/index.html --fixture boot --out <dir>
```

## Report

Give the user: the stage folder, `check_stage.py`'s verdict, the boot result (READY time and the tier used), the download
before READY, the deploy plan's folder and anything it blocked on, and the next step that needs them.
