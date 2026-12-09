"""`/beacon?port=<p>`: LAN discovery. Each message is broadcast on the relay's LAN to that port; every datagram that
arrives on the port goes back to each page on it, prefixed with its source (4-byte IPv4, 2-byte port, big-endian)."""

from __future__ import annotations

import asyncio
import ipaddress
import socket
import struct
from typing import Any

from uewasm.relay.channel import end_reason, log_event
from uewasm.relay.websocket import buffer_full, close, read_message, send_binary

BROADCAST = "255.255.255.255"


def source_prefix(host: str, port: int) -> bytes | None:
    """The bytes put before a reply so the page knows who answered; None for a non-IPv4 source."""
    try:
        return ipaddress.IPv4Address(host).packed + struct.pack("!H", port)
    except ValueError:
        return None


class BeaconPort(asyncio.DatagramProtocol):
    """One UDP port's beacon traffic, shared by every page on it. The listener binds with address reuse next to any
    local host's own beacon socket, so it sees the replies broadcast to that port."""

    def __init__(self, port: int) -> None:
        self.port = port
        self.pages: set[asyncio.StreamWriter] = set()
        self._listener: asyncio.DatagramTransport | None = None
        self._sender: asyncio.DatagramTransport | None = None
        self._sender_port = -1

    async def start(self) -> None:
        loop = asyncio.get_running_loop()
        listen = _broadcast_socket(self.port, reuse=True)
        self._listener, _ = await loop.create_datagram_endpoint(lambda: self, sock=listen)
        send = _broadcast_socket(0, reuse=False)
        self._sender_port = send.getsockname()[1]
        self._sender, _ = await loop.create_datagram_endpoint(asyncio.DatagramProtocol, sock=send)

    def datagram_received(self, data: bytes, addr: tuple[str | Any, int]) -> None:
        host, port = str(addr[0]), addr[1]
        prefix = source_prefix(host, port)
        if port == self._sender_port or prefix is None:  # our own query coming back
            return
        log_event("beacon_reply", port=self.port, source=f"{host}:{port}", bytes=len(data), clients=len(self.pages))
        for writer in list(self.pages):
            if not writer.is_closing() and not buffer_full(writer):
                send_binary(writer, prefix + data)

    def broadcast(self, data: bytes) -> None:
        if self._sender is not None:
            self._sender.sendto(data, (BROADCAST, self.port))

    def close(self) -> None:
        for transport in (self._listener, self._sender):
            if transport is not None:
                transport.close()
        self._listener = self._sender = None


def _broadcast_socket(port: int, reuse: bool) -> socket.socket:
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        if reuse:
            sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        sock.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
        sock.bind(("0.0.0.0", port))
    except OSError:
        sock.close()
        raise
    return sock


class BeaconHub:
    """The open beacon ports. A port is shared while any page uses it and closed with its last page."""

    def __init__(self) -> None:
        self._ports: dict[int, tuple[BeaconPort, asyncio.Future[None]]] = {}

    async def join(self, port: int, writer: asyncio.StreamWriter) -> BeaconPort:
        # Registered before the start is awaited, so a second page arriving meanwhile shares this one.
        if port not in self._ports:
            beacon = BeaconPort(port)
            self._ports[port] = (beacon, asyncio.ensure_future(beacon.start()))
        beacon, starting = self._ports[port]
        beacon.pages.add(writer)
        try:
            await starting
        except OSError:
            self.leave(beacon, writer)
            raise
        return beacon

    def leave(self, beacon: BeaconPort, writer: asyncio.StreamWriter) -> None:
        beacon.pages.discard(writer)
        if not beacon.pages:
            beacon.close()
            if self._ports.get(beacon.port, (None,))[0] is beacon:
                del self._ports[beacon.port]


async def relay_beacon(reader: asyncio.StreamReader, writer: asyncio.StreamWriter, hub: BeaconHub, port: int) -> None:
    try:
        beacon = await hub.join(port, writer)
    except OSError as error:
        log_event("beacon_close", port=port, reason=f"bind failed: {error}", queries=0)
        close(writer)
        return
    log_event("beacon_open", port=port, clients=len(beacon.pages))
    queries, reason = 0, "closed"
    try:
        while True:
            beacon.broadcast(await read_message(reader, writer))
            queries += 1
    except Exception as error:
        reason = end_reason(error)
    finally:
        hub.leave(beacon, writer)
        log_event("beacon_close", port=port, reason=reason, queries=queries)
        close(writer)
