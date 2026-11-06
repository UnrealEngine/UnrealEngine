# Getting started with the web platform (Wasm)

This guide takes you from a UE 5.9 project to a game running in a browser, then to a web server. Paths are relative to the
engine root (the folder that holds `Engine/`). The other pages in this folder go deeper on each topic.

## 1. What the web platform is

The **Wasm** platform (formerly HTML5) builds your project into a static web site: the game compiled to 64-bit
WebAssembly with threads, rendered with WebGPU, plus a page that checks the browser, downloads and caches the game, and
starts it. No server code runs; any web server that sends the right headers can host it.

### Browsers

| Browser | Status |
|---|---|
| Chrome on Windows | Supported, the reference browser. Both renderer tiers. |
| Edge on Windows | Supported (same engine as Chrome). |
| Chrome on Linux | Works only when Chrome is started with `--enable-features=Vulkan --use-angle=vulkan`. |
| Chrome on macOS | Not verified. Apple GPUs lack BC texture compression, so a default cook stops with a message. |
| Firefox on Windows (141 and later) | Runs, mobile tier only, with a slower first start. The page suggests Chrome. |
| Safari (macOS, iOS) | Not supported (no 64-bit WebAssembly memory). |
| Phones and tablets | The page warns by default (the **Mobile Devices** setting can block or allow them). |

Before downloading anything, the page checks for WebGPU, a cross-origin isolated page, 64-bit WebAssembly memory, the
texture formats the cook needs (`texture-compression-bc` by default) and the project's minimum CPU count and memory. A
browser that fails gets a message instead of a broken page.

### The two renderer tiers

| Tier | Shader platform | Renderer | Needs from the GPU |
|---|---|---|---|
| Mobile | `SP_WEBGPU_ES3_1` | The mobile (forward) renderer | Any WebGPU adapter. Always cooked. |
| Desktop | `SP_WEBGPU_SM5` | The deferred renderer with GPU Scene, software Lumen GI, distance fields. No Nanite, no ray tracing, no 64-bit image atomics. | `subgroups`, `clip-distances`, `texture-formats-tier2` and `rg11b10ufloat-renderable`, at least 16 storage buffers and 8 storage textures per shader stage, and a GPU fast enough to pass the page's GPU check. Opt-in per project. |

To cook the desktop tier as well, turn on **Target desktop tier** (`bTargetDesktopTier=True`, see section 3). One cook
serves both tiers. The desktop tier's files sit outside the main containers, so a player on the mobile tier never
downloads them.

**How the page picks a tier**, in order:

1. If the build was not cooked with the desktop tier, it uses mobile.
2. It takes `?tier=desktop` or `?tier=mobile` from the URL, or else a choice the game saved earlier (browser local storage
   key `ue.<project>.renderer`).
3. If the choice is mobile, it uses mobile.
4. If the GPU lacks `subgroups`, `clip-distances` or `texture-formats-tier2`, it uses mobile, even with `?tier=desktop`.
5. If the choice is desktop, it uses desktop at the Medium quality preset.
6. Otherwise a short GPU timing check runs on the first visit: 0.42 ms per draw or faster gets desktop at Medium. Slower
   GPUs get mobile. The result is remembered for later visits.

On the mobile tier, a GPU that times at 0.2 ms per draw or faster starts at the High preset. Slower GPUs keep the
project's own defaults. A choice the player makes in a game menu wins over both afterwards. Medium is the only desktop
level validated so far.

The engine checks the device again at start-up. If the device lacks something the desktop tier needs, it logs
`-WebGPUSM5: the device lacks ... so the mobile tier (SP_WEBGPU_ES3_1) runs` and uses the mobile tier.

**To force a tier:** add `?tier=desktop` or `?tier=mobile` to the page URL (this works in every build configuration).
In Development builds you can also pass `-WebGPUSM5` or `-WebGPUNoSM5` in `?args=`.

## 2. Prerequisites

- A UE 5.9 source build that includes `Engine/Platforms/Wasm`. Windows is the documented host.
- **emscripten 6.0.10**, exactly. `Engine/Platforms/Wasm/Config/Wasm_SDK.json` sets the minimum, the main version and
  the maximum all to `6.0.10`, so no other version is accepted.
- Python 3 for the tools in `Engine/Platforms/Wasm/Build/Tools`. The engine's own
  `Engine/Binaries/ThirdParty/Python3/Win64/python.exe` works. The browser harness (`webrun.py`, `run_page.py`) also needs
  Playwright (`Build/Tools/web/requirements.txt`).
- Chrome or Edge with WebGPU.

### Install emscripten

**With AutoSDK (the default).** If `UE_SDKS_ROOT` is set:

1. Sync `Host<OS>/Wasm/6.0.10` under `UE_SDKS_ROOT` (`HostWin64`, `HostMac` or `HostLinux`). The emsdk is in its
   `Emscripten` subfolder, next to the setup script (`setup.bat`, or `setup.sh` on Mac and Linux).
2. Leave `WASM_EMSDK_ROOT` and `EMSDK` unset. If either is set, the setup script never runs.
3. **Restart the editor**. The editor reads environment variables only at start-up.

On the next build, UnrealBuildTool runs the setup script, which builds emscripten's system libraries (the sysroot) and
tells UnrealBuildTool where the emsdk is. Later builds reuse the result.

**Without AutoSDK.** Install emsdk by hand:

1. Clone emsdk (`https://github.com/emscripten-core/emsdk`) to a folder of your choice.
2. In that folder, run:

   ```bat
   emsdk install 6.0.10
   emsdk activate 6.0.10
   ```

3. Set `WASM_EMSDK_ROOT` to that folder, then **restart the editor**.

### How the engine finds emscripten

UnrealBuildTool and the editor check these in order. **The first one that is set wins**, even if it points at the wrong
folder.

1. `WASM_EMSDK_ROOT`: the emsdk folder. Use it for an emsdk you installed by hand.
2. `EMSDK`: the variable emsdk's own scripts set.
3. AutoSDK: `%UE_SDKS_ROOT%\HostWin64\Wasm\6.0.10` (`HostMac` or `HostLinux` on those hosts). The emsdk is this folder
   or its `Emscripten` subfolder, whichever contains a `.emscripten` file.

Setting `WASM_EMSDK_ROOT` or `EMSDK` also turns off the AutoSDK setup script, so the sysroot is not built for you.

The SDK counts as valid only if `<emsdk>\upstream\emscripten\emscripten-version.txt` reads `6.0.10` and the `em++`
launcher is in `<emsdk>\upstream\emscripten`.

### Verify

```bat
Engine\Build\BatchFiles\RunUAT.bat Turnkey -command=VerifySdk -platform=Wasm
```

You can also open **Platforms > Wasm** in the editor, which shows the SDK status. If the SDK is missing, a build fails
SDK validation. The detail, `Wasm needs emscripten 6.0.10 (emsdk). ... Looked at: <folder>`, is logged only at Debug
level: run UnrealBuildTool with `-Verbose` to see it. That folder tells you which variable was used.

### Pitfall: a stale `EMSDK`

Activating another emsdk (for another project, or an older version) leaves `EMSDK` pointing at it. If `WASM_EMSDK_ROOT` is
not set, the engine uses that stale folder. It also stops looking there and skips the AutoSDK setup script, so your
AutoSDK copy is never reached, and the version check fails. The editor's Platforms menu checks only that the folder
exists, so it can look fine while the build fails.

**Fix:** with AutoSDK, clear `EMSDK` and `WASM_EMSDK_ROOT`. With an emsdk installed by hand, set `WASM_EMSDK_ROOT` to the
6.0.10 emsdk, which takes precedence over `EMSDK`, or clear `EMSDK`. Then restart the editor and any open command prompts.

## 3. Build, cook and package

### Settings first

Every web option is under **Project Settings > Platforms > Wasm**. The settings are saved in the project's
`Config/DefaultEngine.ini`, in the section `[/Script/WasmTargetPlatform.WasmTargetSettings]`. They include the page
title, start mode, branding, compatibility rules, the desktop tier, Brotli quality and container compression. To turn on
the desktop tier:

```ini
[/Script/WasmTargetPlatform.WasmTargetSettings]
bTargetDesktopTier=True
```

After changing this setting, cook again so the desktop tier's shaders are built.

### From the editor

- **Package:** **Platforms > Wasm > Package Project**, then pick an output folder.
- **Build and run in one step:** under **Platforms > Wasm** (or **Quick Launch**), pick **Local Browser** (your default
  browser), or **Chrome**, **Edge** or **Firefox** where installed. The editor builds, cooks, stages, starts a local web
  server on `http://127.0.0.1:8900` and opens the page. A named browser runs with its own profile under
  `<Project>/Saved/Wasm/BrowserProfile/<name>`, so test data stays out of your everyday profile. The run ends about 10
  seconds after you close the game's tab.
- **Project Launcher:** a profile for the Wasm platform with the **Local Browser** device does the same as Launch On.
- **From the editor console (scripted):** `Wasm.LaunchOn [Wasm@<device>] [-ServeSeconds=N] [-NoBrowser] [-Exit]` runs
  Launch On and logs `Wasm LAUNCH DONE <ok|failed|canceled> code=<n>`. With `-Exit`, the editor quits with that code.

### From the command line

```bat
Engine\Build\BatchFiles\RunUAT.bat BuildCookRun -project=<Path>\<Project>.uproject -platform=Wasm ^
  -clientconfig=Development -build -cook -stage -pak -iostore -package ^
  -archive -archivedirectory=<OutputFolder> -unattended -utf8output
```

- Use `-clientconfig=Shipping` for anything public. Development builds are blocked by the deploy tools on purpose,
  because they contain source paths.
- A C++ project builds `<Project> Wasm <Config>` with UnrealBuildTool first. So does a Blueprint-only project that changes
  which plugins are enabled (Third Person does, with `GameplayStateTree`). Other Blueprint-only projects use the engine's
  `UnrealGame`. Expect a link to take a few minutes and a lot of memory.
- Add `-run` to serve the result and open it in a browser. Related switches: `-WasmPort=<n>` (default 8900),
  `-WasmBrowser=Chrome|Edge|Firefox|LocalBrowser`, `-WasmNoBrowser`, `-WasmServeSeconds=<n>`, `-WasmKeepServing` and
  `-WasmNet=none|300mbit|50mbit|10mbit` (network shaping).

### What you get

The staged folder is `<OutputFolder>\Wasm` (or `<Project>\Saved\StagedBuilds\Wasm` without `-archive`). It is the whole
web site:

- `index.html`, the page scripts (`wasm-*.js`), `sw.js` (the service worker that caches downloads) and `_headers`.
- `<Project>/Binaries/Wasm/<Game>.js` and `<Game>.wasm`.
- The containers in `<Project>/Content/Paks` (Oodle Kraken compressed by default; set `bCompressContainers=False` to
  stage them uncompressed).
- `.br` Brotli copies of large files: quality 11 for Test and Shipping, 5 for Development (settings
  `BrotliQualityRelease`, `BrotliQualityDevelopment`).
- `wasm-manifest.json`, `wasm-cache.json`, `UECommandLine.txt`, and `wasm-tiers.json` (which says whether the desktop
  tier was cooked).

Files that must never go public (the symbol map, UAT's manifests) are moved to a sibling folder, `Wasm-Debug`. Keep it with
the build: you need it to read crash call stacks.

With `-archive`, the output folder also gets `serve.py`, `Play_<Project>.bat` and `play-<project>.sh` next to the `Wasm`
folder (section 4).

To change any page file, put a file with the same name in `<Project>/Build/Wasm/Template/`. It replaces the engine's
copy at staging.

## 4. Running it locally

### Why you need a web server

Opening `index.html` from disk (`file://`) never works. The game runs on WebAssembly threads, which need
`SharedArrayBuffer`. Browsers allow that only on a **cross-origin isolated** page: one served with
`Cross-Origin-Opener-Policy: same-origin` and `Cross-Origin-Embedder-Policy: require-corp` from a secure context
(`https://` or `http://localhost` / `127.0.0.1`). The engine's server sends those headers. It also answers byte-range
requests and serves the `.br` files.

### The packaged launcher

In an archived package, double-click `Play_<Project>.bat` (on Mac or Linux, run `sh play-<project>.sh`). It needs Python
3.8 or newer on `PATH` (`py`, `python` or `python3`). It serves the `Wasm` folder and opens the page in your default
browser. It stops about 10 seconds after you close the tab.

The launcher always uses the same local port for a given game. The port is picked from the game's name, in the range
8910-8989, and the launcher tries the next 9 ports if that one is busy. The browser keeps cached files per address,
including the port, so a fixed port means later launches don't download the game again.

### serve.py

To serve any staged folder:

```bat
python Engine\Platforms\Wasm\Build\Tools\web\serve.py --root <OutputFolder>\Wasm --port 8900
```

Then open `http://127.0.0.1:8900/index.html`.

| Option | Meaning |
|---|---|
| `--root <folder>` | The staged `Wasm` folder (required). |
| `--port <n>` | Port (default **8800**; `0` picks a free one). |
| `--bind <address>` | Address to listen on (default `127.0.0.1`). |
| `--open <page>` | Open this page in the default browser once listening. |
| `--net none\|300mbit\|50mbit\|10mbit\|<Mbit>/<ms>` | Shape bandwidth and round-trip time to test slow connections. |
| `--tls-cert <pem> --tls-key <pem>` | Serve HTTPS with your certificate, needed when a phone or another PC opens the page. Plain `http://<LAN address>` is not a secure context. |
| `--immutable` | Send long-lived cache headers (not recommended, see section 5). |
| `--log-json <file>` | One JSON line per response, for download reports. |

### Page URL parameters

| Parameter | Effect |
|---|---|
| `?args=<UE command line>` | Engine arguments, URL-encoded (`%20` for spaces). A first token without `-` is a map to open. Development and Debug pages accept everything. Test and Shipping accept only a `/Game/...` map, `-culture=`, `-WebQualityPreset=` and `-WebScreenPercentage=`; other arguments are dropped with a `PAGE ARGS` console line. The **Query Args** setting changes this. |
| `?tier=desktop` / `?tier=mobile` | Force a renderer tier (section 1). |
| `?sw=0` | No service worker: nothing is cached, and an already-registered worker is removed. |
| `?debug=1` | Overlay with frame rate, load steps, memory, the last engine lines and cache state. Ctrl+Alt+D toggles it. |
| `?compat=1` | Show a compatibility report instead of starting the game. |
| `?gpucheck=1` | Run the GPU check and let it pick a starting resolution. |
| `?sp=NN` | Force the starting screen percentage (50-200). |
| `?tab=browser` | Leave the Tab key to the browser (focus moves as usual). |

Example: `http://127.0.0.1:8900/index.html?tier=mobile&args=-WebGPUStats=60`

### Opening the console

Press **F12** (or Ctrl+Shift+J in Chrome) and open the **Console** tab. In Development, the engine log appears there.
Every configuration prints the start-up markers `UE_RUN BOOT <phase> <ms>`, then `UE_RUN READY` when the game is ready,
and `UE_RUN ERROR <json>` if the page fails. `chrome://gpu` shows whether WebGPU is on and which adapter it uses.

## 5. Fast iteration

### Code-only changes

The fastest loop: build the game for the web, then put only the new module into the stage you already have.

```bat
Engine\Build\BatchFiles\Build.bat <Game> Wasm Development -Project=<Path>\<Project>.uproject
python -I Engine\Platforms\Wasm\Build\Tools\web\update_stage_binaries.py --project <Path>\<Project>.uproject --stage <StageFolder>\Wasm
```

`update_stage_binaries.py` copies the `.wasm` and `.js` files that changed into the stage, removes their stale `.br`
copies, and rewrites their size and sha1 in `wasm-cache.json`, so the page's cache fetches the new build. Reload the
page; nothing else is restaged. It refuses (and changes nothing) when the build has a file the stage doesn't list, so
stage once first. The stage it leaves has no compressed copy of the new module; that is fine for a local `serve.py`,
but do a full restage before you publish a build.

To restage instead (it also rewrites the `.br` copies), rebuild and restage without cooking again:

```bat
Engine\Build\BatchFiles\RunUAT.bat BuildCookRun -project=<Path>\<Project>.uproject -platform=Wasm ^
  -clientconfig=Development -build -skipcook -stage -pak -iostore -package ^
  -archive -archivedirectory=<OutputFolder> -unattended -utf8output
```

`-package` matters: it rewrites `wasm-manifest.json`, `wasm-cache.json` and the `.br` copies so the page sees the new
binaries. Development stages use Brotli quality 5 to keep this step fast.

### Config (.ini) changes

Config files are packed into the containers, so a config change needs a restage but no rebuild or recook. Use the
command above without `-build`. Changes to the Wasm project settings (the page's `<meta>` settings) are applied to
`index.html` at the same time. Changing `bTargetDesktopTier` is the exception: it needs a cook (section 3).

### Changes without restaging

- **Engine arguments:** use `?args=` in a Development page, or edit `UECommandLine.txt` in the stage root. The page
  re-reads it on every load.
- **Page files** at the stage root (`index.html`, scripts): edit them in place and reload. They are always revalidated.

### The browser's download cache

The service worker (`sw.js`) keeps every game file in the browser's Cache Storage, keyed by the file's SHA-1 in
`wasm-cache.json`. After a restage, the next load downloads only the files whose SHA-1 changed. You normally don't need to
do anything. To bypass or reset it:

- Load with `?sw=0`. Nothing is cached, and the worker is removed.
- In DevTools, go to **Application > Storage > Clear site data**. This also forgets the saved tier and GPU-check result.
- For a named browser started by Launch On, delete `<Project>/Saved/Wasm/BrowserProfile/<name>`.
- Keep the same port between runs if you **want** the cache: the cache belongs to the address, port included.

Don't serve with `--immutable` while iterating. It tells the browser never to recheck files, so you can get stale
pages.

## 6. Hosting on a web server

The staged `Wasm` folder is the site. Upload it as-is (never the `Wasm-Debug` folder). The host must:

| Requirement | Why |
|---|---|
| **HTTPS** | WebGPU, service workers and `SharedArrayBuffer` need a secure context. |
| `Cross-Origin-Opener-Policy: same-origin` and `Cross-Origin-Embedder-Policy: require-corp` on `index.html` and `sw.js` | Cross-origin isolation, for threads. Check that `crossOriginIsolated` is `true` in the console. |
| `Cross-Origin-Resource-Policy: same-origin` on every file (`cross-origin` for a CDN on another origin) | Under COEP, every file must opt in. |
| Correct MIME types: `application/wasm` (`.wasm`), `text/javascript` (`.js`), `application/json` (`.json`), `application/octet-stream` (`.ucas`, `.utoc`, `.pak`) | Streaming WebAssembly compilation needs `application/wasm`, and scripts with a wrong type are refused. |
| **Range requests** answered `206` with the raw bytes and no `Content-Encoding` | The engine reads containers in byte ranges. A compressed range corrupts them. |
| **No on-the-fly compression** of the wasm, scripts or containers | See the range rule above. |
| Optional: serve `<file>.br` with `Content-Encoding: br` and `Vary: Accept-Encoding` for whole-file GETs (no `Range` header) from browsers that accept `br` | Cuts the download roughly threefold. |
| `Cache-Control: no-cache` on every URL | The service worker versions files by SHA-1, so URLs must revalidate. `immutable` would pin old files. |
| Files as large as your largest staged file (often 100-300 MB) | Some hosts cap file size. |

Ready-made configurations are in `Engine/Platforms/Wasm/Build/Tools/deploy/templates/`: `nginx.conf`, `.htaccess`
(Apache), `web.config` (IIS), `netlify.toml` and `_headers` (Cloudflare Pages-style hosts; also staged at the stage root).
For Cloudflare R2, `Build/Tools/deploy/worker.js` sends `.br` for whole-file requests and raw bytes for ranges.

**A host that can't set headers** (for example GitHub Pages): turn on **Inject isolation headers**
(`bInjectIsolationHeaders=True`). The service worker then adds COOP, COEP and CORP itself, and the page reloads once on
the first visit. MIME types and range requests must still be right.

**Check a stage and a host:**

```bat
:: before upload: manifests, SHA-1s, .br files, no debug files, release scan
python Engine\Platforms\Wasm\Build\Tools\deploy\check_stage.py <OutputFolder>\Wasm
:: after upload: headers, types, ranges, .br, isolation (read-only)
python Engine\Platforms\Wasm\Build\Tools\deploy\webdoctor.py https://game.example.com/<folder>/
```

**Updates:** upload each build to a new folder and switch the site to it in one step (symlink, CDN origin path). Keep the
previous build online for a while, because open tabs still read its files. To turn off every visitor's cache, serve
`wasm-cache.json` as `{"sw": "off"}`. `BuildCookRun ... -deploy -WasmHost=static -WasmDeployPrefix=<id>` writes a full
deploy plan for you but never uploads anything. See [Deploy.md](Deploy.md).

**Embedding in another site:** the embedding page must also be cross-origin isolated, and the iframe needs
`allow="cross-origin-isolated"`. On a portal that shows the game in its own iframe (itch.io), turn on the portal's option
(itch.io: Edit game > Embed options > SharedArrayBuffer support): see
[Cross-origin isolation by host](Deploy.md#cross-origin-isolation-by-host).

## 7. Multiplayer

Browsers can't send UDP or open listening sockets. The web build's socket layer sends each UDP datagram as a WebSocket
message to a small relay, `ws_relay.py`. The relay forwards it as real UDP to the server and sends the replies back. The
engine's UDP net driver, sessions and travel work unchanged. The server is an ordinary Windows listen or dedicated
server, which sees each browser as a normal UDP client.

**Browsers can't host.** Binding a fixed port is refused (except the LAN beacon port), and listening is not supported,
so hosting checks return false. TCP stream sockets are not supported either.

### Join a LAN server

1. Start the server (a Windows build of the same game) as usual, for example on `192.168.1.20:7777`.
2. On the machine with the browser, start the relay:

   ```bat
   python -I Engine\Platforms\Wasm\Build\Tools\web\ws_relay.py
   ```

   By default it listens on `127.0.0.1:8889` and relays only to loopback and private addresses (`127.0.0.0/8`,
   `10.0.0.0/8`, `172.16.0.0/12`, `192.168.0.0/16`, `100.64.0.0/10`).
3. Serve and open the game from the same machine (for example with `serve.py` on `127.0.0.1`). By default the game looks
   for the relay at the page's host on port 8889 (`ws://`, or `wss://` on an `https` page).
4. Join through your game's UI, or with the `open 192.168.1.20:7777` console command. In Development you can also use
   `?args=192.168.1.20:7777`.

**LAN discovery** works too. The game's LAN beacon queries (UDP port 14001 by default, `[LANSession] LanAnnouncePort`) go
through the relay's `/beacon` channel and are broadcast on the relay's network. Use `--beacon-port <n>` if your game uses
another port.

### Join a remote server

- Let the relay reach the server's address with `--allow <network>`, for example `--allow 203.0.113.0/24`. Setting
  `--allow` replaces the default list, so add the private ranges again if you still need them.
- If the relay is not on the page's host or port 8889, tell the game where it is with `-WebRelay=<host>:<port>`. Shipping
  pages drop this from `?args=`, so put it in the **Page Args** setting (`PageArgs`) instead. Keep the default
  `-TaskGraphUseDynamicThreadCreation=1 -oversubscriptionratio=1.25` in that setting too.
- An `https` page can only reach `wss://`. Start the relay with `--tls-cert <pem> --tls-key <pem>`.
- The relay accepts pages served from its own IP address, loopback or machine name. Any other site must be listed with
  `--origin https://games.example.com`. This stops other web pages from using your relay to reach your network.
- To share one relay with other machines, use `--bind 0.0.0.0`. Note that this lets them send UDP into your network
  (within `--allow`).

HTTP requests from the engine are off on the web (`bUseNullHttp=true`): engine HTTP calls fail at once. A game that needs a
web backend calls JavaScript from the page (see [PageContract.md](PageContract.md)).

## 8. Shaders and pipelines on the web

- **WGSL text only.** WebGPU accepts shaders only as WGSL source text, never as precompiled GPU binaries. The cook
  translates every shader to WGSL, and the browser compiles it for the player's GPU on their machine.
- **First-use cost.** The browser compiles a render pipeline the first time something draws with it. The web renderer
  does this in the background and skips that draw until it's ready. New things (a menu, a HUD element, an effect) can
  therefore be missing or flicker for a few frames the first time they appear in a session. Firefox compiles one
  pipeline at a time, so its first start is much slower.
- **Prewarm lists fix this.** Record the pipelines your game uses, and the game compiles them at start-up, during the map
  load, before they are drawn:
  1. Run a Development build with `?args=-WebGPUPipelineRecord` and play through the menus and maps. Each new pipeline is
     logged as `UE_PIPELINE <shader format> <json>`.
  2. Save the console log (the harness writes `console.log` for you; for example
     `webrun.py run --stage <OutputFolder>\Wasm --fixture boot --args -WebGPUPipelineRecord --out <dir>`).
  3. Merge the logs into the project's lists:

     ```bat
     python -I Engine\Platforms\Wasm\Build\Tools\web\pipeline_list.py --out <Project>\Build\Wasm\PipelinePrewarm <console.log> [<more logs>]
     ```

     This writes one `PipelinePrewarm-<shader format>.jsonl` per tier. Several runs add up. `--replace` starts fresh.
  4. Package again. UAT stages each tier's list, and a player downloads only their tier's list.

  `Wasm.PipelinePrewarm` (default `1`) turns prewarming on or off. `Wasm.PipelineReportSeconds` (default 5) sets how often
  the log reports draws skipped while waiting for a pipeline. Use those reports to find gaps in your list.
- The engine's usual shader pipeline cache is off on the web (`r.ShaderPipelineCache.Enabled=0`). Prewarm lists replace
  it.
- If the cook can't translate a shader, it ships an empty stub and the game logs `Using a stub ... shader`.
  `-WebGPUPipelineLog` and `-WebGPUPipelineTimes` log pipeline creation.

## 9. Known limitations

- Safari is not supported. Firefox runs only the mobile tier. Chrome on Linux needs the Vulkan switches. macOS is not
  verified, and Apple GPUs and most phones lack the BC textures a default cook needs.
- Memory is 64-bit WebAssembly with a 1 GB initial and a 4 GB maximum heap.
- Chrome stops creating Web Workers at about 76. The page's default arguments make the task graph create threads on
  demand and keep its standby workers few (`-TaskGraphUseDynamicThreadCreation=1 -oversubscriptionratio=1.25`). Keep
  them if you change **Page Args**; a ratio of 1 leaves no standby worker, and a worker task that waits on another task
  can then deadlock.
- Desktop tier: no Nanite, no ray tracing, no 64-bit image atomics. Lumen reflections are off
  (`r.Lumen.Reflections.Allow=0`). It uses TAA rather than TSR by default (`r.AntiAliasingMethod=2` in `[WebGPU.SM5]`).
  Medium is the only validated quality level, and the GPU-check thresholds are placeholders until more hardware is
  measured.
- Missing fog or shadows, or geometry hidden by fog, can happen where a pass reads a depth texture that may also be
  written. A renderer fix is in progress. `ShowFlag.Fog 0` hides the fog symptom.
- Engine HTTP is off. There are no raw sockets: UDP works only through the relay, there is no TCP, and the browser can't
  host. Online subsystems that need native sockets don't run.
- Audio is decoded from Bink Audio, ADPCM or PCM only (no Opus, Vorbis or Rad decoders). Sound starts only after the
  player clicks or presses a key (browser rule). The **Start Mode** `Click` setting makes that click part of the start.
- Editor AI toolset plugins (`AIAssistant`, `AllToolsets`, `ToolsetRegistry`) crash the Wasm cook. Disable them in projects
  you package for the web.

## 10. Troubleshooting

| Problem | Fix |
|---|---|
| Build fails SDK validation for Wasm | With AutoSDK, sync `Host<OS>/Wasm/6.0.10` and leave `WASM_EMSDK_ROOT` and `EMSDK` unset. Otherwise install 6.0.10 and set `WASM_EMSDK_ROOT`. Check the `Looked at:` folder (UnrealBuildTool `-Verbose`) for a stale `EMSDK` (section 2). Restart the editor. |
| Blank page or `SharedArrayBuffer is not defined` | You opened the file from disk, or the server lacks COOP/COEP. Use `serve.py`, the `Play_` launcher, or Launch On. |
| `crossOriginIsolated` is `false` on your host | Add the headers from section 6, or turn on `bInjectIsolationHeaders`. |
| "This browser has no WebGPU" on Linux Chrome | Start Chrome with `--enable-features=Vulkan --use-angle=vulkan`. |
| The page says the browser can't run the game | Safari, or no 64-bit WebAssembly memory. Use desktop Chrome or Edge. Open `?compat=1` for the reason. |
| A message about texture formats | The GPU lacks `texture-compression-bc` (Apple GPUs, phones). **Required Texture Features** must match what the cook produces. |
| IoStore read errors, "bad header", corrupt data | The host compressed a range response, or answered a range with `200`. Turn off on-the-fly compression, serve `.br` only for whole files, and check with `webdoctor.py`. |
| The wasm compiles slowly (not streaming) | The host sends `.wasm` with a MIME type other than `application/wasm`. |
| Stuck at a loader error after uploading a new build | The host cached an old `index.html` or page script. Send `Cache-Control: no-cache` on every URL. |
| Pauses or a hang early in start-up | Chrome's Worker limit. Keep `-TaskGraphUseDynamicThreadCreation=1 -oversubscriptionratio=1.25` in **Page Args**. |
| Never gets the desktop tier | Check that `bTargetDesktopTier=True` was set before the cook (`wasm-tiers.json` must list `SM5`), and that the GPU has the features in section 1. Try `?tier=desktop` and look for the `-WebGPUSM5:` lines in the console. |
| An old build keeps loading after a restage | Load with `?sw=0` or clear site data (section 5). Make sure the stage was packaged (`-package`). |
| `SW CACHE_PUT_FAILED` / `SW STORE_BROKEN` in the console | The browser's storage quota for the site is full. The game still loads from the network. Free space or allow persistent storage. |
| Elements missing or flickering the first time they appear | Pipelines compiling on first use. Add a prewarm list (section 8). |
| Call stacks show `wasm-function[123]` | Symbolize with the map from `Wasm-Debug`: `python Engine\Platforms\Wasm\Build\Tools\deploy\symbolize.py --symbols <OutputFolder>\Wasm-Debug\<Project>\Binaries\Wasm\<Game>.js.symbols stack.txt` |
| Multiplayer: `WEB SOCKETS relay error` / `relay closed` | Make sure the relay is running and reachable at the page's host on port 8889, or set `-WebRelay=`. If the relay logs `refused`, the server address is outside `--allow`. If it logs `refused_origin`, add the page's site with `--origin`. An `https` page needs a `wss` relay (`--tls-cert`/`--tls-key`). |
| Link fails on undefined `opus_*` | Voice links the libOpus the platform ships. If your engine lacks it, add `"PlatformDenyList": ["Wasm"]` to the `OnlineSubsystemUtils` and `OnlineSubsystemNull` plugin entries in the `.uproject`. |
| The cook crashes in `ToolsetRegistry` | Disable the editor AI toolset plugins in the project. |
| The link runs out of memory | Link one target at a time, and cut unused plugins and modules. |
| The deploy plan is blocked by the release scan | Package with `-clientconfig=Shipping`, and keep debug files in `Wasm-Debug`. |

More detail: [Troubleshooting.md](Troubleshooting.md), [Debugging.md](Debugging.md), [Deploy.md](Deploy.md),
[PageContract.md](PageContract.md).
