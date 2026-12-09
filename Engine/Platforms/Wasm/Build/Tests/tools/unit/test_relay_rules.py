"""relay's decisions: the handshake, where a request may go, and WebSocket frames."""

import asyncio
import ipaddress
import struct
from http import HTTPStatus

import pytest

from uewasm.relay.beacon import source_prefix
from uewasm.relay.routes import (
    DEFAULT_ALLOW,
    BeaconRoute,
    Handshake,
    Refusal,
    RelayPolicy,
    Route,
    TcpRoute,
    UdpRoute,
    parse_handshake,
    route,
)
from uewasm.relay.websocket import (
    MAX_MESSAGE,
    Opcode,
    WebSocketClosed,
    accept_key,
    encode_frame,
    read_message,
)

POLICY = RelayPolicy(
    allow=tuple(ipaddress.ip_network(n) for n in DEFAULT_ALLOW),
    beacon_ports=frozenset({14001}),
    tcp_ports=frozenset({1981}),
    origins=frozenset({"https://games.example.com"}),
    own_names=frozenset({"buildbox"}),
)


def handshake(target: str, origin: str | None = None, host: str = "127.0.0.1:8889") -> Handshake:
    lines = [f"GET {target} HTTP/1.1", f"Host: {host}", "Upgrade: websocket", "Sec-WebSocket-Key: abc"]
    lines += [f"Origin: {origin}"] if origin else []
    return parse_handshake(("\r\n".join(lines) + "\r\n\r\n").encode())


ROUTE_CASES: list[tuple[str, Handshake, Route]] = [
    ("udp to a LAN server", handshake("/udp?to=192.168.1.20:7777"), UdpRoute("192.168.1.20", 7777)),
    ("udp to loopback", handshake("/udp?to=127.0.0.1:7777"), UdpRoute("127.0.0.1", 7777)),
    ("udp to the internet", handshake("/udp?to=8.8.8.8:53"), Refusal(HTTPStatus.FORBIDDEN, "refused", "8.8.8.8:53")),
    ("udp to a name", handshake("/udp?to=server:7777"), Refusal(HTTPStatus.FORBIDDEN, "refused", "server:7777")),
    ("udp to port 0", handshake("/udp?to=10.0.0.1:0"), Refusal(HTTPStatus.FORBIDDEN, "refused", "10.0.0.1:0")),
    ("the beacon port", handshake("/beacon?port=14001"), BeaconRoute(14001)),
    ("another beacon port", handshake("/beacon?port=53"), Refusal(HTTPStatus.FORBIDDEN, "refused_beacon", "53")),
    ("tcp to the trace server", handshake("/tcp?to=127.0.0.1:1981"), TcpRoute("127.0.0.1", 1981)),
    (
        "tcp to another port",
        handshake("/tcp?to=127.0.0.1:22"),
        Refusal(HTTPStatus.FORBIDDEN, "refused_tcp", "127.0.0.1:22"),
    ),
    ("unknown path", handshake("/http?to=127.0.0.1:80"), Refusal(HTTPStatus.NOT_FOUND, "not_found", "/http")),
    (
        "another site's page",
        handshake("/udp?to=10.0.0.1:7777", origin="https://evil.example"),
        Refusal(HTTPStatus.FORBIDDEN, "refused_origin", "https://evil.example"),
    ),
    (
        "a listed origin",
        handshake("/udp?to=10.0.0.1:7777", origin="https://games.example.com/", host="relay.example.com"),
        UdpRoute("10.0.0.1", 7777),
    ),
]


@pytest.mark.parametrize(("request_", "expected"), [c[1:] for c in ROUTE_CASES], ids=[c[0] for c in ROUTE_CASES])
def test_routes(request_: Handshake, expected: Route) -> None:
    assert route(request_, POLICY) == expected


def test_a_plain_http_request_is_not_found() -> None:
    plain = parse_handshake(b"GET /udp?to=127.0.0.1:7777 HTTP/1.1\r\nHost: x\r\n\r\n")
    assert route(plain, POLICY) == Refusal(HTTPStatus.NOT_FOUND, "not_found", "/udp")


@pytest.mark.parametrize(
    ("origin", "host", "allowed"),
    [
        (None, "127.0.0.1:8889", True),
        ("http://localhost:8800", "127.0.0.1:8889", True),
        ("http://192.168.1.5:8800", "192.168.1.5:8889", True),
        ("http://buildbox:8800", "buildbox:8889", True),
        ("http://rebound.example:8800", "rebound.example:8889", False),
        ("http://192.168.1.5:8800", "192.168.1.6:8889", False),
    ],
)
def test_page_origins(origin: str | None, host: str, allowed: bool) -> None:
    assert POLICY.origin_allowed(origin, host) is allowed


def test_the_handshake_answer_follows_rfc_6455() -> None:
    assert accept_key("dGhlIHNhbXBsZSBub25jZQ==") == "s3pPLMBiTxaQ9kYGzzhZRbK+xOo="


@pytest.mark.parametrize(("size", "header"), [(5, b"\x82\x05"), (200, b"\x82\x7e\x00\xc8"), (70000, b"\x82\x7f")])
def test_frame_lengths(size: int, header: bytes) -> None:
    assert encode_frame(Opcode.BINARY, b"x" * size).startswith(header)


def test_beacon_replies_name_their_source() -> None:
    assert source_prefix("192.168.1.20", 7777) == bytes([192, 168, 1, 20]) + struct.pack("!H", 7777)
    assert source_prefix("::1", 7777) is None


def masked(opcode: Opcode, payload: bytes, final: bool = True) -> bytes:
    mask = b"\x01\x02\x03\x04"
    body = bytes(b ^ mask[i % 4] for i, b in enumerate(payload))
    return bytes([(0x80 if final else 0) | opcode, 0x80 | len(payload)]) + mask + body


class FakeTransport(asyncio.Transport):
    def __init__(self) -> None:
        super().__init__()
        self.sent = bytearray()

    def write(self, data: bytes | bytearray | memoryview) -> None:  # pyright: ignore[reportIncompatibleMethodOverride]
        self.sent += data

    def get_write_buffer_size(self) -> int:
        return len(self.sent)

    def is_closing(self) -> bool:
        return False

    def close(self) -> None:
        pass


async def read_from(frames: bytes) -> tuple[bytes, bytes]:
    """The first message read from these client frames, and what the server wrote back meanwhile."""
    reader = asyncio.StreamReader()
    reader.feed_data(frames)
    reader.feed_eof()
    transport = FakeTransport()
    writer = asyncio.StreamWriter(transport, asyncio.Protocol(), reader, asyncio.get_running_loop())
    return await read_message(reader, writer), bytes(transport.sent)


def test_a_message_split_over_frames_is_joined_and_pings_answered() -> None:
    frames = masked(Opcode.BINARY, b"he", final=False) + masked(Opcode.PING, b"p") + masked(Opcode.CONTINUATION, b"y")
    message, sent = asyncio.run(read_from(frames))
    assert message == b"hey"
    assert sent == encode_frame(Opcode.PONG, b"p")


@pytest.mark.parametrize(
    "frames",
    [masked(Opcode.CLOSE, b""), b"\x82\x7f" + struct.pack("!Q", MAX_MESSAGE + 1), b"\x83\x00"],
    ids=["close", "too large", "unknown opcode"],
)
def test_the_channel_ends_on_close_or_a_broken_frame(frames: bytes) -> None:
    with pytest.raises(WebSocketClosed):
        asyncio.run(read_from(frames))
