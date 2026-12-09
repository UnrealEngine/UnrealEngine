"""`/udp?to=<ipv4>:<port>`: one page socket's datagrams to one UDP address and back, one message per datagram."""

from __future__ import annotations

import asyncio
from collections.abc import Callable
from typing import Any

from uewasm.relay.channel import Counts, end_reason, log_event
from uewasm.relay.routes import UdpRoute
from uewasm.relay.websocket import buffer_full, close, read_message, send_binary


class _Replies(asyncio.DatagramProtocol):
    def __init__(self, on_datagram: Callable[[bytes], None]) -> None:
        self._on_datagram = on_datagram

    def datagram_received(self, data: bytes, addr: tuple[str | Any, int]) -> None:
        self._on_datagram(data)


async def relay_udp(reader: asyncio.StreamReader, writer: asyncio.StreamWriter, to: UdpRoute, client: int) -> None:
    counts = Counts("udp")

    def to_page(data: bytes) -> None:
        if writer.is_closing() or buffer_full(writer):  # a page that stops reading loses datagrams, as UDP may
            return
        counts.to_page(len(data))
        send_binary(writer, data)

    # One UDP socket per page socket, so the server sees each browser as its own client.
    loop = asyncio.get_running_loop()
    transport, _ = await loop.create_datagram_endpoint(lambda: _Replies(to_page), remote_addr=(to.host, to.port))
    target = f"{to.host}:{to.port}"
    log_event("open", client=client, to=target, udp_local=transport.get_extra_info("sockname"))
    reason = "closed"
    try:
        while True:
            data = await read_message(reader, writer)
            counts.to_target(len(data))
            transport.sendto(data)
    except Exception as error:
        reason = end_reason(error)
    finally:
        transport.close()
        log_event("close", client=client, to=target, reason=reason, **counts.values)
        close(writer)
