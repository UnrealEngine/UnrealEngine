"""Where a WebSocket request may go: `/udp?to=`, `/beacon?port=` or `/tcp?to=`, inside the relay's policy.

The engine's socket layer (SocketSubsystemWasm, the Wasm trace layer) opens these paths; the policy keeps other web
pages, and destinations outside the allowed networks, from using the relay to reach the LAN.
"""

from __future__ import annotations

import ipaddress
from collections.abc import Callable
from dataclasses import dataclass
from http import HTTPStatus
from urllib.parse import parse_qs, urlsplit

LOOPBACK_NAMES = frozenset({"localhost", "127.0.0.1", "::1"})
# Loopback, the private ranges and shared address space (carrier-grade NAT and many corporate LANs).
DEFAULT_ALLOW = ("127.0.0.0/8", "10.0.0.0/8", "172.16.0.0/12", "192.168.0.0/16", "100.64.0.0/10")
DEFAULT_BEACON_PORT = 14001  # OnlineSubsystemNull's LAN beacon


@dataclass(frozen=True)
class Handshake:
    method: str
    path: str
    query: dict[str, str]  # first value of each parameter
    headers: dict[str, str]  # lower-case names

    @property
    def is_websocket(self) -> bool:
        return (
            self.method == "GET"
            and bool(self.headers.get("sec-websocket-key"))
            and self.headers.get("upgrade", "").lower() == "websocket"
        )


def parse_handshake(head: bytes) -> Handshake:
    lines = head.decode("latin-1").split("\r\n")
    method, path, *_ = [*lines[0].split(" "), "", ""]
    headers: dict[str, str] = {}
    for line in lines[1:]:
        name, colon, value = line.partition(":")
        if colon:
            headers[name.strip().lower()] = value.strip()
    url = urlsplit(path)
    query = {name: values[0] for name, values in parse_qs(url.query).items()}
    return Handshake(method, url.path, query, headers)


@dataclass(frozen=True)
class RelayPolicy:
    allow: tuple[ipaddress.IPv4Network | ipaddress.IPv6Network, ...]
    beacon_ports: frozenset[int]
    tcp_ports: frozenset[int]  # empty turns /tcp off
    origins: frozenset[str]  # lower case, no trailing slash; "*" allows any page
    own_names: frozenset[str]  # this machine's names, lower case

    def destination_allowed(self, host: str) -> bool:
        try:
            address = ipaddress.ip_address(host)
        except ValueError:
            return False
        return address.version == 4 and any(address in network for network in self.allow)

    def origin_allowed(self, origin: str | None, host_header: str | None) -> bool:
        """Browsers always send Origin. A page from the relay's own address or machine name may connect; any other
        name must be listed, because a rebound DNS name sends a matching Origin and Host."""
        origin = (origin or "").rstrip("/").lower()
        if not origin or origin in self.origins or "*" in self.origins:
            return True
        page_host = urlsplit(origin).hostname or ""
        relay_host = (urlsplit("//" + (host_header or "")).hostname or "").lower()
        if page_host in LOOPBACK_NAMES and relay_host in LOOPBACK_NAMES:
            return True
        return page_host == relay_host and (_is_ip(relay_host) or relay_host in self.own_names)


@dataclass(frozen=True)
class UdpRoute:
    host: str
    port: int


@dataclass(frozen=True)
class BeaconRoute:
    port: int


@dataclass(frozen=True)
class TcpRoute:
    host: str
    port: int


@dataclass(frozen=True)
class Refusal:
    status: HTTPStatus
    event: str  # the log line's event name
    detail: str


Route = UdpRoute | BeaconRoute | TcpRoute | Refusal


def route(request: Handshake, policy: RelayPolicy) -> Route:
    if not request.is_websocket:
        return Refusal(HTTPStatus.NOT_FOUND, "not_found", request.path)
    if not policy.origin_allowed(request.headers.get("origin"), request.headers.get("host")):
        return Refusal(HTTPStatus.FORBIDDEN, "refused_origin", request.headers.get("origin", ""))
    pick = PATHS.get(request.path)
    return pick(request.query, policy) if pick else Refusal(HTTPStatus.NOT_FOUND, "not_found", request.path)


def _udp(query: dict[str, str], policy: RelayPolicy) -> Route:
    host, port = _destination(query.get("to", ""))
    if port is None or not 0 < port < 1 << 16 or not policy.destination_allowed(host):
        return Refusal(HTTPStatus.FORBIDDEN, "refused", query.get("to", ""))
    return UdpRoute(host, port)


def _beacon(query: dict[str, str], policy: RelayPolicy) -> Route:
    # The beacon broadcasts whatever it is sent onto the LAN, so only the listed beacon ports.
    text = query.get("port", "")
    if not text.isdigit() or int(text) not in policy.beacon_ports:
        return Refusal(HTTPStatus.FORBIDDEN, "refused_beacon", text)
    return BeaconRoute(int(text))


def _tcp(query: dict[str, str], policy: RelayPolicy) -> Route:
    # Only listed ports inside the allowed networks: the relay is not a general TCP proxy.
    host, port = _destination(query.get("to", ""))
    if port is None or port not in policy.tcp_ports or not policy.destination_allowed(host):
        return Refusal(HTTPStatus.FORBIDDEN, "refused_tcp", query.get("to", ""))
    return TcpRoute(host, port)


PATHS: dict[str, Callable[[dict[str, str], RelayPolicy], Route]] = {"/udp": _udp, "/beacon": _beacon, "/tcp": _tcp}


def _destination(text: str) -> tuple[str, int | None]:
    """`<ipv4>:<port>` as (host, port); port None if it is not a number."""
    host, _, port = text.rpartition(":")
    return host, int(port) if port.isdigit() else None


def _is_ip(name: str) -> bool:
    try:
        ipaddress.ip_address(name)
    except ValueError:
        return False
    return True
