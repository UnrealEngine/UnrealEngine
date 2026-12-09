"""`uewasm relay`: browsers cannot send UDP, so the web build's sockets send each datagram as a WebSocket message
here, and the relay forwards it as real UDP (and TCP for Unreal Trace)."""

from __future__ import annotations

import argparse
import asyncio
import ipaddress
import itertools
import socket
import ssl
import sys
from dataclasses import dataclass, field
from http import HTTPStatus

from uewasm.lib import contract
from uewasm.lib.tls import server_context
from uewasm.relay.beacon import BeaconHub, relay_beacon
from uewasm.relay.channel import log_event
from uewasm.relay.routes import (
    DEFAULT_ALLOW,
    DEFAULT_BEACON_PORT,
    BeaconRoute,
    Refusal,
    RelayPolicy,
    TcpRoute,
    UdpRoute,
    parse_handshake,
    route,
)
from uewasm.relay.tcp import relay_tcp
from uewasm.relay.udp import relay_udp
from uewasm.relay.websocket import switching_protocols

EXIT = contract.load().exit_codes
DEFAULT_PORT = 8889  # where the engine looks without -WebRelay
HANDSHAKE_TIMEOUT_S = 10


def add_command(commands: argparse._SubParsersAction[argparse.ArgumentParser]) -> None:  # pyright: ignore[reportPrivateUsage]
    parser = commands.add_parser("relay", help="relay the web build's sockets to UDP and TCP")
    parser.add_argument("--port", type=int, default=DEFAULT_PORT, help="port to listen on")
    parser.add_argument("--bind", default="127.0.0.1", help="address to listen on; 0.0.0.0 shares the relay")
    parser.add_argument("--allow", action="append", metavar="NET", help="IPv4 network destinations may be in")
    parser.add_argument("--beacon-port", type=int, action="append", help="UDP port /beacon may broadcast to")
    parser.add_argument("--tcp-port", type=int, action="append", default=[], help="TCP port /tcp may connect to")
    parser.add_argument("--origin", action="append", default=[], help="another page origin allowed to connect")
    parser.add_argument("--tls-cert", help="PEM certificate: serve wss://, which https pages need")
    parser.add_argument("--tls-key", help="PEM private key of --tls-cert")
    parser.set_defaults(run=run)


@dataclass
class Relay:
    policy: RelayPolicy
    beacons: BeaconHub = field(default_factory=BeaconHub)
    clients: itertools.count[int] = field(default_factory=lambda: itertools.count(1))

    async def handle(self, reader: asyncio.StreamReader, writer: asyncio.StreamWriter) -> None:
        try:
            head = await asyncio.wait_for(reader.readuntil(b"\r\n\r\n"), HANDSHAKE_TIMEOUT_S)
        except (asyncio.IncompleteReadError, asyncio.LimitOverrunError, asyncio.TimeoutError):
            writer.close()
            return
        request = parse_handshake(head)
        to = route(request, self.policy)
        if isinstance(to, Refusal):
            if to.status == HTTPStatus.FORBIDDEN:
                log_event(to.event, peer=writer.get_extra_info("peername"), detail=to.detail)
            writer.write(f"HTTP/1.1 {to.status.value} {to.status.phrase}\r\n".encode())
            writer.write(b"Content-Length: 0\r\nConnection: close\r\n\r\n")
            await writer.drain()
            writer.close()
            return
        writer.write(switching_protocols(request.headers["sec-websocket-key"]))
        await writer.drain()
        if isinstance(to, UdpRoute):
            await relay_udp(reader, writer, to, next(self.clients))
        elif isinstance(to, TcpRoute):
            await relay_tcp(reader, writer, to, next(self.clients))
        elif isinstance(to, BeaconRoute):  # pyright: ignore[reportUnnecessaryIsInstance]
            await relay_beacon(reader, writer, self.beacons, to.port)


def run(args: argparse.Namespace) -> int:
    if bool(args.tls_cert) != bool(args.tls_key):
        print("relay: --tls-cert and --tls-key go together", file=sys.stderr)
        return EXIT["setup"]
    try:
        policy = RelayPolicy(
            allow=tuple(ipaddress.ip_network(net, strict=False) for net in args.allow or DEFAULT_ALLOW),
            beacon_ports=frozenset(args.beacon_port or [DEFAULT_BEACON_PORT]),
            tcp_ports=frozenset(args.tcp_port),
            origins=frozenset(origin.rstrip("/").lower() for origin in args.origin),
            own_names=frozenset(name.lower() for name in (socket.gethostname(), socket.getfqdn()) if name),
        )
        tls = server_context(args.tls_cert, args.tls_key) if args.tls_cert else None
    except (ValueError, OSError, ssl.SSLError) as error:
        print(f"relay: {error}", file=sys.stderr)
        return EXIT["setup"]
    try:
        asyncio.run(_serve(Relay(policy), args.bind, args.port, tls))
    except KeyboardInterrupt:
        pass
    except OSError as error:
        print(f"relay: cannot listen on {args.bind}:{args.port}: {error}", file=sys.stderr)
        return EXIT["setup"]
    return EXIT["ok"]


async def _serve(relay: Relay, bind: str, port: int, tls: ssl.SSLContext | None) -> None:
    server = await asyncio.start_server(relay.handle, bind, port, ssl=tls)
    scheme = "wss" if tls else "ws"
    log_event(
        "listening",
        url=f"{scheme}://{bind}:{port}/udp?to=<ip>:<port>",
        allow=[str(net) for net in relay.policy.allow],
        tcp_ports=sorted(relay.policy.tcp_ports),
    )
    async with server:
        await server.serve_forever()
