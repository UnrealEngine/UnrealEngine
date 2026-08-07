#!/usr/bin/env python3
"""Snapshot a tree of assets to JSON using UnrealAssetStringify --daemon.

Feeds a pool of daemon processes (see RunDaemon in UnrealAssetStringify.cpp)
from a streaming directory scan, keeping a few requests pipelined per daemon.
The daemons save their own output (--save) to the exe's default Saved tree;
--dry-run streams and discards payloads instead. Responses are in-order, so
when a daemon dies the oldest in-flight request is blamed and retried in a
fresh daemon; the rest are requeued. Ctrl+C cancels cleanly; press it twice
to hard-exit.
"""

import argparse
import gc
import itertools
import json
import os
import queue
import signal
import subprocess
import sys
import threading
import time
from collections import deque
from dataclasses import dataclass
from datetime import datetime
from pathlib import Path

# ---------------------------------------------------------------------------
# Defaults derived from this script's location in the branch
# ---------------------------------------------------------------------------
SCRIPT_DIR = Path(__file__).resolve().parent
# .../Engine/Source/Programs/UnrealAssetStringify/Scripts -> branch root
BRANCH_ROOT = SCRIPT_DIR.parents[4]
DEFAULT_EXE = BRANCH_ROOT / "Engine/Binaries/Win64/UnrealAssetStringify.exe"
# The exe's own ProjectSavedDir -- the same tree its default `--save` writes to.
EXE_SAVED_DIR = BRANCH_ROOT / "Engine/Programs/UnrealAssetStringify/Saved"
DEFAULT_LOG_DIR = BRANCH_ROOT / "Engine/Programs/UnrealAssetStringify/SnapshotLogs"

ASSET_EXTS = (".uasset", ".umap")
PIPELINE_DEPTH = 4   # requests kept in flight per daemon
GATHER_THREADS = 8   # parallel directory-scan threads
CRASH_RETRIES = 2    # daemon deaths tolerated per asset before recording CRASH

# Daemon pool size: small machines are saturated by the daemons themselves; on
# high-core-count hardware the driver caps out first, so extra daemons only add
# boot cost and scheduler thrash -- run one per two cores instead.
_CPUS = os.cpu_count() or 8
DEFAULT_WORKERS = _CPUS // 2 if _CPUS > 16 else max(1, _CPUS * 9 // 10)

# EReturnCodes in UnrealAssetStringify.cpp, for labeling failures.
RESULT_TAGS = {
    0: "Success", 1: "BadCommandlineArgs", 2: "MissingFile", 3: "BadAsset",
    4: "BadPackageName", 5: "FileAlreadyExists", 6: "CouldNotCreateResultFile",
    7: "CouldNotWriteResultFile", 8: "Cooked",
}
COOKED_CODE = 8

GREEN, RED, YELLOW, RESETCOLOR = "\033[92m", "\033[91m", "\033[93m", "\033[0m"

CREATE_NO_WINDOW = subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0


# slots: millions of these sit in the work queue on big trees -- no per-instance
# __dict__ halves the memory and keeps them out of the cyclic GC's tracked set.
@dataclass(slots=True)
class WorkItem:
    path: str
    crashes: int = 0     # times a daemon died while this was the oldest in-flight
    req_id: str = ""     # sequence id echoed back by the daemon


class Snapshot:
    """Shared state: work queue, counters, live daemon registry, logs."""

    def __init__(self, args):
        self.args = args
        self.exe = Path(args.exe)
        self.stop = threading.Event()          # user cancellation
        self.gather_done = threading.Event()
        self.work_q = queue.SimpleQueue()
        self.dir_q = queue.SimpleQueue()

        self.lock = threading.Lock()
        self.found = 0          # assets discovered by gather
        self.remaining = 0      # enqueued but not yet finalized
        self.done = 0           # finalized (any terminal state)
        self.ok = 0
        self.cooked = 0         # skipped: cooked packages have no tagged data
        self.errors = 0
        self.crashed = 0        # gave up after CRASH_RETRIES daemon deaths
        self.bytes_out = 0
        self.spawns = 0
        self.pending_dirs = 0   # directories queued or being scanned

        self.seq = itertools.count()
        self.proc_lock = threading.Lock()
        self.live_procs = {}    # slot -> Popen

        run_stamp = datetime.now().strftime("%Y%m%d_%H%M%S")
        self.log_dir = Path(args.log_dir) / f"run_{run_stamp}"
        self.log_dir.mkdir(parents=True, exist_ok=True)
        self.fail_log_path = self.log_dir / "failed_assets.log"
        self._fail_log_lock = threading.Lock()
        self._fail_log = self.fail_log_path.open("w", encoding="utf-8")

    # ---- bookkeeping ------------------------------------------------------

    def work_done(self) -> bool:
        return self.gather_done.is_set() and self.remaining == 0

    def enqueue_batch(self, items):
        # One counter update per directory, not per asset: the gather hot loop
        # was dominated by lock round-trips on multi-million-asset trees.
        with self.lock:
            self.found += len(items)
            self.remaining += len(items)
        for item in items:
            self.work_q.put(item)

    def requeue(self, item: WorkItem):
        self.work_q.put(item)  # remaining is unchanged: still not finalized

    def try_get(self, block: bool):
        try:
            if block:
                return self.work_q.get(timeout=0.2)
            return self.work_q.get_nowait()
        except queue.Empty:
            return None

    def finalize(self, kind: str, nbytes: int = 0):
        with self.lock:
            self.remaining -= 1
            self.done += 1
            if kind == "ok":
                self.ok += 1
                self.bytes_out += nbytes
            elif kind == "cooked":
                self.cooked += 1
            elif kind == "crash":
                self.crashed += 1
            else:
                self.errors += 1

    def log_failure(self, tag: str, path: str):
        with self._fail_log_lock:
            self._fail_log.write(f"{tag}  {path}\n")
            self._fail_log.flush()

    def kill_all_daemons(self):
        with self.proc_lock:
            procs = list(self.live_procs.values())
        for p in procs:
            try:
                p.kill()
            except OSError:
                pass


# ---------------------------------------------------------------------------
# Gather phase: threaded scandir walk streaming into the work queue
# ---------------------------------------------------------------------------
def gather_thread_main(ctx: Snapshot):
    excludes = set(ctx.args.exclude_dirs)
    while True:
        try:
            d = ctx.dir_q.get(timeout=0.2)
        except queue.Empty:
            if ctx.stop.is_set() or ctx.gather_done.is_set():
                return
            continue
        hits = []
        subdirs = []
        try:
            with os.scandir(d) as it:
                for entry in it:
                    if ctx.stop.is_set():
                        break
                    try:
                        if entry.is_dir(follow_symlinks=False):
                            if entry.name not in excludes:
                                subdirs.append(entry.path)
                        elif entry.name.lower().endswith(ASSET_EXTS):
                            hits.append(WorkItem(path=entry.path))
                    except OSError:
                        pass  # transient stat failure; skip the entry
        except OSError:
            pass  # unreadable directory; skip it
        if subdirs and not ctx.stop.is_set():
            with ctx.lock:
                ctx.pending_dirs += len(subdirs)
            for s in subdirs:
                ctx.dir_q.put(s)
        if hits:
            ctx.enqueue_batch(hits)
        with ctx.lock:
            ctx.pending_dirs -= 1
            drained = ctx.pending_dirs == 0
        if drained or ctx.stop.is_set():
            ctx.gather_done.set()
            return


# ---------------------------------------------------------------------------
# Daemon plumbing
# ---------------------------------------------------------------------------
def spawn_daemon(ctx: Snapshot, slot: int):
    with ctx.lock:
        ctx.spawns += 1
        gen = ctx.spawns
    err_path = ctx.log_dir / f"worker{slot:02d}_gen{gen:03d}.stderr.log"
    err_file = err_path.open("wb")
    cmd = [str(ctx.exe), "--daemon"]
    if not ctx.args.dry_run:
        # The daemon saves its own output, exactly like `UnrealAssetStringify
        # --save` would; only headers come back over the pipe.
        cmd += ["--save", "--force"]
    proc = subprocess.Popen(
        cmd,
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=err_file,
        creationflags=CREATE_NO_WINDOW,
    )
    proc._uas_err_file = err_file  # closed in shutdown_daemon
    with ctx.proc_lock:
        ctx.live_procs[slot] = proc
    return proc


def shutdown_daemon(ctx: Snapshot, slot: int, proc, graceful: bool):
    try:
        if graceful and proc.poll() is None:
            proc.stdin.close()  # EOF on stdin = clean daemon shutdown
            try:
                proc.wait(timeout=15)
            except subprocess.TimeoutExpired:
                proc.kill()
        else:
            proc.kill()
            proc.wait(timeout=15)
    except (OSError, subprocess.TimeoutExpired):
        pass
    finally:
        try:
            proc._uas_err_file.close()
        except OSError:
            pass
        with ctx.proc_lock:
            if ctx.live_procs.get(slot) is proc:
                del ctx.live_procs[slot]


def send_request(proc, item: WorkItem, ctx: Snapshot):
    item.req_id = str(next(ctx.seq))
    line = json.dumps({"InputAsset": item.path, "Id": item.req_id},
                      ensure_ascii=False) + "\n"
    proc.stdin.write(line.encode("utf-8"))
    proc.stdin.flush()


def read_exact(stream, n: int):
    buf = bytearray()
    while len(buf) < n:
        chunk = stream.read(n - len(buf))
        if not chunk:
            return None  # EOF mid-payload: the daemon died
        buf += chunk
    return bytes(buf)


# ---------------------------------------------------------------------------
# Worker: owns one daemon slot; respawns it on crash
# ---------------------------------------------------------------------------
def read_and_finalize(ctx: Snapshot, proc, inflight: deque) -> bool:
    """Read one response and finalize its item. False = daemon died / protocol
    desync (caller runs crash handling with whatever is left in `inflight`)."""
    header_line = proc.stdout.readline()
    if not header_line:
        return False
    try:
        hdr = json.loads(header_line)
    except ValueError:
        return False  # stdout is corrupt; safest to treat as a dead daemon

    item = inflight.popleft()
    if hdr.get("Id") not in (None, item.req_id):
        inflight.appendleft(item)  # desync: put it back so it gets blamed/requeued
        return False

    if hdr.get("Status") == "Ok":
        nbytes = int(hdr.get("Bytes", 0))
        if "Saved" in hdr:
            # The daemon wrote the output file itself; header only, no payload.
            ctx.finalize("ok", nbytes)
        else:
            # Streaming (--dry-run): read the payload off the pipe and discard it.
            if read_exact(proc.stdout, nbytes) is None:
                inflight.appendleft(item)
                return False
            proc.stdout.read(1)  # the newline separator after the payload
            ctx.finalize("ok", nbytes)
    else:
        code = int(hdr.get("Code", -1))
        tag = hdr.get("Error", RESULT_TAGS.get(code, "Unknown"))
        if code == COOKED_CODE:
            ctx.log_failure("SKIP_COOKED", item.path)
            ctx.finalize("cooked")
        else:
            ctx.log_failure(f"ERROR {tag}({code})", item.path)
            ctx.finalize("error")
    return True


def handle_daemon_death(ctx: Snapshot, inflight: deque):
    """Blame the oldest in-flight request (responses are in-order, so it is the
    one the daemon was processing); requeue the rest unblamed."""
    if inflight:
        suspect = inflight.popleft()
        suspect.crashes += 1
        if suspect.crashes >= CRASH_RETRIES:
            ctx.log_failure(f"CRASH x{suspect.crashes}", suspect.path)
            ctx.finalize("crash")
        else:
            ctx.requeue(suspect)
        while inflight:
            ctx.requeue(inflight.popleft())


def worker_thread_main(ctx: Snapshot, slot: int):
    while not ctx.stop.is_set() and not ctx.work_done():
        proc = spawn_daemon(ctx, slot)
        inflight = deque()
        died = False
        while not ctx.stop.is_set():
            # Top up the pipeline. Block (briefly) only when nothing is in
            # flight; otherwise a temporarily-empty queue must not stall reads.
            while len(inflight) < PIPELINE_DEPTH:
                item = ctx.try_get(block=not inflight)
                if item is None:
                    break
                try:
                    send_request(proc, item, ctx)
                except OSError:
                    ctx.requeue(item)
                    died = True
                    break
                inflight.append(item)
            if died:
                break
            if not inflight:
                if ctx.work_done():
                    break
                continue  # queue was empty; poll again
            if not read_and_finalize(ctx, proc, inflight):
                died = True
                break

        if died and not ctx.stop.is_set():
            handle_daemon_death(ctx, inflight)
        shutdown_daemon(ctx, slot, proc, graceful=not died and not ctx.stop.is_set())
        # Loop: respawn after a crash; exit when done/cancelled.


# ---------------------------------------------------------------------------
# Progress reporting
# ---------------------------------------------------------------------------
def fmt_eta(seconds: float) -> str:
    if seconds < 0 or seconds != seconds or seconds > 359999:
        return "--:--"
    m, s = divmod(int(seconds), 60)
    h, m = divmod(m, 60)
    return f"{h}:{m:02d}:{s:02d}" if h else f"{m:02d}:{s:02d}"


def reporter_thread_main(ctx: Snapshot, stop_reporter: threading.Event, t0: float):
    window = deque()  # (time, done) samples for the instantaneous rate
    is_tty = sys.stderr.isatty()
    last_full_line = 0.0
    while not stop_reporter.wait(0.5):
        now = time.time()
        with ctx.lock:
            found, done, ok = ctx.found, ctx.done, ctx.ok
            cooked, errors, crashed = ctx.cooked, ctx.errors, ctx.crashed
            bytes_out = ctx.bytes_out
        with ctx.proc_lock:
            up = sum(1 for p in ctx.live_procs.values() if p.poll() is None)

        window.append((now, done, bytes_out))
        while len(window) > 2 and now - window[0][0] > 10.0:
            window.popleft()
        dt = now - window[0][0]
        inst = (done - window[0][1]) / dt if dt > 0.5 else 0.0
        mbps = (bytes_out - window[0][2]) / dt / 1e6 if dt > 0.5 else 0.0
        avg = done / (now - t0) if now > t0 else 0.0

        gathered = "done" if ctx.gather_done.is_set() else "scanning"
        eta = fmt_eta((found - done) / avg) if ctx.gather_done.is_set() and avg > 0 else "--:--"
        pct = f" {100.0 * done / found:5.1f}%" if found else ""
        line = (f"[gather {gathered} {found:,}] done {done:,}{pct} | "
                f"ok {ok:,} cooked {cooked} err {errors} crash {crashed} | "
                f"{inst:,.1f}/s now {avg:,.1f}/s avg {mbps:,.1f} MB/s | "
                f"ETA {eta} | workers {up}/{ctx.args.workers}")

        if is_tty:
            sys.stderr.write("\r\x1b[K" + line)
            sys.stderr.flush()
        elif now - last_full_line >= 5.0:
            print(line, file=sys.stderr, flush=True)
            last_full_line = now

        if ctx.args.status_json:
            status = {
                "found": found, "done": done, "ok": ok, "cooked": cooked,
                "errors": errors, "crashed": crashed, "bytes_out": bytes_out,
                "rate_now": round(inst, 2), "rate_avg": round(avg, 2),
                "workers_up": up, "gather_done": ctx.gather_done.is_set(),
                "cancelled": ctx.stop.is_set(), "elapsed": round(now - t0, 2),
            }
            try:
                tmp = ctx.args.status_json + ".tmp"
                with open(tmp, "w", encoding="utf-8") as f:
                    json.dump(status, f)
                os.replace(tmp, ctx.args.status_json)
            except OSError:
                pass
    if is_tty:
        sys.stderr.write("\n")
        sys.stderr.flush()


# ---------------------------------------------------------------------------
# Main
# ---------------------------------------------------------------------------
def parse_args():
    class Formatter(argparse.ArgumentDefaultsHelpFormatter,
                    argparse.RawDescriptionHelpFormatter):
        pass
    p = argparse.ArgumentParser(
        description=__doc__.strip().splitlines()[0],
        formatter_class=Formatter,
        epilog="examples:\n"
               "  UnrealAssetStringifySnapshot.py Engine/Content\n"
               "  UnrealAssetStringifySnapshot.py D:/branch/MyProject/Content\n"
               "  UnrealAssetStringifySnapshot.py MyProject/Content MyProject/Plugins Engine/Content")
    p.add_argument("roots", nargs="+", metavar="root",
                   help="content root(s) to scan for assets; absolute paths or "
                        "paths relative to the current directory")
    p.add_argument("--exe", default=str(DEFAULT_EXE),
                   help="UnrealAssetStringify executable")
    p.add_argument("--workers", type=int, default=DEFAULT_WORKERS,
                   help="daemon process count; defaults to half the logical CPUs "
                        "on high-core-count machines, all-but-10%% on small ones")
    p.add_argument("--exclude-dirs", nargs="+", default=["__pycache__"],
                   help="directory names skipped during the scan")
    p.add_argument("--dry-run", action="store_true",
                   help="stringify but discard payloads (throughput measurement)")
    p.add_argument("--log-dir", default=str(DEFAULT_LOG_DIR),
                   help="per-run directory for daemon stderr logs and the failure log")
    p.add_argument("--status-json", default="",
                   help="optional path to write machine-readable progress JSON")
    return p.parse_args()


def main():
    # The work queue holds one long-lived, acyclic WorkItem per asset -- millions
    # on big trees. Cyclic GC contributes nothing here but GIL-holding full-heap
    # pauses that stall every thread; reference counting frees everything we make.
    gc.disable()

    args = parse_args()
    ctx = Snapshot(args)

    if not ctx.exe.is_file():
        print(f"{RED}error:{RESETCOLOR} exe not found: {ctx.exe}", file=sys.stderr)
        return 2

    # First Ctrl+C: cancel cleanly. Second: hard exit.
    sigint_count = {"n": 0}
    def on_sigint(_sig, _frm):
        sigint_count["n"] += 1
        if sigint_count["n"] == 1:
            sys.stderr.write("\n[CTRL-C] cancelling: stopping feed, killing daemons...\n")
            ctx.stop.set()
            ctx.kill_all_daemons()
        else:
            os._exit(130)
    signal.signal(signal.SIGINT, on_sigint)
    if hasattr(signal, "SIGBREAK"):
        signal.signal(signal.SIGBREAK, on_sigint)  # Ctrl+Break / CTRL_BREAK_EVENT

    # Resolve to absolute so scandir yields absolute asset paths -- the exe
    # does not resolve request paths against its own working directory.
    roots = [Path(r).resolve() for r in args.roots]
    for r in roots:
        if not r.is_dir():
            print(f"{RED}error:{RESETCOLOR} root not found: {r}", file=sys.stderr)
            return 2

    print(f"Snapshotting {', '.join(str(r) for r in roots)}\n"
          f"  exe      {ctx.exe}\n"
          f"  out      {'(dry run: discarded)' if args.dry_run else EXE_SAVED_DIR}\n"
          f"  logs     {ctx.log_dir}\n"
          f"  workers  {args.workers} daemons x {PIPELINE_DEPTH} in flight")

    t0 = time.time()

    # Seed the directory queue, then start everything.
    with ctx.lock:
        ctx.pending_dirs = len(roots)
    for r in roots:
        ctx.dir_q.put(str(r))
    gather_threads = [threading.Thread(target=gather_thread_main, args=(ctx,),
                                       name=f"gather{i}", daemon=True)
                      for i in range(GATHER_THREADS)]
    worker_threads = [threading.Thread(target=worker_thread_main, args=(ctx, slot),
                                       name=f"worker{slot}", daemon=True)
                      for slot in range(args.workers)]
    stop_reporter = threading.Event()
    reporter = threading.Thread(target=reporter_thread_main,
                                args=(ctx, stop_reporter, t0), daemon=True)
    for t in gather_threads + worker_threads:
        t.start()
    reporter.start()

    # Join with a timeout loop so SIGINT is delivered to the main thread.
    for t in worker_threads:
        while t.is_alive():
            t.join(timeout=0.5)
    stop_reporter.set()
    reporter.join(timeout=5)
    ctx._fail_log.close()

    elapsed = time.time() - t0
    unprocessed = ctx.found - ctx.done
    avg = ctx.done / elapsed if elapsed > 0 else 0.0
    print("\n================ summary ================")
    print(f"assets found   {ctx.found:,}"
          + ("  (gather incomplete)" if not ctx.gather_done.is_set() else ""))
    print(f"{GREEN}ok             {ctx.ok:,}{RESETCOLOR}")
    if ctx.cooked:
        print(f"cooked skipped {ctx.cooked:,}")
    if ctx.errors:
        print(f"{YELLOW}asset errors   {ctx.errors:,}{RESETCOLOR}  (see {ctx.fail_log_path})")
    if ctx.crashed:
        print(f"{RED}crashed        {ctx.crashed:,}{RESETCOLOR}  (see {ctx.fail_log_path})")
    if unprocessed:
        print(f"{YELLOW}unprocessed    {unprocessed:,}{RESETCOLOR}"
              + ("  (cancelled)" if ctx.stop.is_set() else ""))
    print(f"elapsed        {elapsed:.1f}s  ({avg:,.1f} assets/s, "
          f"{ctx.bytes_out / 1e9:.2f} GB written, {ctx.spawns} daemon spawns)")
    print(f"outputs        {'(dry run: discarded)' if args.dry_run else EXE_SAVED_DIR}")

    if ctx.stop.is_set():
        return 130
    return 0 if (ctx.errors == 0 and ctx.crashed == 0) else 1


if __name__ == "__main__":
    sys.exit(main())
