"""Self-test of ws_relay.py, standard library only, no browser: the relay runs in this process on loopback.

  python -I ws_relay_selftest.py

Checks: a /udp echo; a /tcp echo (8 MB through a TCP echo server, in order and complete, which also runs the relay's
backpressure); /tcp to a port --tcp-port does not list is refused; /tcp is refused when --tcp-port is not given; an upgrade
from another page's origin is refused. Exit 0 when every check passes.
"""

from __future__ import annotations

import asyncio
import base64
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))  # -I leaves the script's folder out
import ws_relay  # noqa: E402


async def ws_connect(port: int, path: str, origin: str | None = None):
    """A minimal WebSocket client: returns (reader, writer) after a 101, or the HTTP status line of a refusal"""
    reader, writer = await asyncio.open_connection("127.0.0.1", port)
    key = base64.b64encode(os.urandom(16)).decode()
    request = (f"GET {path} HTTP/1.1\r\nHost: 127.0.0.1:{port}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
               f"Sec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n")
    if origin:
        request += f"Origin: {origin}\r\n"
    writer.write((request + "\r\n").encode())
    await writer.drain()
    response = (await reader.readuntil(b"\r\n\r\n")).decode("latin-1")
    status = response.split("\r\n", 1)[0]
    if " 101 " not in status:
        writer.close()
        return None, status
    return reader, writer


def ws_send(writer: asyncio.StreamWriter, payload: bytes, opcode: int = 0x2) -> None:
    """A client frame: masked, as a browser sends it"""
    mask = os.urandom(4)
    n = len(payload)
    head = bytes([0x80 | opcode])
    if n < 126:
        head += bytes([0x80 | n])
    elif n < 65536:
        head += bytes([0x80 | 126]) + struct.pack("!H", n)
    else:
        head += bytes([0x80 | 127]) + struct.pack("!Q", n)
    writer.write(head + mask + bytes(b ^ mask[i % 4] for i, b in enumerate(payload)))


async def check_udp_echo(relay_port: int) -> None:
    loop = asyncio.get_running_loop()

    class Echo(asyncio.DatagramProtocol):
        def connection_made(self, transport):
            self.transport = transport

        def datagram_received(self, data, addr):
            self.transport.sendto(data, addr)

    transport, _ = await loop.create_datagram_endpoint(Echo, local_addr=("127.0.0.1", 0))
    udp_port = transport.get_extra_info("sockname")[1]
    try:
        reader, writer = await ws_connect(relay_port, f"/udp?to=127.0.0.1:{udp_port}")
        assert reader, f"/udp upgrade refused: {writer}"
        ws_send(writer, b"datagram")
        await writer.drain()
        _, payload = await asyncio.wait_for(ws_relay.read_frame(reader), 5)
        assert payload == b"datagram", payload
        writer.close()
    finally:
        transport.close()


async def check_tcp_echo(relay_port: int, tcp_port: int) -> None:
    reader, writer = await ws_connect(relay_port, f"/tcp?to=127.0.0.1:{tcp_port}")
    assert reader, f"/tcp upgrade refused: {writer}"
    total = 140 * 60000  # about 8 MB, whole chunks
    sent = bytearray()

    async def send_all():
        seed = 0
        while len(sent) < total:
            chunk = bytes((seed + i) & 0xFF for i in range(60000))
            seed += 7
            sent.extend(chunk)
            ws_send(writer, chunk)
            await writer.drain()

    sender = asyncio.ensure_future(send_all())
    received = bytearray()
    while len(received) < total:
        flags, payload = await asyncio.wait_for(ws_relay.read_frame(reader), 20)
        assert flags & 0x0F == 0x2, f"opcode {flags & 0x0F}"
        received.extend(payload)
    await sender
    assert len(received) == total, f"{len(received)} bytes echoed, {total} sent"
    assert bytes(received) == bytes(sent), "the echoed stream differs"
    ws_send(writer, b"", 0x8)
    await writer.drain()
    writer.close()


async def check_refused(relay_port: int, path: str, origin: str | None, what: str) -> None:
    reader, status = await ws_connect(relay_port, path, origin)
    assert reader is None and " 403 " in status, f"{what}: expected 403, got {status}"


async def run() -> int:
    async def echo(reader, writer):
        try:
            while data := await reader.read(65536):
                writer.write(data)
                await writer.drain()
        finally:
            writer.close()

    echo_server = await asyncio.start_server(echo, "127.0.0.1", 0)
    tcp_port = echo_server.sockets[0].getsockname()[1]
    unlisted = tcp_port + 1 if tcp_port < 65535 else tcp_port - 1

    with_tcp = ws_relay.Relay(ws_relay.DEFAULT_ALLOW, [], [14001], [tcp_port])
    without_tcp = ws_relay.Relay(ws_relay.DEFAULT_ALLOW, [], [14001])
    server_a = await asyncio.start_server(with_tcp.handle, "127.0.0.1", 0)
    server_b = await asyncio.start_server(without_tcp.handle, "127.0.0.1", 0)
    port_a = server_a.sockets[0].getsockname()[1]
    port_b = server_b.sockets[0].getsockname()[1]

    checks = [
        ("udp echo", check_udp_echo(port_a)),
        ("tcp echo 8 MB", check_tcp_echo(port_a, tcp_port)),
        ("tcp refused port", check_refused(port_a, f"/tcp?to=127.0.0.1:{unlisted}", None, "unlisted port")),
        ("tcp off by default", check_refused(port_b, f"/tcp?to=127.0.0.1:{tcp_port}", None, "no --tcp-port")),
        ("tcp refused origin", check_refused(port_a, f"/tcp?to=127.0.0.1:{tcp_port}", "http://other.example", "origin")),
        ("tcp refused destination", check_refused(port_a, f"/tcp?to=8.8.8.8:{tcp_port}", None, "outside --allow")),
    ]
    failed = 0
    for name, check in checks:
        try:
            await asyncio.wait_for(check, 60)
            print(f"PASS {name}", flush=True)
        except Exception as error:
            failed += 1
            print(f"FAIL {name}: {type(error).__name__}: {error}", flush=True)
    for server in (server_a, server_b, echo_server):
        server.close()
    print("ws_relay selftest: " + ("ok" if not failed else f"{failed} failed"), flush=True)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(asyncio.run(run()))
