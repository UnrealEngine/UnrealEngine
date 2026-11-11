"""Self-test of the web harness on a fake stage (no engine, no wasm, no GPU): serve.py, run_page.py, webrun.py, load_report.py,
result_v1.py and markers.py end to end in headless Chrome with --disable-gpu.

  python selftest.py [--out <dir>] [--headed]      (exit 0 when every case passes)

Cases: a boot run with the engine markers; a cold+warm pair on one origin; the older spellings (?legacy=1: UE_BOOT, HARNESS
READY, HARNESS EXIT, LOADTIME); a run the harness stops by stop_after_ready from a project fixtures file; a hard reload
 that must reach READY again; and three failures that must fail
with the right reason and exit code (WebGPU error, UE_RUN DONE 1, an abort). Before the browser cases, encoding_selftest.py
checks serve.py's Brotli negotiation over HTTP (--only encoding runs it alone). Needs Python 3.10+, Playwright and Chrome.
"""

from __future__ import annotations

import argparse
import json
import shutil
import socket
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
WEB = HERE.parent
STAGE = HERE / "stage"

CASES = [
    # name, webrun arguments, expected (pass, exit_code), checks on result.json
    ("boot", ["--fixture", "boot", "--net", "none"], (True, 0), ["ready", "frames", "config", "bytes"]),
    ("pair", ["--fixture", "boot", "--profile", "pair", "--net", "none", "--cold-settle-max", "3"], (True, 0), ["ready"]),
    ("legacy", ["--fixture", "boot", "--net", "none", "--query", "legacy=1"], (True, 0), ["ready", "legacy"]),
    ("stopped", ["--fixture", "stoptest", "--fixtures", str(HERE / "fixtures-selftest.json"), "--net", "none"], (True, 0),
     ["ready", "stopped"]),
    ("reload", ["--fixture", "reload", "--net", "none"], (True, 0), ["ready", "reload", "stopped"]),
    ("fail-webgpu", ["--fixture", "boot", "--net", "none", "--args=-SelfTestFail=webgpu"], (False, 1), ["reason:WebGPU"]),
    ("fail-done1", ["--fixture", "boot", "--net", "none", "--args=-SelfTestFail=done1"], (False, 1), ["reason:UE_RUN DONE 1"]),
    ("timeout", ["--fixture", "timeouttest", "--fixtures", str(HERE / "fixtures-selftest.json"), "--net", "none"],
     (False, 124), ["reason:timed out"]),
    ("fail-abort", ["--fixture", "boot", "--net", "none", "--args=-SelfTestFail=abort", "--timeout", "20"], (False, 3),
     ["reason:abort"]),
    # the web RHI's tier line: always recorded; with --expect-tier another tier (or none) fails the load
    ("tier-ok", ["--fixture", "boot", "--net", "none", "--args=-SelfTestTier=deferred", "--expect-tier", "deferred"], (True, 0),
     ["tier:deferred"]),
    ("tier-bad", ["--fixture", "boot", "--net", "none", "--args=-SelfTestTier=forward", "--expect-tier", "deferred"], (False, 1),
     ["tier:forward", "reason:the run expects deferred"]),
    ("tier-free", ["--fixture", "boot", "--net", "none", "--args=-SelfTestTier=forward"], (True, 0), ["tier:forward"]),
]


def check(name: str, result: dict, want: tuple[bool, int], checks: list[str]) -> list[str]:
    bad = []
    if result.get("pass") is not want[0]:
        bad.append(f"pass {result.get('pass')} (want {want[0]}; reasons {result.get('reasons')})")
    if result.get("exit_code") != want[1]:
        bad.append(f"exit_code {result.get('exit_code')} (want {want[1]})")
    marks = result.get("markers_s") or {}
    for item in checks:
        if item == "ready" and not isinstance(marks.get("ready"), (int, float)):
            bad.append("no ready time")
        elif item == "frames" and not (result.get("frames_v1") or {}).get("count"):
            bad.append(f"no frames from the OPFS frame log (frames_v1 {result.get('frames_v1')})")
        elif item == "config" and not (result.get("config") or {}).get("map"):
            bad.append("no UE_RUN CONFIG map")
        elif item == "bytes" and not (result.get("bytes") or {}).get("total"):
            bad.append("no bytes from load_report")
        elif item == "legacy" and not any("legacy marker" in w for w in result.get("warnings") or []):
            bad.append("no legacy-spelling warning")
        elif item == "stopped" and not result.get("stopped"):
            bad.append("not stopped by stop_after_ready")
        elif item.startswith("tier:") and (result.get("tier") or {}).get("ran") != item[5:]:
            bad.append(f"tier {result.get('tier')} (want {item[5:]} ran)")
        elif item == "reload" and not ((marks.get("after_reload") or {}).get("ready_s") is not None):
            bad.append(f"no READY after the reload ({marks.get('after_reload')})")
        elif item.startswith("reason:") and not any(item[7:] in r for r in result.get("reasons") or []):
            bad.append(f"no reason containing {item[7:]!r} ({result.get('reasons')})")
    return bad


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--out", default="")
    parser.add_argument("--headed", action="store_true", help="headed off-screen Chrome (still --disable-gpu)")
    parser.add_argument("--only", default="", help="comma-separated case names")
    args = parser.parse_args(argv)
    # serve.py's custom network profile: both separators (UAT -WasmNet passes <mbit>:<ms>), named profiles, none
    sys.path.insert(0, str(WEB))
    import serve
    for text, want in (("20/40", (2.5e6, 0.04)), ("20:40", (2.5e6, 0.04)), ("20mbit:40", (2.5e6, 0.04)),
                       ("50mbit", (6.25e6, 0.04)), ("none", None)):
        got = serve.parse_net(text)
        if got != want:
            print(f"net-parse    FAIL --net {text}: {got} (want {want})")
            return 1
    print("net-parse    PASS")
    out = Path(args.out) if args.out else Path(tempfile.mkdtemp(prefix="ue59-web-selftest-"))
    out.mkdir(parents=True, exist_ok=True)
    summary, failed = [], 0
    if not args.only or "encoding" in args.only.split(","):
        # serve.py's Brotli negotiation (Accept-Encoding tokens and q-values), over HTTP without a browser
        try:
            done = subprocess.run([sys.executable, str(HERE / "encoding_selftest.py")], capture_output=True, text=True,
                                  timeout=120)
            ok = done.returncode == 0
            fails = "; ".join(l for l in done.stdout.splitlines() if l.startswith("FAIL "))
            detail = f"exit {done.returncode}: {fails or done.stderr.strip()[-300:]}"
        except subprocess.TimeoutExpired:
            ok, detail = False, "no answer within 120 s"
        failed += not ok
        summary.append(f"{'encoding':12} {'PASS' if ok else 'FAIL ' + detail}")
        print(summary[-1], flush=True)
    for name, extra, want, checks in CASES:
        if args.only and name not in args.only.split(","):
            continue
        run = out / name
        shutil.rmtree(run, ignore_errors=True)
        command = [sys.executable, str(WEB / "webrun.py"), "run", "--stage", str(STAGE), "--out", str(run),
                   "--chrome-arg=--disable-gpu", *extra] + ([] if args.headed else ["--headless"])
        done = subprocess.run(command, capture_output=True, text=True, timeout=600)
        results = [run / "warm" / "result.json", run / "cold" / "result.json"] if "pair" in extra else [run / "result.json"]
        bad = []
        for path in results:
            if not path.is_file():
                bad.append(f"no {path.relative_to(out)} (webrun exit {done.returncode}: {done.stderr.strip()[-300:]})")
                continue
            bad += [f"{path.parent.name}: {b}" for b in check(name, json.loads(path.read_text(encoding="utf-8")), want, checks)]
        if done.returncode != want[1]:
            bad.append(f"webrun exit {done.returncode} (want {want[1]})")
        failed += bool(bad)
        line = f"{name:12} {'PASS' if not bad else 'FAIL ' + '; '.join(bad)}"
        brief = [l for l in done.stdout.splitlines() if l.startswith("webrun ")]
        summary.append(line + (f"\n             {brief[-1][:220]}" if brief else ""))
        print(summary[-1], flush=True)
    if not args.only or "serve-down" in args.only.split(","):
        # A server that cannot come up is a setup error (2), not a failing game (1)
        with socket.socket() as busy:
            busy.bind(("127.0.0.1", 0))
            busy.listen(1)
            port = busy.getsockname()[1]
            done = subprocess.run([sys.executable, str(WEB / "webrun.py"), "run", "--stage", str(STAGE), "--out",
                                   str(out / "serve-down"), "--fixture", "boot", "--net", "none", "--headless",
                                   "--port", str(port)], capture_output=True, text=True, timeout=300)
        ok = done.returncode == 2 and "did not come up" in done.stderr
        failed += not ok
        summary.append(f"{'serve-down':12} {'PASS' if ok else f'FAIL exit {done.returncode}: {done.stderr.strip()[-200:]}'}")
        print(summary[-1], flush=True)
    (out / "selftest.txt").write_text("\n".join(summary) + "\n", encoding="utf-8")
    print(f"web harness selftest: {'PASS' if not failed else f'{failed} FAILED'} ({out})")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
