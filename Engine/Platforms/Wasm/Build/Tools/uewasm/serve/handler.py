"""The HTTP side of `serve`: one handler per connection, answering files, ranges and the three __ue endpoints."""

from __future__ import annotations

import json
import os
import socket
import ssl
import sys
import threading
import time
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from typing import Any, cast
from urllib.parse import parse_qs, unquote, urlsplit

from uewasm.lib import contract
from uewasm.serve import access
from uewasm.serve.responses import FileFacts, FilePlan, plan_file
from uewasm.serve.sessions import SessionTracker
from uewasm.serve.state import ServeState

_SERVE = contract.load().raw["serve"]
ENDPOINTS: dict[str, str] = dict(_SERVE["endpoints"])
LOG_HEADER: str = _SERVE["logHeader"]
LOG_MAX_BYTES: int = _SERVE["logMaxBytes"]
SESSION_EVENT = "ue-server"  # the stream's first event; its data is the server id the page reconnects with
SESSION_BEAT_S = 1.0  # a write to a closed tab fails, which is how the server notices it even in a throttled tab
IDLE_TIMEOUT_S = 30  # a connection silent this long (idle keep-alive, half a request) is closed
MAX_CONNECTIONS = 256
CHUNK_BYTES = 1 << 20
SHAPED_CHUNK_BYTES = 1 << 14  # small enough that shaping is smooth
CLIENT_GONE = (BrokenPipeError, ConnectionResetError, ConnectionAbortedError, TimeoutError)


def endpoint_of(url_path: str) -> str | None:
    """Which endpoint a path names; the page may live in a subfolder, so only the path's end counts."""
    return next((name for name, path in ENDPOINTS.items() if url_path.endswith("/" + path)), None)


class StageServer(ThreadingHTTPServer):
    daemon_threads = True  # open session streams must not keep the process alive
    # On Windows SO_REUSEADDR would let a second server bind a busy port, so the port search would never move on.
    allow_reuse_address = os.name != "nt"

    def __init__(self, address: tuple[str, int], state: ServeState, tls: ssl.SSLContext | None = None) -> None:
        self.state = state
        self._slots = threading.BoundedSemaphore(MAX_CONNECTIONS)
        super().__init__(address, StageHandler)
        if tls is not None:
            # Handshakes run on each connection's thread (StageHandler.setup): a slow client cannot stall accept.
            self.socket = tls.wrap_socket(self.socket, server_side=True, do_handshake_on_connect=False)

    def server_bind(self) -> None:
        if os.name == "nt" and hasattr(socket, "SO_EXCLUSIVEADDRUSE"):
            self.socket.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)  # pyright: ignore[reportAttributeAccessIssue]
        super().server_bind()

    def handle_error(self, request: Any, client_address: Any) -> None:
        if isinstance(
            sys.exc_info()[1], (*CLIENT_GONE, ssl.SSLError)
        ):  # a dropped connection or failed handshake is routine
            return
        super().handle_error(request, client_address)

    def process_request(self, request: Any, client_address: Any) -> None:
        if not self._slots.acquire(blocking=False):  # over the limit: close it rather than queue a thread
            self.shutdown_request(request)
            return
        try:
            super().process_request(request, client_address)
        except BaseException:
            self._slots.release()
            raise

    def process_request_thread(self, request: Any, client_address: Any) -> None:
        try:
            super().process_request_thread(request, client_address)
        finally:
            self._slots.release()


class StageHandler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"  # keep-alive: the engine reads containers in many small ranges
    timeout = IDLE_TIMEOUT_S

    def setup(self) -> None:
        super().setup()
        if isinstance(self.connection, ssl.SSLSocket):
            self.connection.do_handshake()  # within the handler's timeout

    @property
    def stage_server(self) -> StageServer:
        return cast(StageServer, self.server)

    @property
    def state(self) -> ServeState:
        return self.stage_server.state

    def url_path(self) -> str:
        return unquote(urlsplit(self.path).path)

    def end_headers(self) -> None:
        for name, value in contract.load().headers_all.items():  # every response, errors included
            self.send_header(name, value)
        super().end_headers()

    def log_message(self, format: str, *args: Any) -> None:
        if getattr(self, "command", None) and endpoint_of(self.url_path()) is not None:
            return  # endpoint traffic is polled or is the run's own output
        sys.stderr.write("serve: " + (format % args) + "\n")

    def do_HEAD(self) -> None:
        self._answer(head=True)

    def do_GET(self) -> None:
        self._answer(head=False)

    def do_POST(self) -> None:
        try:
            length = int(self.headers.get("Content-Length") or 0)
        except ValueError:
            length = -1
        if length < 0:
            self._empty(HTTPStatus.BAD_REQUEST, close=True)
            return
        status = self._log_post_status(length)
        if status == HTTPStatus.NO_CONTENT and self.state.game is not None:
            self.state.game.post(self.rfile.read(length).decode("utf-8", "replace"))
        self._empty(status, close=status != HTTPStatus.NO_CONTENT)  # an unread body ends the connection

    def _log_post_status(self, length: int) -> HTTPStatus:
        if not access.host_allowed(self.headers.get("Host"), self.state.own_names):
            return HTTPStatus.FORBIDDEN
        if self.state.game is None or endpoint_of(self.url_path()) != "log":
            return HTTPStatus.NOT_FOUND
        post = access.LogPost(
            self.client_address[0], self.headers.get(LOG_HEADER), self.headers.get("Host"), self.headers.get("Origin")
        )
        if access.log_post_refusal(post, access.own_hosts(self.state.bind, self.stage_server.server_port)):
            return HTTPStatus.FORBIDDEN
        return HTTPStatus.REQUEST_ENTITY_TOO_LARGE if length > LOG_MAX_BYTES else HTTPStatus.NO_CONTENT

    def _answer(self, head: bool) -> None:
        if not access.host_allowed(self.headers.get("Host"), self.state.own_names):
            self._empty(HTTPStatus.FORBIDDEN, close=True)
            return
        endpoint = endpoint_of(self.url_path())
        if endpoint == "session" and (sessions := self.state.sessions) is not None:
            self._session(sessions)
        elif endpoint == "inflight":
            self._json(self.state.in_flight.snapshot())
        else:
            self.state.in_flight.begin()
            try:
                self._file(head)
            finally:
                self.state.in_flight.end()

    def _empty(self, status: HTTPStatus, close: bool = False) -> None:
        self.send_response(status)
        for name, value in contract.load().headers_revalidate.items():
            self.send_header(name, value)
        self.send_header("Content-Length", "0")
        if close:
            self.close_connection = True
            self.send_header("Connection", "close")
        self.end_headers()

    def _json(self, value: object) -> None:
        body = json.dumps(value).encode()
        self.send_response(HTTPStatus.OK)
        for name, header in {**contract.load().headers_revalidate, "Content-Type": "application/json"}.items():
            self.send_header(name, header)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def _session(self, sessions: SessionTracker) -> None:
        if not access.origin_allowed(self.headers.get("Origin"), self.headers.get("Host")):
            self._empty(HTTPStatus.FORBIDDEN, close=True)
            return
        named = parse_qs(urlsplit(self.path).query).get("server", [""])[0]
        if not sessions.accepts(named):  # 204 ends an EventSource for good
            self._empty(HTTPStatus.NO_CONTENT, close=True)
            return
        self.close_connection = True
        self.send_response(HTTPStatus.OK)
        self.send_header("Content-Type", "text/event-stream")
        self.send_header("Connection", "close")
        self.end_headers()
        sessions.opened()
        try:
            self.wfile.write(f"event: {SESSION_EVENT}\ndata: {sessions.server_id}\n\n".encode("ascii"))
            while True:
                self.wfile.write(b": ue-session\n\n")
                self.wfile.flush()
                time.sleep(SESSION_BEAT_S)
        except OSError:  # the page closed the request
            pass
        finally:
            sessions.closed(time.monotonic())

    def _file(self, head: bool) -> None:
        path = self._resolve()
        if path is None:
            self._empty(HTTPStatus.NOT_FOUND)
            return
        brotli = path.with_name(path.name + ".br")
        stat = path.stat()
        facts = FileFacts(path.name, stat.st_size, self._fresh_size(brotli, path), stat.st_mtime_ns)
        accept = self.headers.get_all("Accept-Encoding") or []
        plan = plan_file(facts, self.headers.get("Range"), accept, self.headers.get("If-None-Match"))
        self.send_response(plan.status)
        for name, value in plan.headers.items():
            self.send_header(name, value)
        self.end_headers()
        if not head:
            self._send_body(brotli if plan.brotli else path, plan)

    def _resolve(self) -> Path | None:
        """The file a request names, if it is under the root (links followed) and no path rule refuses it."""
        relative = self.url_path().replace("\\", "/").lstrip("/")
        if relative == "" or relative.endswith("/"):
            relative += "index.html"
        if access.path_refusal(relative):
            return None
        try:
            local = self.state.root / relative
            if local.is_dir():
                local = local / "index.html"
            return local if self._may_send(local) else None
        except (OSError, ValueError):  # a name the file system cannot hold, such as one with a NUL
            return None

    def _may_send(self, path: Path) -> bool:
        real = path.resolve()
        if not real.is_file() or not real.is_relative_to(self.state.root):
            return False
        relative = real.relative_to(self.state.root).as_posix()
        return access.path_refusal(relative) is None and self.state.listing.allows(relative)

    def _fresh_size(self, brotli: Path, path: Path) -> int | None:
        """A .br older than its file was made from an earlier build, so it is not sent."""
        real = brotli.resolve()
        if not real.is_file() or not real.is_relative_to(self.state.root):
            return None
        stat = real.stat()
        return stat.st_size if stat.st_mtime >= path.stat().st_mtime else None

    def _send_body(self, path: Path, plan: FilePlan) -> None:
        if plan.span is None or plan.span.length <= 0:
            return
        shaper = self.state.shaper
        if shaper is not None:
            time.sleep(shaper.shape.round_trip_s)  # the request's round trip, before the first byte
        remaining = plan.span.length
        with path.open("rb") as handle:
            handle.seek(plan.span.first)
            while remaining > 0 and (
                chunk := handle.read(min(remaining, SHAPED_CHUNK_BYTES if shaper else CHUNK_BYTES))
            ):
                if shaper is not None:
                    shaper.wait(len(chunk))
                try:
                    self.wfile.write(chunk)
                except CLIENT_GONE:
                    self.close_connection = True
                    return
                remaining -= len(chunk)
