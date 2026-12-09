"""Who may ask the server for what: files it never sends, the Host names it answers, and who may post the page's log.

The server can be reached from the LAN and, through a DNS rebinding, from any site the browser visits; these rules
keep both from reading what they should not.
"""

from __future__ import annotations

import ipaddress
from collections.abc import Callable
from dataclasses import dataclass
from pathlib import PurePosixPath

from uewasm.lib import contract

LOOPBACK_CLIENTS = frozenset({"127.0.0.1", "::1"})
WILDCARD_BINDS = frozenset({"", "0.0.0.0", "::"})


def _is_dot_path(path: PurePosixPath) -> bool:
    return any(part.startswith(".") for part in path.parts)


def _is_raw_brotli(path: PurePosixPath) -> bool:
    return path.name.lower().endswith(".br")


# Each rule a stage-relative path must pass before its bytes go out. The contract's never-public list comes last.
PATH_REFUSALS: tuple[tuple[str, Callable[[PurePosixPath], bool]], ...] = (
    ("a dot file or folder", _is_dot_path),
    ("a raw .br file: it goes out only as a file's Content-Encoding", _is_raw_brotli),
)


def path_refusal(relative: str) -> str | None:
    """Why a stage-relative path is never served, or None if it may be."""
    path = PurePosixPath(relative)
    for reason, refuses in PATH_REFUSALS:
        if refuses(path):
            return reason
    return contract.never_public_reason(relative)


def host_name(header: str) -> str:
    """The name or address in a Host header: no port, no IPv6 brackets, no trailing dot, lower case."""
    host = header.strip().lower()
    if host.startswith("["):
        host = host[1 : host.find("]")] if "]" in host else host[1:]
    elif host.count(":") == 1:
        host = host.rsplit(":", 1)[0]
    return host.rstrip(".")


def is_ip(name: str) -> bool:
    try:
        ipaddress.ip_address(name)
    except ValueError:
        return False
    return True


def host_allowed(header: str | None, own_names: frozenset[str]) -> bool:
    """A rebound name is another site's page reading this server, so only addresses and this computer's names pass.
    A request without Host (HTTP/1.0) cannot come from a browser page and passes."""
    if not header:
        return True
    name = host_name(header)
    return is_ip(name) or name in own_names


def origin_allowed(origin: str | None, host: str | None) -> bool:
    """No Origin, or the page's own: the session and log endpoints never answer another site."""
    if origin is None:
        return True
    return host is not None and origin.lower() in (f"http://{host}".lower(), f"https://{host}".lower())


def own_hosts(bind: str, port: int) -> frozenset[str]:
    """The Host values a page served by this server sends: its address with the port (bare for 80 and 443)."""
    names = {bind, "127.0.0.1", "localhost", "[::1]"} - WILDCARD_BINDS
    with_port = {f"{name}:{port}" for name in names}
    return frozenset(with_port | names if port in (80, 443) else with_port)


@dataclass(frozen=True)
class LogPost:
    client: str
    log_header: str | None
    host: str | None
    origin: str | None


# Only the served page in a browser on this computer may print to the run's output.
LOG_POST_RULES: tuple[tuple[str, Callable[[LogPost, frozenset[str]], bool]], ...] = (
    ("not from this computer", lambda post, _: post.client in LOOPBACK_CLIENTS),
    (f"no {contract.load().raw['serve']['logHeader']}: 1 header", lambda post, _: post.log_header == "1"),
    ("Host is not this server", lambda post, hosts: post.host in hosts),
    ("Origin is another site", lambda post, _: origin_allowed(post.origin, post.host)),
)


def log_post_refusal(post: LogPost, hosts: frozenset[str]) -> str | None:
    for reason, passes in LOG_POST_RULES:
        if not passes(post, hosts):
            return reason
    return None
