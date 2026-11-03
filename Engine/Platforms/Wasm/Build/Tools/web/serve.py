"""Local server for the Wasm build: cross-origin isolation headers, single byte ranges, brotli for code.

Usage: python serve.py --root <staged Wasm folder> [--port 8800] [--bind 127.0.0.1] [--immutable] [--log-json <file>]
                       [--net none|300mbit|50mbit|10mbit|<Mbit>/<ms>] [--tls-cert <pem> --tls-key <pem>]

--tls-cert/--tls-key (POL-43) serve HTTPS with a certificate the user supplies, for LAN and phone tests: a page opened from
another device needs a secure context (cross-origin isolation, SharedArrayBuffer and WebGPU are secure-context only), and
http://<LAN address> is not one. The tool never makes or fetches a certificate; bind a LAN address with --bind.

UE 5.9 engine harness (Engine/Platforms/Wasm/Build/Tools/web, INF-11/POL-50): the large-game web port's Tools/web/serve.py of 2026-10-31
(sha1 in Engine/Extras/UE59/ports/harness.md)
(itself Excavator 40b5f5ca Tools/Web/serve.py), unchanged in behaviour. Network profiles: Q-28 (300 Mbit/s 20 ms default,
50 Mbit/s 40 ms secondary, 10 Mbit/s 80 ms for the instant-shell item only).

Every response carries COOP/COEP/CORP (SharedArrayBuffer needs a cross-origin isolated page). `Range: bytes=a-b` gets a 206
with Content-Range (WasmFS's fetch backend reads containers in chunks). `<file>.br` is served with Content-Encoding: br to a
request without a Range when the client accepts it (w163: the page's service worker loads containers whole); range reads
always get the raw bytes.

--net shapes what the server sends: one bandwidth shared by every connection and one
round trip before each response's first byte. It is done here, not with Chrome's network emulation, because DevTools
throttling of a page does not apply to its service worker's fetches, and the page loads its containers through one.

--exit-after-session <seconds> stops the server once the page is gone: a page opened with ?ue-session=1 keeps one request
to <page folder>/__ue/session open (wasm-harness.js), which the server holds and writes a comment line to every second; when
the last such request has been closed for that many seconds (a closed tab, not a reload, which reconnects within it), the
server exits with 0. UAT's BuildCookRun -run uses it, so the run, and the editor's Launch On task waiting on it, end when the
player closes the tab. Without the option the path is not served (404).
"""

from __future__ import annotations

import argparse
import json
import os
import ssl
import threading
import time
import re
import webbrowser
import socket
import sys
from http import HTTPStatus
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

MIME = {
    ".wasm": "application/wasm",
    ".js": "text/javascript",
    ".mjs": "text/javascript",
    ".json": "application/json",
    ".html": "text/html; charset=utf-8",
    ".css": "text/css",
    ".png": "image/png",
    ".jpg": "image/jpeg",
    ".wgsl": "text/plain; charset=utf-8",
    ".txt": "text/plain; charset=utf-8",
}
NO_CACHE_NAMES = {"index.html", "wasm-manifest.json"}
_RANGE = re.compile(r"^bytes=(\d*)-(\d*)$")
# The named profiles: (Mbit/s, round trip ms). 50mbit is the plan's reference profile (B1); 10mbit a slow connection.
# 300mbit: Daniel's timing target (2026-10-31: the US average connection), 20 ms round trip
NET_PROFILES = {"none": None, "300mbit": (300.0, 20.0), "50mbit": (50.0, 40.0), "10mbit": (10.0, 80.0)}


def parse_net(text: str | None) -> tuple[float, float] | None:
    """'none', a profile name, or '<Mbit>/<ms>' -> (bytes per second, round trip seconds), or None for no shaping."""
    if not text or text == "none":
        return None
    if text in NET_PROFILES:
        mbit, rtt_ms = NET_PROFILES[text]
    else:
        mbit_text, _, rtt_text = text.partition("/")
        mbit, rtt_ms = float(mbit_text.lower().removesuffix("mbit")), float(rtt_text or 0)
    if mbit <= 0:
        raise ValueError(f"--net {text}: the bandwidth must be above zero")
    return mbit * 1e6 / 8, rtt_ms / 1000


class Shaper:
    """One token bucket for every connection: send() blocks until the shared bandwidth allows the bytes."""

    def __init__(self, bytes_per_s: float, rtt_s: float):
        self.rate, self.rtt = bytes_per_s, rtt_s
        self.lock = threading.Lock()
        self.next_free = time.monotonic()

    def wait(self, nbytes: int) -> None:
        with self.lock:
            now = time.monotonic()
            start = max(now, self.next_free)
            self.next_free = start + nbytes / self.rate
            delay = self.next_free - now
        if delay > 0:
            time.sleep(delay)


def parse_range(header: str | None, size: int) -> tuple[int, int] | None | str:
    """Return (first, last) inclusive for one satisfiable range, None for no/ignored range, "unsatisfiable" otherwise."""
    if not header:
        return None
    match = _RANGE.match(header.strip())
    if not match:
        return None  # multi-range or unknown unit: serve the whole file (RFC 9110 allows ignoring Range)
    first_text, last_text = match.groups()
    if first_text == "" and last_text == "":
        return None
    if first_text == "":
        suffix = int(last_text)
        if suffix == 0 or size == 0:
            return "unsatisfiable"
        return max(0, size - suffix), size - 1
    first = int(first_text)
    if first >= size:
        return "unsatisfiable"
    last = size - 1 if last_text == "" else min(int(last_text), size - 1)
    if last < first:
        return "unsatisfiable"
    return first, last


class Sessions:
    """The pages holding a /__ue/session request open (--exit-after-session)."""

    def __init__(self):
        self.lock = threading.Lock()
        self.live = 0
        self.seen = False
        self.empty_since = time.monotonic()

    def enter(self) -> None:
        with self.lock:
            self.live += 1
            self.seen = True

    def leave(self) -> None:
        with self.lock:
            self.live -= 1
            if self.live == 0:
                self.empty_since = time.monotonic()

    def gone_for(self) -> float:
        """Seconds since the last page left, 0 while one is connected or before any page came."""
        with self.lock:
            return time.monotonic() - self.empty_since if self.seen and self.live == 0 else 0.0


class Handler(SimpleHTTPRequestHandler):
    protocol_version = "HTTP/1.1"  # keep-alive: the fetch backend issues many small range requests
    immutable = False
    log_json = None  # an open file: one JSON line per response, for load_report.py
    log_lock = threading.Lock()
    shaper: Shaper | None = None
    sessions: Sessions | None = None

    def log_message(self, fmt, *args):  # quieter than the default: one line per request on stderr
        sys.stderr.write("serve: " + (fmt % args) + "\n")

    def _common_headers(self, path: Path):
        self.send_header("Cross-Origin-Opener-Policy", "same-origin")
        self.send_header("Cross-Origin-Embedder-Policy", "require-corp")
        self.send_header("Cross-Origin-Resource-Policy", "same-origin")
        self.send_header("Accept-Ranges", "bytes")
        if self.immutable and path.name not in NO_CACHE_NAMES:
            self.send_header("Cache-Control", "public, max-age=31536000, immutable")
        else:
            self.send_header("Cache-Control", "no-cache")

    def _resolve(self) -> Path | None:
        local = Path(self.translate_path(self.path))
        if local.is_dir():
            local = local / "index.html"
        return local if local.is_file() else None

    def do_HEAD(self):
        self._serve(head=True)

    def do_GET(self):
        if self.sessions is not None and self.path.split("?")[0].endswith("/__ue/session"):
            self._session()
            return
        self._serve(head=False)

    def _session(self):
        """Hold the page's session request: an event stream of comment lines, one a second. A write fails once the page is
        gone, which is how a closed tab is noticed even when its timers are throttled or the browser was killed."""
        self.close_connection = True
        self.send_response(HTTPStatus.OK)
        self._common_headers(Path("session"))
        self.send_header("Content-Type", "text/event-stream")
        self.send_header("Connection", "close")
        self.end_headers()
        self.sessions.enter()
        try:
            while True:
                self.wfile.write(b": ue-session\n\n")
                self.wfile.flush()
                time.sleep(1.0)
        except OSError:  # BrokenPipe, ConnectionReset or ConnectionAborted: the page closed the request
            pass
        finally:
            self.sessions.leave()

    def _serve(self, head: bool):
        path = self._resolve()
        if path is None:
            self.send_response(HTTPStatus.NOT_FOUND)
            self._common_headers(Path("missing"))
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        mime = MIME.get(path.suffix.lower(), "application/octet-stream")
        body_path, encoding = path, None
        range_header = self.headers.get("Range")
        brotli = path.with_name(path.name + ".br")
        # a .br older than its file is stale (the file was replaced after compression): serve the file
        if (not range_header and brotli.is_file() and brotli.stat().st_mtime >= path.stat().st_mtime
                and "br" in (self.headers.get("Accept-Encoding") or "")):
            body_path, encoding = brotli, "br"
        size = body_path.stat().st_size
        span = parse_range(range_header, size) if encoding is None else None
        if span == "unsatisfiable":
            self.send_response(HTTPStatus.REQUESTED_RANGE_NOT_SATISFIABLE)
            self._common_headers(path)
            self.send_header("Content-Range", f"bytes */{size}")
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        first, last = (0, size - 1) if span is None else span
        length = max(0, last - first + 1)
        self.send_response(HTTPStatus.PARTIAL_CONTENT if span is not None else HTTPStatus.OK)
        self._common_headers(path)
        self.send_header("Content-Type", mime)
        if encoding:
            self.send_header("Content-Encoding", encoding)
            self.send_header("Vary", "Accept-Encoding")
        if span is not None:
            self.send_header("Content-Range", f"bytes {first}-{last}/{size}")
        self.send_header("Content-Length", str(length))
        self.end_headers()
        if head or length == 0:
            self._log_response(path, range_header, 0, encoding, 0)
            return
        started = time.time()
        if self.shaper is not None:
            time.sleep(self.shaper.rtt)  # the request's round trip, before the first byte
        sent = 0
        try:
            sent = self._send_body(body_path, first, length)
        finally:
            self._log_response(path, range_header, sent, encoding, started)

    def _log_response(self, path: Path, range_header: str | None, sent: int, encoding: str | None, started: float):
        if self.log_json is None:
            return
        record = {"t0": round(started or time.time(), 4), "t1": round(time.time(), 4), "path": self.path.split("?")[0],
                  "range": range_header, "bytes": sent, "enc": encoding, "method": self.command}
        with self.log_lock:
            self.log_json.write(json.dumps(record) + "\n")
            self.log_json.flush()

    def _send_body(self, body_path: Path, first: int, length: int) -> int:
        with open(body_path, "rb") as handle:
            handle.seek(first)
            remaining = length
            while remaining:
                chunk = handle.read(min(1 << 20 if self.shaper is None else 1 << 14, remaining))
                if not chunk:
                    break
                if self.shaper is not None:
                    self.shaper.wait(len(chunk))
                try:
                    self.wfile.write(chunk)
                except (BrokenPipeError, ConnectionResetError):
                    break
                remaining -= len(chunk)
        return length - remaining


class StageServer(ThreadingHTTPServer):
    """Port reuse per platform (review R5): on Windows SO_REUSEADDR lets a second server bind a busy port while the old one
    keeps answering, so it stays off and SO_EXCLUSIVEADDRUSE is set; on Linux (EMA hosts) SO_REUSEADDR stays on, so the
    warm load of a pair can bind the cold load's port while its connections sit in TIME_WAIT."""
    allow_reuse_address = os.name != "nt"

    def server_bind(self):
        if os.name == "nt" and hasattr(socket, "SO_EXCLUSIVEADDRUSE"):
            self.socket.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
        super().server_bind()


class TLSServer(StageServer):
    """HTTPS: each accepted connection is wrapped without the handshake, so the handshake runs in the connection's own thread
    (a slow or broken client never blocks the accept loop)."""
    tls: ssl.SSLContext | None = None

    def get_request(self):
        connection, address = super().get_request()
        return self.tls.wrap_socket(connection, server_side=True, do_handshake_on_connect=False), address

    def handle_error(self, request, client_address):  # a client that rejects the certificate: one line, not a traceback
        error = sys.exc_info()[1]
        if isinstance(error, (ssl.SSLError, ConnectionResetError, BrokenPipeError)):
            sys.stderr.write(f"serve: TLS {client_address[0]}: {error}\n")
            return
        super().handle_error(request, client_address)


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--root", required=True)
    parser.add_argument("--port", type=int, default=8800, help="0 picks a free port (printed, and used by --open)")
    parser.add_argument("--bind", default="127.0.0.1")
    parser.add_argument("--immutable", action="store_true")
    parser.add_argument("--log-json", default=None, help="append one JSON line per response (time, path, range, bytes sent)")
    parser.add_argument("--tls-cert", default=None, help="PEM certificate (chain) for HTTPS (with --tls-key; POL-43)")
    parser.add_argument("--tls-key", default=None, help="PEM private key of --tls-cert")
    parser.add_argument("--net", default=None, help="shape the responses: none, 300mbit (300 Mbit/s, 20 ms), 50mbit (50 Mbit/s, 40 ms), "
                        "10mbit (10 Mbit/s, 80 ms) or <Mbit>/<round trip ms>")
    parser.add_argument("--exit-after-session", type=float, default=None, metavar="SECONDS",
                        help="exit 0 this many seconds after the last ?ue-session=1 page closed (UAT's -run)")
    parser.add_argument("--open", default=None, metavar="PAGE",
                        help="open this page (relative to the root, e.g. 'index.html?ue-session=1') in the default browser "
                        "once the server listens (a packaged build's Play_<Game> launcher)")
    args = parser.parse_args(argv)
    if bool(args.tls_cert) != bool(args.tls_key):
        parser.error("--tls-cert and --tls-key go together")
    tls = None
    if args.tls_cert:
        tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        tls.minimum_version = ssl.TLSVersion.TLSv1_2
        try:
            tls.load_cert_chain(args.tls_cert, args.tls_key)
        except (OSError, ssl.SSLError) as error:
            print(f"serve: cannot load --tls-cert/--tls-key: {error}", file=sys.stderr)
            return 2
    root = os.path.abspath(args.root)
    shaping = parse_net(args.net)
    if shaping:
        Handler.shaper = Shaper(*shaping)
    Handler.immutable = args.immutable
    if args.log_json:
        Handler.log_json = open(args.log_json, "a", encoding="utf-8")

    def factory(*handler_args, **handler_kwargs):
        return Handler(*handler_args, directory=root, **handler_kwargs)

    server = (TLSServer if tls is not None else StageServer)((args.bind, args.port), factory)
    if tls is not None:
        server.tls = tls
    scheme = "https" if tls is not None else "http"
    port = server.server_address[1]   # the bound port: --port 0 lets the system pick a free one
    print(f"serve: {scheme}://{args.bind}:{port}/ from {root}" + (f", net {args.net}" if shaping else ""), flush=True)
    if args.open:
        host = "127.0.0.1" if args.bind in ("0.0.0.0", "") else args.bind
        page = f"{scheme}://{host}:{port}/{args.open.lstrip('/')}"
        print(f"serve: opening {page}", flush=True)
        # after serve_forever starts accepting; the socket already listens, so the browser's first request just queues
        threading.Timer(0.2, webbrowser.open, args=(page,)).start()
    if args.exit_after_session is not None:
        Handler.sessions = Sessions()
        grace = max(0.0, args.exit_after_session)

        def watch():
            while Handler.sessions.gone_for() < grace or not Handler.sessions.seen:
                time.sleep(0.25)
            print(f"serve: the page closed {grace:g} s ago: stopping", flush=True)
            server.shutdown()

        threading.Thread(target=watch, name="session-watch", daemon=True).start()
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    return 0


if __name__ == "__main__":
    sys.exit(main())
