"""serve over loopback HTTP: files, ranges, .br, refusals and the __ue endpoints."""

import http.client
import json
import os
import shutil
import socket
import ssl
import subprocess
import threading
from collections.abc import Iterator
from contextlib import closing
from dataclasses import dataclass
from pathlib import Path

import pytest

from uewasm.lib.tls import server_context
from uewasm.serve.game_run import GameRun
from uewasm.serve.handler import StageServer
from uewasm.serve.sessions import SessionTracker
from uewasm.serve.state import ServeState

WASM = bytes(range(256)) * 4
BROTLI = b"pretend brotli"


@dataclass
class Answer:
    status: int
    headers: http.client.HTTPMessage
    body: bytes


@pytest.fixture
def stage(tmp_path: Path) -> Path:
    binaries = tmp_path / "Game" / "Binaries" / "Wasm"
    binaries.mkdir(parents=True)
    (tmp_path / "index.html").write_text("<!doctype html>")
    (binaries / "Game.wasm").write_bytes(WASM)
    (binaries / "Game.wasm.br").write_bytes(BROTLI)
    os.utime(binaries / "Game.wasm", (1000, 1000))
    (binaries / "Game.js.symbols").write_text("0:main")
    (tmp_path / ".env").write_text("SECRET=1")
    # Symbols are listed here only to show the never-public rule wins over a list.
    listed = [{"url": "Game/Binaries/Wasm/Game.wasm"}, {"url": "Game/Binaries/Wasm/Game.js.symbols"}]
    (tmp_path / "wasm-cache.json").write_text(json.dumps(listed))
    return tmp_path


@dataclass
class Running:
    server: StageServer
    state: ServeState
    printed: list[str]

    def request(self, method: str, path: str, headers: dict[str, str] | None = None, body: bytes = b"") -> Answer:
        with closing(http.client.HTTPConnection("127.0.0.1", self.server.server_port, timeout=5)) as connection:
            headers = headers or {}
            connection.putrequest(method, path, skip_host="Host" in headers, skip_accept_encoding=True)
            for name, value in headers.items():
                connection.putheader(name, value)
            if body:
                connection.putheader("Content-Length", str(len(body)))
            connection.endheaders(body or None)
            response = connection.getresponse()
            if path.endswith("__ue/session") or "__ue/session?" in path:
                return Answer(response.status, response.msg, response.read(64) if response.status == 200 else b"")
            return Answer(response.status, response.msg, response.read())


@pytest.fixture
def running(stage: Path) -> Iterator[Running]:
    printed: list[str] = []
    state = ServeState(stage.resolve(), "127.0.0.1", frozenset({"localhost"}))
    state.sessions = SessionTracker(grace_s=10)
    state.game = GameRun(printed.extend)
    server = StageServer(("127.0.0.1", 0), state)
    thread = threading.Thread(target=server.serve_forever, kwargs={"poll_interval": 0.05}, daemon=True)
    thread.start()
    yield Running(server, state, printed)
    server.shutdown()
    server.server_close()


def test_every_answer_carries_isolation_headers(running: Running) -> None:
    for path in ("/index.html", "/missing.txt"):
        answer = running.request("GET", path)
        assert answer.headers["Cross-Origin-Opener-Policy"] == "same-origin"
        assert answer.headers["Cross-Origin-Embedder-Policy"] == "require-corp"
        assert answer.headers["Cross-Origin-Resource-Policy"] == "cross-origin"
        assert answer.headers["X-Content-Type-Options"] == "nosniff"


def test_the_folder_serves_its_page(running: Running) -> None:
    answer = running.request("GET", "/")
    assert (answer.status, answer.body) == (200, b"<!doctype html>")
    assert answer.headers["Content-Type"] == "text/html; charset=utf-8"


def test_a_range_is_206_with_raw_bytes(running: Running) -> None:
    answer = running.request("GET", "/Game/Binaries/Wasm/Game.wasm", {"Range": "bytes=4-7", "Accept-Encoding": "br"})
    assert (answer.status, answer.body) == (206, WASM[4:8])
    assert answer.headers["Content-Range"] == f"bytes 4-7/{len(WASM)}"
    assert answer.headers["Content-Encoding"] is None


def test_a_whole_file_goes_out_as_brotli_when_accepted(running: Running) -> None:
    answer = running.request("GET", "/Game/Binaries/Wasm/Game.wasm", {"Accept-Encoding": "gzip, br"})
    assert (answer.status, answer.body, answer.headers["Content-Encoding"]) == (200, BROTLI, "br")
    assert answer.headers["Content-Type"] == "application/wasm"
    plain = running.request("GET", "/Game/Binaries/Wasm/Game.wasm")
    assert (plain.body, plain.headers["Vary"]) == (WASM, "Accept-Encoding")


def test_a_stale_brotli_sibling_is_not_sent(running: Running, stage: Path) -> None:
    wasm = stage / "Game" / "Binaries" / "Wasm" / "Game.wasm"
    os.utime(wasm.with_name("Game.wasm.br"), (500, 500))
    answer = running.request("GET", "/Game/Binaries/Wasm/Game.wasm", {"Accept-Encoding": "br"})
    assert (answer.body, answer.headers["Content-Encoding"], answer.headers["Vary"]) == (WASM, None, None)


def test_an_unchanged_file_revalidates_to_304(running: Running, stage: Path) -> None:
    first = running.request("GET", "/index.html")
    etag = first.headers["ETag"]
    assert first.status == 200 and etag and first.headers["Last-Modified"]
    again = running.request("GET", "/index.html", {"If-None-Match": etag})
    assert (again.status, again.body, again.headers["ETag"]) == (304, b"", etag)
    os.utime(stage / "index.html", (2000, 2000))
    assert running.request("GET", "/index.html", {"If-None-Match": etag}).status == 200


def test_the_brotli_body_has_its_own_validator(running: Running) -> None:
    raw = running.request("GET", "/Game/Binaries/Wasm/Game.wasm")
    br = running.request("GET", "/Game/Binaries/Wasm/Game.wasm", {"Accept-Encoding": "br"})
    assert raw.headers["ETag"] != br.headers["ETag"]
    assert running.request("GET", "/Game/Binaries/Wasm/Game.wasm", {"If-None-Match": br.headers["ETag"]}).status == 200


def test_a_file_no_list_names_is_404(running: Running, stage: Path) -> None:
    (stage / "notes.txt").write_text("private")
    (stage / "Game" / "Binaries" / "Wasm" / "Old.wasm").write_bytes(WASM)
    assert running.request("GET", "/notes.txt").status == 404
    assert running.request("GET", "/Game/Binaries/Wasm/Old.wasm").status == 404


def test_a_rewritten_list_is_read_again(running: Running, stage: Path) -> None:
    (stage / "Game" / "Binaries" / "Wasm" / "New.wasm").write_bytes(WASM)
    assert running.request("GET", "/Game/Binaries/Wasm/New.wasm").status == 404
    (stage / "wasm-cache.json").write_text(json.dumps([{"url": "Game/Binaries/Wasm/New.wasm"}]))
    os.utime(stage / "wasm-cache.json", (5000, 5000))
    assert running.request("GET", "/Game/Binaries/Wasm/New.wasm").status == 200


def test_head_sends_headers_only(running: Running) -> None:
    answer = running.request("HEAD", "/Game/Binaries/Wasm/Game.wasm")
    assert (answer.status, answer.body, answer.headers["Content-Length"]) == (200, b"", str(len(WASM)))


@pytest.mark.parametrize(
    "path",
    [
        "/.env",
        "/Game/Binaries/Wasm/Game.wasm.br",
        "/Game/Binaries/Wasm/Game.js.symbols",
        "/%2e%2e/etc/passwd",
        "/index%00.html",
    ],
)
def test_refused_files_are_404(running: Running, path: str) -> None:
    assert running.request("GET", path).status == 404


def test_a_link_out_of_the_root_is_404(running: Running, stage: Path, tmp_path_factory: pytest.TempPathFactory) -> None:
    outside = tmp_path_factory.mktemp("outside") / "secret.txt"
    outside.write_text("secret")
    (stage / "notes.txt").symlink_to(outside)
    assert running.request("GET", "/notes.txt").status == 404


def test_a_rebound_host_name_is_refused(running: Running) -> None:
    assert running.request("GET", "/index.html", {"Host": "evil.example"}).status == 403


def test_inflight_counts_file_answers(running: Running) -> None:
    running.request("GET", "/index.html")
    counts = json.loads(running.request("GET", "/__ue/inflight").body)
    assert counts["started"] == counts["ended"] >= 1
    assert counts["in_flight"] == 0


def test_the_session_stream_names_this_server(running: Running) -> None:
    sessions = running.state.sessions
    assert sessions is not None
    answer = running.request("GET", "/__ue/session")
    assert answer.headers["Content-Type"] == "text/event-stream"
    assert answer.body.startswith(f"event: ue-server\ndata: {sessions.server_id}\n\n".encode())
    assert running.request("GET", "/__ue/session?server=someone-else").status == 204
    assert running.request("GET", "/__ue/session", {"Origin": "http://evil.example"}).status == 403


def test_the_page_log_reaches_the_output(running: Running) -> None:
    host = f"127.0.0.1:{running.server.server_port}"
    ok = running.request("POST", "/__ue/log", {"X-UE-Log": "1", "Host": host}, b"LogInit: hi\nUE_RUN DONE 4\n")
    assert ok.status == 204
    assert running.printed == ["LogInit: hi", "UE_RUN DONE 4"]
    assert running.state.game is not None and running.state.game.code == 4
    assert running.request("POST", "/__ue/log", {"Host": host}, b"x").status == 403
    assert running.request("POST", "/__ue/log", {"X-UE-Log": "1", "Host": host, "Content-Length": "-1"}).status == 400


def test_the_log_is_404_without_game_run(running: Running) -> None:
    running.state.game = None
    host = f"127.0.0.1:{running.server.server_port}"
    assert running.request("POST", "/__ue/log", {"X-UE-Log": "1", "Host": host}, b"x").status == 404


def test_a_malformed_request_line_gets_400(running: Running) -> None:
    with socket.create_connection(("127.0.0.1", running.server.server_port), timeout=5) as raw:
        # A valid version, so the answer has a status line on every Python (a bad version gets an HTTP/0.9 body).
        raw.sendall(b"GET /a b HTTP/1.1\r\n\r\n")
        assert raw.recv(64).split(b" ")[1] == b"400"


OPENSSL_SELF_SIGNED = [
    "openssl",
    "req",
    "-x509",
    "-newkey",
    "rsa:2048",
    "-nodes",
    "-days",
    "1",
    "-subj",
    "/CN=localhost",
]


@pytest.mark.skipif(shutil.which("openssl") is None, reason="needs openssl to make a test certificate")
def test_tls_serves_https(stage: Path, tmp_path_factory: pytest.TempPathFactory) -> None:
    keys = tmp_path_factory.mktemp("tls")
    cert, key = keys / "cert.pem", keys / "key.pem"
    subprocess.run(
        [*OPENSSL_SELF_SIGNED, "-keyout", str(key), "-out", str(cert)],
        check=True,
        capture_output=True,
    )
    state = ServeState(stage.resolve(), "127.0.0.1", frozenset({"localhost"}))
    server = StageServer(("127.0.0.1", 0), state, server_context(str(cert), str(key)))
    thread = threading.Thread(target=server.serve_forever, kwargs={"poll_interval": 0.05}, daemon=True)
    thread.start()
    try:
        client = ssl.create_default_context(cafile=str(cert))
        client.check_hostname = False
        connection = http.client.HTTPSConnection("127.0.0.1", server.server_port, timeout=5, context=client)
        with closing(connection):
            connection.request("GET", "/index.html", headers={"Host": "localhost"})
            response = connection.getresponse()
            assert (response.status, response.read()) == (200, b"<!doctype html>")
    finally:
        server.shutdown()
        server.server_close()
