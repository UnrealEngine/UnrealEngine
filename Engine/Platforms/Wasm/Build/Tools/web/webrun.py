"""One browser measurement of a staged Wasm build, the same on a desktop and in the cloud (UE 5.9 harness, INF-11/POL-50).

Usage:
  python webrun.py run --stage <staged Wasm dir> --fixture <fixture> --out <dir> [--fixtures <project fixtures.json>]
         [--profile cold|warm|pair] [--net none|300mbit|50mbit|10mbit|<Mbit>/<ms>] [--cpus N] [--headless] [--trace]
         [--args "<more UE args>"] [--query "<page query>"] [--timeout <s>] [--pull <opfs path> <dest>] ...
  python webrun.py run --url http://127.0.0.1:8800/index.html --fixture <fixture> --out <dir> ...
         (a page served elsewhere: no byte log, so no bytes in result.json)
  python webrun.py stamp --stage <dir> --tree <tree> --config Shipping|Development|Test
  python webrun.py verify --stage <dir>          (the stage, or an uploaded copy, against its stamp's hashes)
  python webrun.py upgrade <run dir> ...         (rebuild result.json v1 in place)
  python webrun.py fixtures [--fixtures <file>]  (the fixture table)

Ported from the large-game web port's Tools/web/webrun.py (2026-10-31; from Excavator's w175 Tools/Web/webrun.py), with the large-game web port's game
fixtures replaced by the engine's generic ones (Engine/Extras/AgentTools/run/fixtures.json: boot, idle, perf, soak, page,
smoke) and the project's own from --fixtures. `run` serves the stage (serve.py, with --net shaping and a byte log), drives
Chrome (run_page.py), reads the frame log and the marker file back from OPFS (the project's Saved folder is OPFS's root
with lower-case names), and writes result.json v1 (result_v1.py; markers.py) into each load's folder: <out> for cold or
warm, <out>/cold and <out>/warm for a pair. Its last line per load is the brief.

- Frame and pacing numbers need headed Chrome (a headless page runs requestAnimationFrame at about 15 Hz; EMA's headless
  Chrome without the Vulkan switches is SwiftShader), so every fixture runs headed (off-screen) unless --headless.
- --cpus N runs Chrome on N of this process's CPUs and reports navigator.hardwareConcurrency N: the laptop proxy.
- --net shapes on the server (serve.py), so the service worker's fetches are shaped too (Q-28 profiles).
- --trace writes a DevTools trace (trace.json); it slows the run a lot, so its times are not numbers.
- --profile warm loads once to fill the caches and measures the second load; pair keeps both.
Exit code: 0 when every measured load passed, else the first failing load's exit_code (1 error, 3 crash, 124 timeout);
2 on a setup error of this tool.
"""

from __future__ import annotations

import argparse
import datetime
import hashlib
import json
import os
import platform
import re
import shutil
import socket
import subprocess
import sys
import time
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent


def _core() -> Path:
    """The platform-neutral run core (markers.py, result_v1.py, fixtures.py): Engine/Extras/AgentTools/run in the engine,
    ../run in an EMA bundle, UE_RUN_CORE to override. Scripts may run under `python -I`, so the path is added by hand."""
    engine = HERE.parents[4] if len(HERE.parents) > 4 else HERE
    for candidate in (os.environ.get("UE_RUN_CORE"), HERE.parent / "run", engine / "Extras" / "AgentTools" / "run", HERE):
        if candidate and (Path(candidate) / "result_v1.py").is_file():
            return Path(candidate)
    raise SystemExit("webrun: no result_v1.py (set UE_RUN_CORE to Engine/Extras/AgentTools/run)")


CORE = _core()
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(CORE))
import fixtures as F  # noqa: E402
import markers as M  # noqa: E402
import result_v1  # noqa: E402

LEAN_TRACE = ("-*,devtools.timeline,disabled-by-default-devtools.timeline,v8.execute,disabled-by-default-v8.cpu_profiler,"
              "blink.user_timing")  # --trace-categories lean: what a CPU profile of the start-up needs
STATIONS = {}  # host name -> short label for result files; fill locally if wanted
HARNESS = "webrun v1 (UE 5.9 engine harness)"


def free_port() -> int:
    with socket.socket() as probe:
        probe.bind(("127.0.0.1", 0))
        return probe.getsockname()[1]


def sha1(path: Path) -> str:
    digest = hashlib.sha1()
    with open(path, "rb") as handle:
        for block in iter(lambda: handle.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def _run(command: list[str], cwd: str | None = None) -> str | None:
    try:
        done = subprocess.run(command, cwd=cwd, capture_output=True, text=True, timeout=20)
        return done.stdout.strip() if done.returncode == 0 else None
    except (OSError, subprocess.SubprocessError):
        return None


def git_state(root: str | Path) -> dict | None:
    root = str(root)
    head = _run(["git", "-C", root, "rev-parse", "HEAD"])
    if head is None:
        return None
    dirty = _run(["git", "-C", root, "status", "--porcelain", "--untracked-files=no"])
    return {"commit": head, "branch": _run(["git", "-C", root, "branch", "--show-current"]),
            "describe": _run(["git", "-C", root, "describe", "--tags", "--always"]),
            "dirty": None if dirty is None else bool(dirty)}  # None: git status failed or timed out (unknown, not clean)


def machine_info() -> dict:
    station = os.environ.get("UE_STATION") or STATIONS.get(socket.gethostname().upper())
    info = {"host": socket.gethostname(), "station": station, "os": platform.platform(), "cpu": platform.processor() or None,
            "logical_cpus": os.cpu_count(), "ema_pool": os.environ.get("PROBE_POOL")}
    if os.name == "nt":
        cpu = _run(["powershell", "-NoProfile", "-Command", "(Get-CimInstance Win32_Processor | Select-Object -First 1).Name"])
        info["cpu"] = cpu or info["cpu"]
    elif Path("/proc/cpuinfo").is_file():
        for line in Path("/proc/cpuinfo").read_text(errors="replace").splitlines():
            if line.startswith("model name"):
                info["cpu"] = line.split(":", 1)[1].strip()
                break
    gpu = _run(["nvidia-smi", "--query-gpu=name,driver_version,memory.total", "--format=csv,noheader"])
    if gpu:
        name, driver, memory = (part.strip() for part in gpu.splitlines()[0].split(","))
        info["gpu"], info["gpu_driver"], info["gpu_memory"] = name, driver, memory
    return info


def config_of(name: str) -> str:
    """UE's binary names: <Project>.js is Development, <Project>-Wasm-<Config>.js any other configuration."""
    match = re.search(r"-Wasm-(\w+)\.(?:js|wasm)$", name)
    return match.group(1) if match else "Development"


def game_binaries(stage: Path) -> list[Path]:
    """The game's .js files the page can load, in wasm-manifest.json order: wasm-loader.js loads the first one listed under
    <Project>/Binaries/Wasm/, and Emscripten then loads the .wasm of the same name."""
    manifest = result_v1._load(stage / "wasm-manifest.json") or []
    listed = [stage / f["url"] for f in manifest if isinstance(f, dict)
              and re.match(r"^[^/]+/Binaries/Wasm/[^/]+\.js$", f.get("url", ""))]
    return listed or sorted(stage.glob("*/Binaries/Wasm/*.js"))


def project_of(stage: Path | None) -> str:
    """The project folder the stage's game binary lives in (OPFS holds that project's Saved folder at its root)."""
    if stage is None:
        return "UE59WebTest"
    scripts = game_binaries(stage)
    if scripts:
        return scripts[0].relative_to(stage).parts[0]
    projects = [p.parent.name for p in stage.glob("*/*.uproject")]
    return projects[0] if projects else "UE59WebTest"


def opfs_path(ue_path: str, saved: str) -> str:
    """/Project/Saved/Web/x.csv -> web/x.csv (WasmFS: the Saved folder is OPFS's root, names lower-case)."""
    root = saved.split("/Saved/")[0] + "/Saved/"
    return ue_path.removeprefix(root).lower() if ue_path.startswith(root) else ue_path.lstrip("/").lower()


def loaded_wasm(stage: Path, config: str | None = None) -> tuple[Path | None, list[str]]:
    """The wasm the page loads (or the one of `config`), and the configurations the stage holds binaries of."""
    scripts = game_binaries(stage)
    configs = sorted({config_of(js.name) for js in scripts})
    chosen = [js for js in scripts if config is None or config_of(js.name) == config]
    wasm = chosen[0].with_suffix(".wasm") if chosen else None
    return (wasm if wasm and wasm.is_file() else None), configs


def build_info(stage: Path) -> dict:
    """The stage's build-stamp.json (webrun.py stamp) and the wasm the page loads, by its sha1."""
    stamp = result_v1._load(stage / "build-stamp.json")
    wasm, configs = loaded_wasm(stage)
    out = {"stage": str(stage), "project": project_of(stage), "stamp": stamp, "configs_in_stage": configs}
    if len(configs) > 1:
        out["mixed_stage"] = True  # the page loads whichever the manifest lists first: package into an empty stage
    if wasm:
        out["wasm"] = wasm.relative_to(stage).as_posix()
        out["config"] = config_of(wasm.name)
        out["wasm_sha1"] = sha1(wasm)
        out["wasm_bytes"] = wasm.stat().st_size
        if stamp and stamp.get("wasm_sha1") and stamp["wasm_sha1"] != out["wasm_sha1"]:
            out["stamp_stale"] = True  # binaries restaged after the stamp: its commits may not be this wasm's
    return out


def set_affinity(cpus: int | None):
    """Limit this process to its first N allowed CPUs (children inherit it); return a function that restores the old set."""
    if not cpus:
        return lambda: None
    if hasattr(os, "sched_setaffinity"):
        before = os.sched_getaffinity(0)
        os.sched_setaffinity(0, sorted(before)[:cpus])
        return lambda: os.sched_setaffinity(0, before)
    import ctypes
    kernel = ctypes.windll.kernel32
    process = kernel.GetCurrentProcess()
    current, system = ctypes.c_size_t(), ctypes.c_size_t()
    kernel.GetProcessAffinityMask(process, ctypes.byref(current), ctypes.byref(system))
    allowed = [bit for bit in range(64) if current.value >> bit & 1]
    mask = sum(1 << bit for bit in allowed[:cpus])
    kernel.SetProcessAffinityMask(process, ctypes.c_size_t(mask))
    return lambda: kernel.SetProcessAffinityMask(process, current)


class SetupError(RuntimeError):
    """The harness itself could not run the load (the server never came up): exit 2, not a game failure."""


# What a load leaves in its folder; a reused --out must not leak an earlier load's files into this result (review R5)
LOAD_FILES = ("console.log", "console.log.gz", "result.json", "load.json", "browser.json", "mem.jsonl", "trace.json",
              "webrun.json", "final.png", "serve.err")


def one_load(args, fixture: dict, out: Path, context: dict, keep_profile: Path | None, saved: str) -> dict:
    out.mkdir(parents=True, exist_ok=True)
    for name in LOAD_FILES:
        (out / name).unlink(missing_ok=True)
    for folder in ("opfs", "video"):
        shutil.rmtree(out / folder, ignore_errors=True)
    port = args.port or free_port()
    log = out / "serve.jsonl"
    log.unlink(missing_ok=True)
    serve = [sys.executable, str(HERE / "serve.py"), "--root", str(args.stage), "--port", str(port), "--log-json", str(log)]
    if args.net and args.net != "none":
        serve += ["--net", args.net]
    if args.immutable:
        serve.append("--immutable")
    # The page's ?args= decide the command line, and UE takes a map only from the first token: lead with the stage's whole
    # line (minus -project=, which the loader adds) unless --map names another map (the large-game web port a measured run lost switches so)
    stage_tokens: list[str] = []
    stage_line = Path(args.stage) / "UECommandLine.txt" if args.stage else None
    if stage_line and stage_line.is_file():
        stage_tokens = [t for t in stage_line.read_text(encoding="utf-8-sig", errors="replace").split()
                        if not t.lower().startswith("-project=")]
    first_map = args.map or fixture.get("map", "")
    if first_map:
        stage_tokens = [first_map] + [t for t in stage_tokens if not t.startswith("/")]
    ue_args = " ".join(filter(None, [*stage_tokens, fixture["args"], args.args]))
    if args.url:
        url = args.url + (("&" if "?" in args.url else "?") + args.query if args.query else "")
    else:
        url = f"http://127.0.0.1:{port}/index.html" + (f"?{args.query}" if args.query else "")
    context = {**context, "ue_args": ue_args, "url": url, "started_utc": datetime.datetime.now(datetime.timezone.utc).isoformat()}
    (out / "context.json").write_text(json.dumps(context, indent=1), encoding="utf-8")
    server = None if args.url else subprocess.Popen(serve, stderr=open(out / "serve.err", "w"))
    try:
        up = server is None
        for _ in range(0 if args.url else 50):
            if server.poll() is not None:
                break  # serve.py exited (a busy port, a bad --root): no point waiting
            try:
                urllib.request.urlopen(f"http://127.0.0.1:{port}/index.html", timeout=1).read(1)
                up = True
                break
            except OSError:
                time.sleep(0.2)
        if not up:
            code = server.poll()
            server.terminate()
            err = (out / "serve.err").read_text(encoding="utf-8", errors="replace").strip()[-600:]
            raise SetupError(f"serve.py on port {port} did not come up (exit {code}): {err or 'no output'}")
        if server is not None:
            log.write_text("", encoding="utf-8")  # drop the probe request
        timeout = args.timeout or fixture["timeout"]
        # --args=<value>: a value such as "-log" alone reads as an option to argparse (the selftest's timeout case)
        page_args = ["--no-harness"] if args.no_page_args else [f"--args={ue_args}"]
        opfs = [opfs_path(saved + name, saved) for name in (F_FRAME, F_MARKERS)] + list(fixture.get("opfs") or [])
        page = [sys.executable, str(HERE / "run_page.py"), "--url", url, *page_args, "--timeout", str(timeout),
                "--out", str(out), "--opfs", *opfs, *fixture.get("page", [])]
        if not args.headless:
            page.append("--headed")
        if args.on_screen:
            page.append("--on-screen")
        for switch in args.chrome_arg:
            page.append("--chrome-arg=" + switch)
        steps = [f"{float(t):g}:shot=t{float(t):03.0f}s" for t in filter(None, args.shots.split(","))]
        stop_after = fixture.get("stop_after") or (args.no_page_args and min(timeout - 30, 120))
        if stop_after:
            steps.append(f"{stop_after}:stop=1")
        stop_after_ready = args.stop_after_ready if args.stop_after_ready is not None else fixture.get("stop_after_ready", 0)
        if stop_after_ready:
            page += ["--stop-after-ready", str(stop_after_ready)]
        if args.stop_on:
            page += ["--stop-on", args.stop_on]
        if args.video:
            page.append("--video")
        if steps:
            if "--input" in page:
                at = page.index("--input") + 1
                page[at] = ";".join(filter(None, [page[at], *steps]))
            else:
                page += ["--input", ";".join(steps)]
        if args.mem_every or fixture.get("mem_every"):
            page += ["--mem-every", str(args.mem_every or fixture["mem_every"])]
        if args.cpus:
            page += ["--hardware-concurrency", str(args.cpus)]
        for source, dest in args.pull:
            page += ["--pull", f"{opfs_path(source, saved) if source.startswith('/') else source}={dest}"]
        if args.trace:
            page += ["--trace-file", str(out / "trace.json")]
            if args.trace_categories:
                page.append("--trace-categories=" + (LEAN_TRACE if args.trace_categories == "lean" else args.trace_categories))
        if keep_profile is not None:
            page.append("--keep-profile")
        if (context.get("profile") in ("cold", "prime") and args.profile != "cold" and not args.url
                and args.cold_settle_max != 0):
            # the first load of a pair caches everything before the warm load (--cold-settle-max 0: leave at once)
            page += ["--settle-log", str(log), "--settle-max", str(args.cold_settle_max if args.cold_settle_max else 180)]
        restore = set_affinity(args.cpus)
        try:
            child = subprocess.Popen(page)
        finally:
            restore()
        code = child.wait()
    finally:
        if server is not None:
            server.terminate()
            server.wait(timeout=10)
    if server is not None:
        subprocess.call([sys.executable, str(HERE / "load_report.py"), "--serve-log", str(log), "--run", str(out), "--stage",
                         str(args.stage), "--json", str(out / "load.json")], stdout=subprocess.DEVNULL)
    result = result_v1.build(out, context=context, fixture=context["fixture"])
    if args.headless and fixture.get("frames"):
        result["warnings"].append("headless: requestAnimationFrame runs at about 15 Hz, so the frame numbers do not count")
    result["run_page_exit"] = code
    (out / "result.json").write_text(json.dumps(result, indent=1), encoding="utf-8")
    print(f"webrun {out.name}: {result_v1.brief(result)}", flush=True)
    return result


F_FRAME, F_MARKERS = "framelog.csv", "markers.txt"


def cmd_run(args) -> int:
    data = F.load(args.fixtures)
    if args.fixture not in data["fixtures"]:
        print(f"webrun: no fixture {args.fixture} (have: {', '.join(F.names(data))})", file=sys.stderr)
        return 2
    out = Path(args.out).resolve()
    stage = None
    if not args.url:
        if not args.stage:
            print("webrun: --stage or --url", file=sys.stderr)
            return 2
        stage = Path(args.stage).resolve()
        if not (stage / "index.html").is_file():
            print(f"webrun: no index.html in {stage}", file=sys.stderr)
            return 2
        args.stage = str(stage)
    project = args.project or project_of(stage)
    saved = F.saved_web(data, project)
    global F_FRAME, F_MARKERS
    F_FRAME = (data.get("saved") or {}).get("frame_log", F_FRAME)
    F_MARKERS = (data.get("saved") or {}).get("marker_log", F_MARKERS)
    fixture = F.expand(data, args.fixture, saved + F_FRAME, saved + F_MARKERS)
    if args.url:
        args.net = "none"  # a page served elsewhere is not shaped by this harness: do not label it with a profile
    elif args.net is None:
        args.net = fixture.get("net") or "none"
    context = {"fixture": args.fixture, "profile": args.profile, "net": args.net or "none", "cpus": args.cpus,
               "headed": not args.headless, "machine": machine_info(), "project": project,
               "fixtures_file": data.get("project_file"),
               "build": build_info(stage) if stage else {"url": args.url},
               "expect": {**(fixture.get("expect") or {}),
                          **({"max_missing": args.fail_on_missing_content} if args.fail_on_missing_content is not None else {}),
                          **({"allow_missing": args.allow_missing} if args.allow_missing else {})},
               "harness": HARNESS}
    # One port for every load of this run: the service worker and its Cache Storage belong to the origin, so a warm load on
    # a fresh port finds an empty cache and downloads everything again (the large-game web port a measured run)
    args.port = args.port or free_port()
    try:
        return finish(args, fixture, out, context, saved)
    except SetupError as error:
        print(f"webrun: setup error: {error}", file=sys.stderr)
        return M.EXIT_SETUP


def finish(args, fixture: dict, out: Path, context: dict, saved: str) -> int:
    results = {}
    if args.profile == "cold":
        results["cold"] = one_load(args, fixture, out, context, None, saved)
    else:
        first = out / ("cold" if args.profile == "pair" else "prime")
        results["cold" if args.profile == "pair" else "prime"] = one_load(
            args, fixture, first, {**context, "profile": "cold" if args.profile == "pair" else "prime"}, None, saved)
        second = out / "warm" if args.profile == "pair" else out
        shutil.rmtree(second / "profile", ignore_errors=True)
        if not (first / "profile").is_dir():
            raise SetupError(f"the first load left no Chrome profile in {first} (see its console.log): no warm load")
        shutil.copytree(first / "profile", second / "profile", ignore=shutil.ignore_patterns("Singleton*", "*.lock"))
        results["warm"] = one_load(args, fixture, second, {**context, "profile": "warm"}, second / "profile", saved)
    measured = {k: v for k, v in results.items() if k != "prime"}
    (out / "webrun.json").write_text(json.dumps({k: {"pass": v["pass"], "exit_code": v.get("exit_code"), "reasons": v["reasons"],
                                                     "brief": result_v1.brief(v)} for k, v in results.items()}, indent=1),
                                     encoding="utf-8")
    failing = [r for r in measured.values() if not r["pass"]]
    return int(failing[0].get("exit_code") or M.EXIT_ERROR) if failing else 0


def stage_hashes(stage: Path) -> dict[str, str]:
    """sha1 of every staged file but the stamp itself, by its path with forward slashes."""
    return {path.relative_to(stage).as_posix(): sha1(path) for path in sorted(stage.rglob("*"))
            if path.is_file() and path.name != "build-stamp.json"}


def stage_digest(files: dict[str, str]) -> str:
    """One sha1 for a whole stage: of its sorted 'path sha1' lines (so EMA can compare an upload in one value)."""
    return hashlib.sha1("".join(f"{path} {digest}\n" for path, digest in sorted(files.items())).encode()).hexdigest()


def cmd_stamp(args) -> int:
    stage = Path(args.stage).resolve()
    wasm, configs = loaded_wasm(stage, args.config)
    if len(configs) > 1:
        print(f"webrun stamp: {stage} holds {', '.join(configs)} binaries; the page loads whichever its manifest lists first. "
              "Package into an empty stage, then stamp.", file=sys.stderr)
        return 2
    if wasm is None:
        print(f"webrun stamp: no {args.config} game binary in {stage} (found: {', '.join(configs) or 'none'})", file=sys.stderr)
        return 2
    files = stage_hashes(stage)
    stamp = {"written_utc": datetime.datetime.now(datetime.timezone.utc).isoformat(), "config": args.config,
             "tree": git_state(args.tree), "host": socket.gethostname(), "project": project_of(stage),
             "wasm": wasm.relative_to(stage).as_posix(), "wasm_sha1": sha1(wasm),
             "note": args.note, "stage_sha1": stage_digest(files), "files": files}
    (stage / "build-stamp.json").write_text(json.dumps(stamp, indent=1), encoding="utf-8")
    print(json.dumps({k: v for k, v in stamp.items() if k != "files"}, indent=1) + f"\n{len(files)} files hashed")
    return 0


def cmd_verify(args) -> int:
    """Check a stage (or an uploaded copy of one) against its build-stamp.json: every file there, unchanged, nothing extra."""
    stage = Path(args.stage).resolve()
    stamp = result_v1._load(stage / "build-stamp.json")
    if not stamp or "files" not in stamp:
        print(f"webrun verify: {stage} has no build-stamp.json with file hashes (stamp it with webrun.py stamp)")
        return 2
    now = stage_hashes(stage)
    missing = sorted(set(stamp["files"]) - set(now))
    extra = sorted(set(now) - set(stamp["files"]))
    changed = sorted(p for p in set(now) & set(stamp["files"]) if now[p] != stamp["files"][p])
    for label, paths in (("missing", missing), ("extra", extra), ("changed", changed)):
        for path in paths[:20]:
            print(f"{label}: {path}")
    ok = not (missing or extra or changed)
    print(f"webrun verify: {'match' if ok else 'MISMATCH'} ({len(now)} files, stage_sha1 {stage_digest(now)}, stamp "
          f"{stamp.get('stage_sha1')}; {len(missing)} missing, {len(extra)} extra, {len(changed)} changed)")
    return 0 if ok else 1


def cmd_upgrade(args) -> int:
    for run in args.runs:
        result = result_v1.build(Path(run), fixture=args.fixture)
        (Path(run) / "result.json").write_text(json.dumps(result, indent=1), encoding="utf-8")
        print(f"{run}: {result_v1.brief(result)}")
    return 0


def cmd_fixtures(args) -> int:
    return F.main(["--fixtures", args.fixtures] if args.fixtures else [])


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = parser.add_subparsers(dest="command", required=True)
    run = sub.add_parser("run")
    run.add_argument("--stage", default="")
    run.add_argument("--fixture", required=True, help="boot, idle, perf, soak, page, smoke, or one from --fixtures")
    run.add_argument("--fixtures", default=None, help="the project's fixtures.json (same shape as the engine's; wins by key)")
    run.add_argument("--project", default="", help="the project whose Saved folder OPFS holds (default: from the stage)")
    run.add_argument("--out", required=True)
    run.add_argument("--profile", choices=["cold", "warm", "pair"], default="cold")
    run.add_argument("--net", default=None, help="none, 300mbit (20 ms), 50mbit (40 ms), 10mbit (80 ms) or <Mbit>/<ms> "
                     "(serve.py); default: the fixture's (boot: 300mbit), else none")
    run.add_argument("--cold-settle-max", type=float, default=None, help="pair/warm: how long the first load may wait for the "
                     "service worker to finish caching (default 180 s; 0 = leave as soon as the run ends)")
    run.add_argument("--stop-on", default="", help="end the run 2 s after the first console line matching this regex")
    run.add_argument("--stop-after-ready", type=float, default=None, help="override the fixture's stop_after_ready (s)")
    run.add_argument("--no-page-args", action="store_true", help="open the page with no ?args= (the stage's own "
                     "UECommandLine.txt runs); the run stops after 120 s")
    run.add_argument("--shots", default="", help="screenshots at these seconds after the page load, e.g. 30,60,90")
    run.add_argument("--map", default="", help="a map as the first UE token (overrides the stage's default map)")
    run.add_argument("--fail-on-missing-content", type=int, nargs="?", const=0, default=None, metavar="N",
                     help="fail the run when missing imports + missing exports (Missing Dependency) exceed N (default 0)")
    run.add_argument("--allow-missing", default="", metavar="REGEX", help="with --fail-on-missing-content: misses whose name "
                     "or package matches REGEX (or @file) are not counted")
    run.add_argument("--url", default="", help="a page served elsewhere, in place of --stage (no byte log)")
    run.add_argument("--video", action="store_true", help="record the page (Playwright, 1920x1080 webm) into <load dir>/video")
    run.add_argument("--cpus", type=int, default=0)
    run.add_argument("--headless", action="store_true", help="headless Chrome (no frame or pacing numbers)")
    run.add_argument("--headed", action="store_true", help="the default (off-screen); accepted for the plan's spelling")
    run.add_argument("--on-screen", action="store_true", help="show the headed window (default off-screen)")
    run.add_argument("--chrome-arg", action="append", default=[], help="an extra Chrome switch for run_page.py (repeatable)")
    run.add_argument("--trace", action="store_true")
    run.add_argument("--trace-categories", help="Chrome trace categories for --trace (default: run_page's full set; 'lean')")
    run.add_argument("--mem-every", type=float, default=0, help="sample the page's memory every this many seconds")
    run.add_argument("--pull", nargs=2, action="append", default=[], metavar=("OPFS", "DEST"),
                     help="copy an OPFS file (or its /<Project>/Saved/... path) byte for byte to DEST; repeatable")
    run.add_argument("--args", default="", help="UE arguments after the fixture's")
    run.add_argument("--query", default="", help="page query, for example sw=0")
    run.add_argument("--timeout", type=float, default=0)
    run.add_argument("--port", type=int, default=0, help="default: a free port")
    run.add_argument("--immutable", action="store_true")
    stamp = sub.add_parser("stamp")
    stamp.add_argument("--stage", required=True)
    stamp.add_argument("--tree", required=True, help="the tree the stage was built from")
    stamp.add_argument("--config", required=True, choices=["Shipping", "Development", "Test", "DebugGame"])
    stamp.add_argument("--note", default="")
    verify = sub.add_parser("verify")
    verify.add_argument("--stage", required=True)
    upgrade = sub.add_parser("upgrade")
    upgrade.add_argument("runs", nargs="+")
    upgrade.add_argument("--fixture", default=None)
    table = sub.add_parser("fixtures")
    table.add_argument("--fixtures", default=None)
    args = parser.parse_args(argv)
    return {"run": cmd_run, "stamp": cmd_stamp, "verify": cmd_verify, "upgrade": cmd_upgrade, "fixtures": cmd_fixtures}[args.command](args)


if __name__ == "__main__":
    sys.exit(main())
