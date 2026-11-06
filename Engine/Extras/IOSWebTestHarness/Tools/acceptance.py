#!/usr/bin/env python3
"""Runs the acceptance checklist of NativeApp.md against a running IOSWebTestHarness app.

Device:     acceptance.py --usb --kill memory --idevicefs <path to idevicefs>
Simulator:  the app's port is reachable directly;   acceptance.py --kill simulator

--kill memory     item 9 allocates until iOS kills the page (real devices; slow on the simulator)
--kill simulator  item 9 kills the simulator WebContent process that appears for a new web view (Mac + simulator)
--kill skip       skip item 9
"""
import argparse
import base64
import hashlib
import json
import os
import struct
import subprocess
import sys
import tempfile
import time
import uuid

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from harness import Harness, HarnessError  # noqa: E402

BUNDLE = "com.epicgames.IOSWebTestHarness"
# Everything a run creates lives under names unique to the run, and only those are removed afterwards.
RUN = "acceptance-" + uuid.uuid4().hex[:8]
FIXTURES = f"www/{RUN}"
BASE = f"http://localhost:8080/{RUN}/"

PAGES = {
    "console.html": """<!doctype html><meta name=viewport content="width=device-width,initial-scale=1"><title>console</title>
<body>console test<script>
console.error('hi');
harness.post({a: 1});
</script>""",
    "coi.html": """<!doctype html><meta name=viewport content="width=device-width,initial-scale=1"><title>coi</title>
<body>cross-origin isolation test""",
    "download.html": """<!doctype html><meta name=viewport content="width=device-width,initial-scale=1"><title>download</title>
<body style="margin:0"><a id=dl download="RUN_NAME.txt"
 style="position:absolute;left:20px;top:20px;width:200px;height:80px;background:#08f;color:#fff;display:block">download</a>
<script>
const blob = new Blob(['hello download\\n'.repeat(1000)], {type: 'text/plain'});
document.getElementById('dl').href = URL.createObjectURL(blob);
</script>""",
    "sw.html": """<!doctype html><meta name=viewport content="width=device-width,initial-scale=1"><title>sw</title><body>sw test""",
    "sw.js": """self.addEventListener('install', e => self.skipWaiting());
self.addEventListener('activate', e => e.waitUntil(self.clients.claim()));
self.addEventListener('fetch', () => {});""",
    "blank.html": """<!doctype html><meta name=viewport content="width=device-width,initial-scale=1"><title>blank</title>
<body style="background:linear-gradient(#f80,#08f);height:100vh;margin:0">blank""",
}

OPFS_WRITE = r"""
const n = 3 * 1024 * 1024 + 123;
const buf = new Uint8Array(n);
for (let i = 0; i < n; i++) buf[i] = (i * 31 + 7) & 255;
const root = await navigator.storage.getDirectory();
const dir = await root.getDirectoryHandle(dirName, { create: true });
const fh = await dir.getFileHandle('opfs.bin', { create: true });
let how;
if (fh.createWritable) {
  const w = await fh.createWritable();
  await w.write(buf);
  await w.close();
  how = 'createWritable';
} else {
  const src = `onmessage = async (e) => {
    const root = await navigator.storage.getDirectory();
    const dir = await root.getDirectoryHandle(e.data.dirName, { create: true });
    const fh = await dir.getFileHandle('opfs.bin', { create: true });
    const h = await fh.createSyncAccessHandle();
    h.truncate(0); h.write(e.data.buf, { at: 0 }); h.flush(); h.close();
    postMessage('done');
  };`;
  const w = new Worker(URL.createObjectURL(new Blob([src], { type: 'text/javascript' })));
  await new Promise((res, rej) => { w.onmessage = res; w.onerror = rej; w.postMessage({ dirName, buf }); });
  how = 'syncAccessHandle';
}
const d = await crypto.subtle.digest('SHA-256', buf);
return { how, size: n, sha256: Array.from(new Uint8Array(d)).map(b => b.toString(16).padStart(2, '0')).join('') };
"""


class Runner:
    def __init__(self, h, args):
        self.h = h
        self.args = args
        self.results = []

    def check(self, num, name, fn):
        t0 = time.time()
        try:
            detail = fn()
            self.results.append((num, name, "PASS", detail))
            print(f"[PASS] {num:>2}. {name}  ({time.time() - t0:.1f}s) {detail or ''}", flush=True)
        except Exception as e:  # noqa: BLE001
            self.results.append((num, name, "FAIL", str(e)))
            print(f"[FAIL] {num:>2}. {name}  ({time.time() - t0:.1f}s) {type(e).__name__}: {e}", flush=True)

    def skip(self, num, name, why):
        self.results.append((num, name, "SKIP", why))
        print(f"[SKIP] {num:>2}. {name}: {why}", flush=True)


def expect(cond, msg):
    if not cond:
        raise AssertionError(msg)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--usb", action="store_true", help="connect over USB through usbmuxd (no iproxy); --udid picks a device")
    p.add_argument("--host", default="127.0.0.1")
    p.add_argument("--port", type=int, help="default 7790, or 7791 with --token")
    p.add_argument("--token", help="token for an app listening with bind \"any\"")
    p.add_argument("--kill", choices=["memory", "simulator", "skip"], default="skip")
    p.add_argument("--idevicefs", help="path to idevicefs, to also check item 5 over house_arrest")
    p.add_argument("--udid", help="device UDID for idevicefs")
    p.add_argument("--no-internet", action="store_true", help="use the static server instead of https://example.com")
    a = p.parse_args()

    h = Harness(a.host, a.port, client="acceptance", token=a.token, usb=(a.udid or True) if a.usb else None)
    static_before = {}  # filled in by setup; empty means "unknown": leave the server as it is
    r = Runner(h, a)
    downloaded = []
    h.call("app.log", text="acceptance run start")

    try:
        # Test pages go through fs.write so the run needs nothing but the command connection.
        for name, body in PAGES.items():
            body = body.replace("RUN_NAME", RUN)
            h.call("fs.write", path=f"{FIXTURES}/{name}", base64=base64.b64encode(body.encode()).decode())
        static_before.update(h.call("static.status"))  # restored afterwards
        h.call("static.start", port=8080, root="www")

        def t1():
            hello = h.hello
            expect(hello["app"]["protocol"] == 1, "protocol is not 1")
            info = h.call("device.info")
            for k in ("model", "systemVersion", "screen", "memory", "userAgent", "thermalState"):
                expect(k in info, f"device.info lacks {k}")
            return f"{info['model']} iOS {info['systemVersion']} ({info['name']})"
        r.check(1, "hello and device.info", t1)

        def t2():
            h.call("webview.create", persistent=False)
            url = BASE + "blank.html" if a.no_internet else "https://example.com"
            res = h.call("webview.load", url=url, timeoutMs=60000)
            d = h.call("webview.describe")
            expect(d["url"].startswith(url.rstrip("/")), f"describe url {d['url']}")
            expect(d["title"], "no title")
            return f"{d['title']!r} in {res['ms']} ms"
        r.check(2, "webview.create + load + describe", t2)

        def t3():
            v = h.call("js.eval", script="return 6*7")
            expect(v["value"] == 42, f"got {v}")
            try:
                h.call("js.eval", script="throw new Error('x')")
            except HarnessError as e:
                expect(e.code == "js_exception", f"code {e.code}")
                expect("x" in e.message, f"message {e.message}")
                return f"exception: {e.message}"
            raise AssertionError("no error for throw")
        r.check(3, "js.eval value and exception", t3)

        def t4():
            h.drain_events()
            h.call("webview.load", url=BASE + "console.html")
            c = h.wait_event("console", lambda e: e["data"]["text"] == "hi", timeout=10)
            expect(c["data"]["level"] == "error", f"level {c['data']['level']}")
            m = h.wait_event("page.message", lambda e: e["data"]["payload"] == {"a": 1}, timeout=10)
            return f"console seq {c['seq']}, page.message seq {m['seq']}"
        r.check(4, "console.error and harness.post events", t4)

        def t5():
            out = []
            for method in ("snapshot", "window"):
                s = h.call("screenshot", method=method, name=f"{RUN}-{method}", scale=2)
                st = h.call("fs.stat", path=s["path"])
                expect(st["size"] == s["bytes"] and s["bytes"] > 0, f"{method}: size mismatch")
                data = base64.b64decode(h.call("fs.read", path=s["path"])["base64"])
                expect(s.get("complete", True), f"{method}: the app reports an incomplete capture")
                expect(data[:8] == b"\x89PNG\r\n\x1a\n" and data[12:16] == b"IHDR", f"{method}: not a PNG")
                w, ht = struct.unpack(">II", data[16:24])
                expect((w, ht) == (s["width"], s["height"]), f"{method}: PNG is {w}x{ht}, result says {s['width']}x{s['height']}")
                expect(data[-12:-8] == b"\x00\x00\x00\x00" and data[-8:-4] == b"IEND", f"{method}: PNG is truncated")
                if a.idevicefs:
                    with tempfile.TemporaryDirectory() as td:
                        local = os.path.join(td, "shot.png")
                        cmd = [a.idevicefs, "-b", BUNDLE] + (["-u", a.udid] if a.udid else []) + \
                            ["pull", "/Documents/" + s["path"], local]
                        subprocess.run(cmd, check=True, capture_output=True, timeout=60)
                        with open(local, "rb") as f:
                            expect(f.read() == data, f"{method}: idevicefs copy differs")
                out.append(f"{method} {s['width']}x{s['height']}")
            return ", ".join(out) + (" (idevicefs ok)" if a.idevicefs else " (fs.read; pass --idevicefs to test house_arrest)")
        r.check(5, "screenshots saved and retrievable", t5)

        def t6():
            payload = os.urandom(20 * 1024 * 1024 + 4321)
            with tempfile.TemporaryDirectory() as td:
                src = os.path.join(td, "src.bin")
                dst = os.path.join(td, "dst.bin")
                with open(src, "wb") as f:
                    f.write(payload)
                t0 = time.time()
                h.push(src, f"{RUN}/big.bin", chunk=8 << 20)
                h.pull(f"{RUN}/big.bin", dst, chunk=6 << 20)
                with open(dst, "rb") as f:
                    back = f.read()
            expect(back == payload, "round trip differs")
            st = h.call("fs.stat", path=f"{RUN}/big.bin", sha256=True)
            expect(st["sha256"] == hashlib.sha256(payload).hexdigest(), "sha256 differs")
            h.call("fs.delete", path=RUN, recursive=True)
            return f"{len(payload)} bytes in {time.time() - t0:.1f}s"
        r.check(6, "fs.write/fs.read 20 MB round trip", t6)

        def t7():
            # OPFS needs a persistent data store; it fails with UnknownError in an ephemeral one.
            h.call("webview.create", persistent=True, url=BASE + "blank.html")
            w = h.call("js.eval", script=OPFS_WRITE, args={"dirName": RUN}, timeoutMs=60000)["value"]
            lst = h.call("page.listFiles", path=f"/{RUN}", source="opfs")
            expect(any(e["name"] == "opfs.bin" for e in lst["entries"]), f"listFiles: {lst}")
            # source "opfs" explicitly: falling back to another source must not hide an OPFS failure.
            res = h.call("page.pullFile", path=f"/{RUN}/opfs.bin", source="opfs", dest=f"PageFiles/{RUN}.bin", timeoutMs=60000)
            expect(res["source"] == "opfs", f"source {res['source']}")
            expect(res["size"] == w["size"], f"size {res['size']} != {w['size']}")
            st = h.call("fs.stat", path=res["path"], sha256=True)
            expect(st["sha256"] == w["sha256"], "sha256 differs")
            small = h.call("page.readFile", path=f"/{RUN}/opfs.bin", source="opfs", maxBytes=8 << 20)
            expect(hashlib.sha256(base64.b64decode(small["base64"])).hexdigest() == w["sha256"], "readFile differs")
            h.call("fs.delete", path=res["path"])
            return f"{res['size']} bytes via {res['source']} (written with {w['how']}) -> {res['path']}"
        r.check(7, "page.pullFile from OPFS matches", t7)

        def t8():
            h.call("webview.load", url=BASE + "download.html")
            h.drain_events()
            tap = h.call("input.tap", x=100, y=60)
            # This run's download only (another may finish meanwhile), by its file name.
            e = h.wait_event("download.finished", lambda e: RUN in e["data"].get("path", ""), timeout=20)
            downloaded.append(e["data"]["path"])
            content = base64.b64decode(h.call("fs.read", path=e["data"]["path"])["base64"])
            expect(content == b"hello download\n" * 1000, f"content differs ({len(content)} bytes)")
            h.call("fs.delete", path=e["data"]["path"])
            return f"tap hit {tap['target']}, saved {e['data']['path']}"
        r.check(8, "blob download via input.tap", t8)

        def t9():
            if a.kill == "memory":
                h.call("webview.load", url=BASE + "blank.html")
                h.drain_events()
                h.call("js.eval", script="window.__a=[];setInterval(()=>window.__a.push(new Uint8Array(64<<20).fill(1)),100);return 1")
                e = h.wait_event("webview.terminated", timeout=180)
            else:
                # Kill exactly this web view's content process, as reported by the app (never another app's). The id is
                # only meaningful on this machine: the app must be a simulator reached on this Mac.
                info = h.call("device.info")
                expect(info.get("isSimulator") and not a.usb and not a.token and a.host in ("127.0.0.1", "localhost", "::1"),
                       "--kill simulator needs the app in a simulator on this Mac (connected to 127.0.0.1)")
                h.call("webview.create", persistent=False, url=BASE + "blank.html")
                pid = h.call("webview.describe").get("processId")
                expect(pid, "the app does not report the web content processId")
                cmd = subprocess.run(["ps", "-o", "command=", "-p", str(pid)], capture_output=True, text=True).stdout
                expect("CoreSimulator" in cmd and "com.apple.WebKit.WebContent" in cmd,
                       f"pid {pid} is not a simulator WebContent process here; not killing it")
                h.drain_events()
                os.kill(pid, 9)
                e = h.wait_event("webview.terminated", timeout=30)
            expect("lastConsole" in e["data"], "no lastConsole")
            h.call("ping")
            d = h.call("webview.describe")
            expect(not d["processAlive"], "processAlive still true")
            h.call("webview.reload", timeoutMs=60000)
            d = h.call("webview.describe")
            expect(d["processAlive"], "not alive after reload")
            expect(h.call("js.eval", script="return 1+1")["value"] == 2, "eval after reload")
            return f"terminated after {e['data'].get('secondsSinceLoad')}s; terminations={d['terminations']}"
        if a.kill == "skip":
            r.skip(9, "content process termination", "pass --kill memory (device) or --kill simulator")
        else:
            r.check(9, "content process termination and reload", t9)

        def t10():
            h.call("webview.load", url=BASE + "coi.html")
            v = h.call("js.eval", script="const s = new SharedArrayBuffer(16); return { coi: crossOriginIsolated, len: s.byteLength }")
            expect(v["value"]["coi"] is True, f"crossOriginIsolated {v}")
            return "crossOriginIsolated and SharedArrayBuffer ok"
        r.check(10, "static server cross-origin isolation", t10)

        def t11():
            h.call("webview.create", appBound=True, persistent=False, url=BASE + "sw.html")
            v = h.call("js.eval", timeoutMs=30000, script="""
                const reg = await navigator.serviceWorker.register('sw.js');
                const ready = await navigator.serviceWorker.ready;
                return { scope: reg.scope, active: !!ready.active };""")
            expect(v["value"]["active"], f"not active: {v}")
            return f"scope {v['value']['scope']}"
        r.check(11, "service worker with appBound on localhost", t11)

        def t12():
            marker = h.call("app.log", text=f"{RUN} end")["seq"]
            # Snapshot first, then give the app's writer (flushes at least once a second) time to write all of it.
            received = h.events_snapshot()
            time.sleep(1.6)
            path = h.hello["sessionLog"]
            expect(path, "the app reports no session log")
            with tempfile.TemporaryDirectory() as td:
                local = os.path.join(td, "s.jsonl")
                h.pull(path, local, consistent=False)  # the log keeps growing; a prefix is fine
                with open(local, "rb") as f:
                    seqs = {json.loads(l)["seq"] for l in f if l.strip()}
            got = {e["seq"] for e in received}
            expect(marker in seqs, f"this run's marker (seq {marker}) is not in {path}")
            missing = got - seqs
            expect(not missing, f"{len(missing)} events missing from {path}, e.g. {sorted(missing)[:5]}")
            return f"{len(got)} received events all in {path} ({len(seqs)} lines)"
        r.check(12, "session JSONL has every event", t12)

    finally:
        # Everything this run may have created, whether or not its check got as far as removing it.
        try:
            h.call("webview.create", persistent=True, url=BASE + "blank.html")
            h.call("js.eval", script="try { await (await navigator.storage.getDirectory()).removeEntry(dirName, { recursive: true }); } catch (e) {} return 1",
                   args={"dirName": RUN})
        except HarnessError:
            pass
        try:  # downloads of this run that finished after its wait gave up
            for e in h.call("fs.list", path="Downloads")["entries"]:
                if RUN in e["path"] and e["path"] not in downloaded:
                    downloaded.append(e["path"])
        except HarnessError:
            pass
        for path in downloaded:
            try:
                h.call("fs.delete", path=path)
            except HarnessError:
                pass
        for cleanup in ({"path": FIXTURES, "recursive": True}, {"path": RUN, "recursive": True},
                        {"path": f"PageFiles/{RUN}.bin"}, {"path": "Screenshots/" + RUN + "-snapshot.png"},
                        {"path": "Screenshots/" + RUN + "-window.png"}):
            try:
                h.call("fs.delete", **cleanup)
            except HarnessError:
                pass
        # The static server as it was before the run (even if this run failed to start its own).
        try:
            if not static_before:
                pass
            elif not static_before.get("enabled"):
                h.call("static.stop")
            elif (static_before.get("port"), static_before.get("root")) != (8080, "www"):
                h.call("static.start", port=static_before["port"], root=static_before["root"])
        except HarnessError:
            pass


    failed = [x for x in r.results if x[2] == "FAIL"]
    print(f"\n{sum(1 for x in r.results if x[2] == 'PASS')} passed, {len(failed)} failed, "
          f"{sum(1 for x in r.results if x[2] == 'SKIP')} skipped")
    h.close()
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
