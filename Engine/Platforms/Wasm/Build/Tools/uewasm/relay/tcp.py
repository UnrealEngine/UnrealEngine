"""`/tcp?to=<ipv4>:<port>`: one TCP connection per page socket, bytes both ways in order (Unreal Trace to the trace
server). A side whose send buffer is full stops the relay reading the other side, so a stream never loses bytes."""

from __future__ import annotations

import asyncio
import contextlib

from uewasm.relay.channel import Counts, end_reason, log_event
from uewasm.relay.routes import TcpRoute
from uewasm.relay.websocket import CLOSE_INTERNAL_ERROR, buffer_full, close, read_message, send_binary

CONNECT_TIMEOUT_S = 10
FLUSH_TIMEOUT_S = 10  # the stream's tail reaches the server before the close
CLOSE_TIMEOUT_S = 5
READ_BYTES = 60000  # under one WebSocket message's limit


async def relay_tcp(reader: asyncio.StreamReader, writer: asyncio.StreamWriter, to: TcpRoute, client: int) -> None:
    target = f"{to.host}:{to.port}"
    try:
        tcp_reader, tcp_writer = await asyncio.wait_for(asyncio.open_connection(to.host, to.port), CONNECT_TIMEOUT_S)
    except (OSError, asyncio.TimeoutError) as error:
        log_event("tcp_connect_failed", client=client, to=target, error=str(error) or type(error).__name__)
        close(writer, CLOSE_INTERNAL_ERROR)
        return
    log_event("tcp_open", client=client, to=target, tcp_local=tcp_writer.get_extra_info("sockname"))
    counts = Counts("tcp")

    async def page_to_server() -> str:
        while True:
            data = await read_message(reader, writer)
            counts.to_target(len(data))
            tcp_writer.write(data)
            if buffer_full(tcp_writer):
                await tcp_writer.drain()

    async def server_to_page() -> str:
        while data := await tcp_reader.read(READ_BYTES):
            counts.to_page(len(data))
            send_binary(writer, data)
            if buffer_full(writer):
                await writer.drain()
        return "closed by the TCP peer"

    pumps = [asyncio.ensure_future(page_to_server()), asyncio.ensure_future(server_to_page())]
    reason = "closed"
    try:
        done, _ = await asyncio.wait(pumps, return_when=asyncio.FIRST_COMPLETED)
        first = next(iter(done))
        error = first.exception()
        reason = first.result() if error is None else end_reason(error)
    finally:
        for pump in pumps:
            pump.cancel()
        await asyncio.gather(*pumps, return_exceptions=True)
        reason += await _close_tcp(tcp_writer)
        log_event("tcp_close", client=client, to=target, reason=reason, **counts.values)
        close(writer)


async def _close_tcp(tcp_writer: asyncio.StreamWriter) -> str:
    """Flushes and closes the TCP side; returns a note for the close line if the flush failed."""
    note = ""
    try:
        await asyncio.wait_for(tcp_writer.drain(), FLUSH_TIMEOUT_S)
    except (OSError, asyncio.TimeoutError) as error:
        note = f"; TCP flush failed: {type(error).__name__}"
    tcp_writer.close()
    with contextlib.suppress(OSError, asyncio.TimeoutError):  # a peer that already reset the connection
        await asyncio.wait_for(tcp_writer.wait_closed(), CLOSE_TIMEOUT_S)
    return note
