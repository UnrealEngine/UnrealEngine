"""The relay over loopback: a page socket's datagrams reach a UDP server and its replies come back, and a TCP
stream passes both ways in order."""

import asyncio
import base64
import ipaddress
import os
from typing import Any

from uewasm.relay.cli import Relay
from uewasm.relay.routes import RelayPolicy
from uewasm.relay.websocket import Opcode, accept_key, read_frame

POLICY = RelayPolicy(
    allow=(ipaddress.ip_network("127.0.0.0/8"),),
    beacon_ports=frozenset(),
    tcp_ports=frozenset(),  # filled per test with the echo server's port
    origins=frozenset(),
    own_names=frozenset(),
)


class Echo(asyncio.DatagramProtocol):
    def connection_made(self, transport: asyncio.BaseTransport) -> None:
        self.transport: Any = transport

    def datagram_received(self, data: bytes, addr: tuple[str | Any, int]) -> None:
        self.transport.sendto(b"echo:" + data, addr)


def client_frame(payload: bytes) -> bytes:
    mask = os.urandom(4)
    body = bytes(b ^ mask[i % 4] for i, b in enumerate(payload))
    return bytes([0x80 | Opcode.BINARY, 0x80 | len(payload)]) + mask + body


async def open_page_socket(relay_port: int, target: str) -> tuple[asyncio.StreamReader, asyncio.StreamWriter]:
    reader, writer = await asyncio.open_connection("127.0.0.1", relay_port)
    key = base64.b64encode(os.urandom(16)).decode()
    writer.write(
        f"GET {target} HTTP/1.1\r\nHost: 127.0.0.1:{relay_port}\r\nUpgrade: websocket\r\n"
        f"Connection: Upgrade\r\nSec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n\r\n".encode()
    )
    answer = await reader.readuntil(b"\r\n\r\n")
    assert answer.startswith(b"HTTP/1.1 101") and accept_key(key).encode() in answer
    return reader, writer


async def udp_round_trip() -> bytes:
    loop = asyncio.get_running_loop()
    echo, _ = await loop.create_datagram_endpoint(Echo, local_addr=("127.0.0.1", 0))
    server = await asyncio.start_server(Relay(POLICY).handle, "127.0.0.1", 0)
    try:
        port = server.sockets[0].getsockname()[1]
        reader, writer = await open_page_socket(port, f"/udp?to=127.0.0.1:{echo.get_extra_info('sockname')[1]}")
        writer.write(client_frame(b"hello"))
        _, _, reply = await asyncio.wait_for(read_frame(reader), 5)
        writer.close()
        return reply
    finally:
        echo.close()
        server.close()


async def tcp_round_trip() -> bytes:
    async def echo(reader: asyncio.StreamReader, writer: asyncio.StreamWriter) -> None:
        writer.write(b"echo:" + await reader.readexactly(10))
        await writer.drain()

    tcp = await asyncio.start_server(echo, "127.0.0.1", 0)
    tcp_port = tcp.sockets[0].getsockname()[1]
    policy = RelayPolicy(POLICY.allow, POLICY.beacon_ports, frozenset({tcp_port}), POLICY.origins, POLICY.own_names)
    server = await asyncio.start_server(Relay(policy).handle, "127.0.0.1", 0)
    try:
        reader, writer = await open_page_socket(server.sockets[0].getsockname()[1], f"/tcp?to=127.0.0.1:{tcp_port}")
        writer.write(client_frame(b"01234") + client_frame(b"56789"))
        received = b""
        while len(received) < 15:
            _, _, chunk = await asyncio.wait_for(read_frame(reader), 5)
            received += chunk
        writer.close()
        return received
    finally:
        tcp.close()
        server.close()


async def refused_answer(target: str) -> bytes:
    server = await asyncio.start_server(Relay(POLICY).handle, "127.0.0.1", 0)
    try:
        reader, writer = await asyncio.open_connection("127.0.0.1", server.sockets[0].getsockname()[1])
        writer.write(f"GET {target} HTTP/1.1\r\nHost: x\r\nUpgrade: websocket\r\nSec-WebSocket-Key: a\r\n\r\n".encode())
        answer = await asyncio.wait_for(reader.read(), 5)
        writer.close()
        return answer
    finally:
        server.close()


def test_a_datagram_reaches_the_server_and_the_reply_comes_back() -> None:
    assert asyncio.run(udp_round_trip()) == b"echo:hello"


def test_a_tcp_stream_passes_in_order() -> None:
    assert asyncio.run(tcp_round_trip()) == b"echo:0123456789"


def test_a_refused_destination_gets_403() -> None:
    assert asyncio.run(refused_answer("/udp?to=8.8.8.8:53")).startswith(b"HTTP/1.1 403 Forbidden")
