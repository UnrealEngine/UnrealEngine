"""`python -m uewasm serve` as UAT's -run starts it: the startup line, the game's exit code, and a busy port."""

import http.client
import re
import socket
import subprocess
import sys
from contextlib import closing
from pathlib import Path

import uewasm

TOOLS = Path(uewasm.__file__).resolve().parents[1]
STARTUP = re.compile(r"^serve: http://127\.0\.0\.1:(\d+)/ from (.+)$")


def serve(*args: str) -> subprocess.Popen[str]:
    return subprocess.Popen(
        [sys.executable, "-m", "uewasm", "serve", *args],
        cwd=TOOLS,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
    )


def test_game_run_prints_the_page_log_and_exits_with_the_games_code(tmp_path: Path) -> None:
    (tmp_path / "index.html").write_text("page")
    process = serve("--root", str(tmp_path), "--port", "0", "--bind", "127.0.0.1", "--game-run")
    assert process.stdout is not None
    line = process.stdout.readline().strip()
    match = STARTUP.match(line)
    assert match, line
    assert Path(match.group(2)) == tmp_path.resolve()
    host = f"127.0.0.1:{match.group(1)}"
    with closing(http.client.HTTPConnection(host, timeout=5)) as connection:
        connection.request("POST", "/__ue/log", body=b"-testexit=Done\nUE_RUN DONE 7\n", headers={"X-UE-Log": "1"})
        assert connection.getresponse().status == 204
    output, _ = process.communicate(timeout=10)
    assert process.returncode == 7
    assert "-testexit (not shown)\nUE_RUN DONE 7\n" in output


def test_a_busy_port_with_one_try_is_a_setup_error(tmp_path: Path) -> None:
    with socket.socket() as holder:
        holder.bind(("127.0.0.1", 0))
        holder.listen()
        process = serve("--root", str(tmp_path), "--port", str(holder.getsockname()[1]))
        _, errors = process.communicate(timeout=10)
    assert process.returncode == 2
    assert "cannot listen" in errors


def test_a_missing_root_is_a_setup_error(tmp_path: Path) -> None:
    process = serve("--root", str(tmp_path / "nope"), "--port", "0")
    process.communicate(timeout=10)
    assert process.returncode == 2


def test_the_server_exits_after_the_last_page_closes(tmp_path: Path) -> None:
    process = serve("--root", str(tmp_path), "--port", "0", "--exit-after-session", "0.2")
    assert process.stdout is not None
    match = STARTUP.match(process.stdout.readline().strip())
    assert match
    with closing(http.client.HTTPConnection(f"127.0.0.1:{match.group(1)}", timeout=5)) as page:
        page.request("GET", "/__ue/session")
        assert page.getresponse().readline() == b"event: ue-server\n"
    process.communicate(timeout=10)
    assert process.returncode == 0
