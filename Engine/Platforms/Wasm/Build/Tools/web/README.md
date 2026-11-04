# The web test harness (UE 5.9, `Engine/Platforms/Wasm/Build/Tools/web`)

One command measures any staged Wasm build in Chrome and writes `result.json` v1: the same tool on a desk, on a build
machine and on EMA hosts. It is the engine copy of the harness the large-game web port and Excavator grew (INF-11 writes v1 here; POL-50 makes it
shippable with a UAT `WebTest` command; MCP-17 wraps it as agent tools). Team scripts import these files; they do not fork
them (PLAN.md D-13, C-7).

| File | What |
|---|---|
| `webrun.py` | one measurement: serve the stage, drive Chrome, read OPFS back, write `result.json` v1 (`run`, `stamp`, `verify`, `upgrade`, `fixtures`) |
| `run_page.py` | drives one page with Playwright: markers, input steps, screenshots, memory samples, traces, OPFS reads, a hard watchdog |
| `serve.py` | the stage server: COOP/COEP/CORP, single byte ranges, `.br` with Content-Encoding, `--net` shaping, a byte log; HTTPS with a certificate you supply (`--tls-cert <pem> --tls-key <pem>`, for LAN and phone tests: a page opened from another device needs a secure context) |
| `load_report.py` | bytes sent before READY and in total, per file, from the server's byte log |
| `update_stage_binaries.py` | after a code-only rebuild (`Build.bat <Game> Wasm <Config>`), puts the new module into an existing stage without restaging: copies the changed `.wasm`/`.js`, drops their stale `.br`, and rewrites their size and sha1 in `wasm-cache.json` so the page's cache fetches the new build (content, config or page changes still need a stage) |
| `host_calib.py` | a 15 s host speed probe for EMA web jobs (speed tiers the container cannot see) |
| `regress_gate.py` | POL-51's look and performance regression gate: a reference and a candidate build measured interleaved (loadpair and the `look` fixture), judged against a project's stored floors (boot and frame medians, bytes before READY, health counters, look inside the A/A spread); `evaluate`, `floors`, `local` (this machine's Chrome), `selftest`; for automation sets (EngineTest) `tests-floors` and `tests-evaluate` gate per test and tier (a floor-passing test that stops passing, or fewer tests run than the floor's A/A spread allows, fails; A/A-flaky tests are listed, not gated); exit 1 on a regression |
| `selftest/` | a fake stage and `selftest.py`: the whole chain in headless Chrome with `--disable-gpu`, no engine; `tls_selftest.py`: serve.py over HTTPS with a throwaway certificate from the local `openssl` (argument checks only without it); `update_stage_selftest.py`: update_stage_binaries.py on a fake project and stage |
| `requirements.txt` | Python 3.10+, Playwright 1.64.1 (Chrome itself is the installed Google Chrome) |

The platform-neutral core is `Engine/Extras/AgentTools/run/` (native runs use it too): `markers.py` (the marker contract),
`result_v1.py` (result.json v1), `fixtures.py` + `fixtures.json` (the run fixtures), `native_run.py`, `scoreboard.py`. The web
scripts find it there, or in `../run` inside an EMA bundle, or through `UE_RUN_CORE`.

## Commands

```bat
:: one boot of a staged build (headed Chrome, off-screen), 300 Mbit/s 20 ms (Q-28's default profile)
python Engine\Platforms\Wasm\Build\Tools\web\webrun.py run --stage <stage>\Wasm --fixture boot --out <dir>
:: cold then warm on one origin (the service worker's cache), at 50 Mbit/s
python ...\webrun.py run --stage <stage>\Wasm --fixture boot --profile pair --net 50mbit --out <dir>
:: frames after READY; a project's own fixtures
python ...\webrun.py run --stage <stage>\Wasm --fixture idle --out <dir>
python ...\webrun.py run --stage <stage>\Wasm --fixtures <Project>\Build\Wasm\fixtures.json --fixture <name> --out <dir>
:: an Wasm test program (WasmSmoke, WebGPUHello): WEBSMOKE / WEBGPUHELLO PASS
python ...\webrun.py run --stage <stage> --fixture smoke --out <dir>
:: the stage's identity (EMA uploads are checked against it)
python ...\webrun.py stamp --stage <stage>\Wasm --tree <tree> --config Development
python ...\webrun.py verify --stage <copy of the stage>
:: the self-test (no engine, no GPU)
python ...\selftest\selftest.py
```

Exit code: 0 when every measured load passed, else the failing load's `exit_code`; 2 for a setup error of the tool.

## Fixtures

`fixtures.json` (run core) holds the engine's generic fixtures: `boot` (to READY, then 10 s), `idle` (60 s after READY),
`perf` (10 s warm-up, 30 s measured), `soak` (30 minutes, memory every 10 s), `page` (no engine markers; ended by
`--stop-on <regex>`), `smoke` (the Wasm test programs). A project file of the same shape adds fixtures or overrides keys
(map, args, expect, timeout, opfs, page arguments). Placeholders in `args` expand from the `switches` block:

| Placeholder | Switch (names confirmed by POL-10, 2026-10-31; UE ignores a switch it does not read) |
|---|---|
| `{harness}` | `-UERunHarness`: print markers to stdout too natively (Wasm always prints the UE_RUN lines) |
| `{time_origin}` | `-UERunTimeOrigin=<epoch ms>`: the run's origin for the markers' `<ms>` fields; native_run.py passes the launch time, on the web the page passes its navigation start (the web harness drops it) |
| `{frame_log}` | `-UERunFrameLog=<path>` (a native-runner output; Wasm ignores it): the frame log (`/<Project>/Saved/Web/framelog.csv` on the web, OPFS) |
| `{marker_log}` | `-UERunMarkerLog=<path>` (native output): every marker appended to a file (for runs whose console is lost) |
| `{exit_after_ready:<s>}` | `-UERunExitAfterReady=<s>`: `UE_RUN DONE 0` and exit s seconds after READY (the WasmPage bridge honours it) |
| `{result_file}` | `-ResultFile=<path>`: AIX-3's in-process result file, merged into `process_result` |

Until the engine reads those switches the run ends by the harness's own rules: `stop_after_ready` (seconds after the first
READY marker: the run ends as "stopped", which is not a failure), `stop_after` (seconds after the page load) or the timeout.

## Markers (PLAN.md 2.10; POL-10 owns the contract, AIX-3 the native writer)

Console lines, anywhere in a line: `UE_RUN BOOT <phase> <ms>` (page, wasm_compiled, runtime_ready, engine_preinit,
engine_init, map_loaded, first_frame, ready), `UE_RUN READY [<ms>]`, `UE_RUN DONE <code>`, `UE_RUN CONFIG <json>`,
`UE_RUN ERROR <json|text>`, and `UE_RUN <WORD> ...` for a project's own events. Any marker may end with ` t=<ms>` (the
process's clock since the run's origin: navigation start on the web, process start natively). For one release the harness
also reads the large-game web port's and Excavator's spellings (`FNAD_BOOT`, `FNAD_INTERACTIVE`, `FNAD_CONFIG`, `FNAD_<WORD>`, `HARNESS EXIT`,
`HARNESS READY`, `LOADING_READY`, `LOADTIME <name> <ms>`) and says so in `warnings`. Page lines: `HARNESS ABORT`,
`HARNESS SHOT <name>`, `WEBGPU ERROR`, `WEBSMOKE PASS|FAIL`, `WEBGPUHELLO PASS|FAIL`.

Exit codes: 0 ok, 1 error, 3 fatal or crash, 124 timeout, 125 no progress, 126 hang, 130 killed.

## result.json v1

Read `pass`, `reasons`, `exit_code` and `config` before any number. Sections: `machine`, `browser` (Chrome's full version
and the WebGPU adapter: a number counts only on a hardware adapter), `display_hz`, `build` (stage, wasm sha1, the stamp),
`run` (fixture, profile, net, cpus, headed, UE args, url), `config` (`UE_RUN CONFIG`), `world`, `markers_s` (boot phases,
`ready`, `done`, the page's LOADTIME marks, first time of each event; seconds since the origin), `ue_markers` (every marker),
`frames_v1` (from the frame log: p50/p95/p99/max, share over 2x the median, per-thread p50s), `counters` (WebGPU errors,
device lost, aborts, UE_RUN ERROR, ensures, missing content, stub hits, smoke verdicts), `render_waits` (the WebGPU RHI's
end-drawing lines), `crash`, `memory`, `bytes` (before READY and in total, from the server's byte log), `process_result`.

`pass` is false, with `reasons`, on: a timeout; a non-zero `UE_RUN DONE`; no `UE_RUN DONE` unless the harness stopped the run
on time; an abort or wasm trap; `UE_RUN ERROR`; WebGPU errors; device lost; stub hits; a smoke FAIL; and what the fixture
expects (`ready`, `boot`, `smoke`, `map`, `markers`, `max_missing`).

## Measurement rules (the large-game web port and Excavator, kept)

- Frame and pacing numbers need headed Chrome: a headless page runs requestAnimationFrame at about 15 Hz. Headed runs open
  off-screen (`--window-position=-32000,-32000`); `--on-screen` shows the window.
- Shape the network at the server (`--net`), not with DevTools: DevTools throttling misses the service worker's fetches.
- Warm means the same origin after the cold load settled (`--profile pair` keeps one port and waits for the byte log to go
  quiet before the warm load).
- Compare arms only within one job and one host class; EMA hosts drift about 40 % across hours (the large-game web port T1a).
- Headless WebGPU on Linux GPU hosts needs `--enable-features=Vulkan --use-angle=vulkan --use-vulkan=native
  --disable-vulkan-surface` (the EMA probes set `PROBE_CHROME_FEATURES` and `PROBE_CHROME_ARGS`).
