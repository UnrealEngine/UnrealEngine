"""`uewasm serve`: serves a staged web build on this computer, as UAT's -run and the archive's Play launchers do."""

from __future__ import annotations

import argparse
import contextlib
import io
import socket
import ssl
import sys
import threading
import time
import webbrowser
from collections.abc import Callable
from pathlib import Path
from typing import Any, cast

from uewasm.lib import contract
from uewasm.lib.tls import server_context
from uewasm.serve.access import WILDCARD_BINDS, is_ip
from uewasm.serve.game_run import GameRun
from uewasm.serve.handler import StageServer
from uewasm.serve.net import NET_PROFILES, Shaper, parse_net
from uewasm.serve.ports import ANY_FREE_PORT, ports_to_try
from uewasm.serve.sessions import SessionTracker
from uewasm.serve.state import ServeState

EXIT = contract.load().exit_codes
STARTUP_LINE: str = contract.load().raw["serve"]["startupLine"]
DEFAULT_PORT = 8800
OPEN_DELAY_S = 0.2  # the socket already listens; this only lets serve_forever start first
WATCH_STEP_S = 0.25


def add_command(commands: argparse._SubParsersAction[argparse.ArgumentParser]) -> None:  # pyright: ignore[reportPrivateUsage]
    parser = commands.add_parser("serve", help="serve a staged web build with the headers, ranges and .br it needs")
    parser.add_argument("--root", required=True, type=Path, help="the staged page folder")
    parser.add_argument("--port", type=int, default=DEFAULT_PORT, help="port to listen on; 0 picks a free one")
    parser.add_argument("--port-tries", type=int, default=1, metavar="N", help="try N ports from --port, then any")
    parser.add_argument("--bind", default="127.0.0.1", help="address to listen on")
    parser.add_argument("--tls-cert", help="PEM certificate: serve https, which phones and other computers need")
    parser.add_argument("--tls-key", help="PEM private key of --tls-cert")
    parser.add_argument("--open", metavar="PAGE", help="open this page, relative to the root, once listening")
    parser.add_argument("--net", help=f"shape responses: none, {', '.join(NET_PROFILES)} or <Mbit>/<round trip ms>")
    parser.add_argument(
        "--exit-after-session", type=float, metavar="S", help="exit S seconds after the last page closed"
    )
    parser.add_argument(
        "--game-run", action="store_true", help="print the page's console and exit with the game's code"
    )
    parser.set_defaults(run=run)


def run(args: argparse.Namespace) -> int:
    root: Path = args.root.resolve()
    if not root.is_dir():
        return _setup_error(f"--root {args.root} is not a folder")
    if bool(args.tls_cert) != bool(args.tls_key):
        return _setup_error("--tls-cert and --tls-key go together")
    try:
        shape = parse_net(args.net) if args.net else None
        tls = server_context(args.tls_cert, args.tls_key) if args.tls_cert else None
    except (ValueError, OSError, ssl.SSLError) as error:
        return _setup_error(str(error))
    state = ServeState(root, args.bind, _own_names(args.bind), shaper=Shaper(shape) if shape else None)
    server = _bind(args.bind, ports_to_try(args.port, args.port_tries), state, tls)
    if server is None:
        return _setup_error(f"cannot listen on {args.bind} port {args.port}")
    scheme = "https" if tls else "http"
    host = "127.0.0.1" if args.bind in WILDCARD_BINDS else args.bind
    print(STARTUP_LINE.format(scheme=scheme, host=host, port=server.server_port, root=root), flush=True)
    if args.open:
        page = f"{scheme}://{host}:{server.server_port}/{args.open.lstrip('/')}"
        print(f"serve: opening {page}", flush=True)
        threading.Timer(OPEN_DELAY_S, webbrowser.open, args=(page,)).start()
    if args.exit_after_session is not None:
        sessions = state.sessions = SessionTracker(max(0.0, args.exit_after_session))
        _watch(server, lambda: sessions.expired(time.monotonic()), "the page closed")
    if args.game_run:
        stdout: object = sys.stdout
        if isinstance(stdout, io.TextIOWrapper):  # the game's text must reach UAT on any console encoding
            cast("io.TextIOWrapper[Any]", stdout).reconfigure(errors="backslashreplace")
        game = state.game = GameRun(_print_lines)
        _watch(server, game.ended.is_set, "the game ended")
    with contextlib.suppress(KeyboardInterrupt):
        server.serve_forever()
    game_code = state.game.code if state.game else None
    return EXIT["ok"] if game_code is None else game_code


def _setup_error(message: str) -> int:
    print(f"serve: {message}", file=sys.stderr)
    return EXIT["setup"]


def _bind(bind: str, ports: list[int], state: ServeState, tls: ssl.SSLContext | None) -> StageServer | None:
    for port in ports:
        if port == ANY_FREE_PORT and len(ports) > 1:
            print("serve: every asked port is busy; a free port loses the browser's cached copy", file=sys.stderr)
        try:
            return StageServer((bind, port), state, tls)
        except OSError as error:
            print(f"serve: cannot listen on port {port}: {error.strerror or error}", file=sys.stderr)
    return None


def _own_names(bind: str) -> frozenset[str]:
    """Names a page may use for this computer, looked up once: getfqdn can wait on a resolver."""
    names = {"localhost", socket.gethostname().lower(), socket.getfqdn().lower()}
    if bind and not is_ip(bind):
        names.add(bind.lower())
    return frozenset(name.rstrip(".") for name in names)


def _print_lines(lines: list[str]) -> None:
    sys.stdout.write("".join(line + "\n" for line in lines))
    sys.stdout.flush()


def _watch(server: StageServer, done: Callable[[], bool], why: str) -> None:
    def watch() -> None:
        while not done():
            time.sleep(WATCH_STEP_S)
        print(f"serve: {why}: stopping", flush=True)
        server.shutdown()

    threading.Thread(target=watch, daemon=True).start()
