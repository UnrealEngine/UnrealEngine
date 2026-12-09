"""The server side of WebSocket (RFC 6455) on asyncio streams: the handshake answer and binary messages.

The standard library has no WebSocket, and the relay must stay stdlib-only, so this is the minimum the engine uses:
binary messages up to MAX_MESSAGE, pings, and close.
"""

from __future__ import annotations

import asyncio
import base64
import hashlib
import struct
from enum import IntEnum

_HANDSHAKE_GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
MAX_MESSAGE = 64 * 1024  # one datagram; the engine never sends more
# Over this many bytes waiting to go out, the relay drops datagrams (UDP may) or stops reading (TCP must not drop).
MAX_BUFFERED = 1024 * 1024
CLOSE_INTERNAL_ERROR = 1011


class Opcode(IntEnum):
    CONTINUATION = 0x0
    TEXT = 0x1
    BINARY = 0x2
    CLOSE = 0x8
    PING = 0x9
    PONG = 0xA


class WebSocketClosed(Exception):
    """The client closed, or broke the protocol; the message says which."""


def accept_key(client_key: str) -> str:
    return base64.b64encode(hashlib.sha1((client_key + _HANDSHAKE_GUID).encode()).digest()).decode()


def switching_protocols(client_key: str) -> bytes:
    return (
        "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
        f"Sec-WebSocket-Accept: {accept_key(client_key)}\r\n\r\n"
    ).encode()


def encode_frame(opcode: Opcode, payload: bytes) -> bytes:
    """One final, unmasked frame (servers never mask)."""
    size = len(payload)
    if size < 126:
        length = bytes([size])
    elif size < 1 << 16:
        length = bytes([126]) + struct.pack("!H", size)
    else:
        length = bytes([127]) + struct.pack("!Q", size)
    return bytes([0x80 | opcode]) + length + payload


def unmask(payload: bytes, mask: bytes) -> bytes:
    return bytes(byte ^ mask[i % 4] for i, byte in enumerate(payload))


def buffer_full(writer: asyncio.StreamWriter) -> bool:
    return writer.transport.get_write_buffer_size() > MAX_BUFFERED


def send_binary(writer: asyncio.StreamWriter, payload: bytes) -> None:
    writer.write(encode_frame(Opcode.BINARY, payload))


async def read_frame(reader: asyncio.StreamReader) -> tuple[Opcode, bool, bytes]:
    """(opcode, final, payload) of one frame."""
    first, second = await reader.readexactly(2)
    size = second & 0x7F
    if size == 126:
        size = struct.unpack("!H", await reader.readexactly(2))[0]
    elif size == 127:
        size = struct.unpack("!Q", await reader.readexactly(8))[0]
    if size > MAX_MESSAGE:
        raise WebSocketClosed(f"frame of {size} bytes")
    mask = await reader.readexactly(4) if second & 0x80 else b""
    payload = await reader.readexactly(size)
    try:
        opcode = Opcode(first & 0x0F)
    except ValueError:
        raise WebSocketClosed(f"unknown opcode {first & 0x0F}") from None
    return opcode, bool(first & 0x80), unmask(payload, mask) if mask else payload


async def read_message(reader: asyncio.StreamReader, writer: asyncio.StreamWriter) -> bytes:
    """The next data message, with its continuation frames joined; answers pings on the way."""
    message = b""
    while True:
        opcode, final, payload = await read_frame(reader)
        if opcode == Opcode.CLOSE:
            raise WebSocketClosed("closed by the client")
        if opcode == Opcode.PING:
            if not buffer_full(writer):  # a client that sends pings but never reads must not grow the buffer
                writer.write(encode_frame(Opcode.PONG, payload))
            continue
        if opcode == Opcode.PONG:
            continue
        message += payload
        if len(message) > MAX_MESSAGE:
            raise WebSocketClosed("message too large")
        if final:
            return message


def close(writer: asyncio.StreamWriter, code: int | None = None) -> None:
    """Sends a close frame and closes the stream; a client already gone is fine."""
    try:
        writer.write(encode_frame(Opcode.CLOSE, b"" if code is None else struct.pack("!H", code)))
        writer.close()
    except (OSError, RuntimeError):
        pass
