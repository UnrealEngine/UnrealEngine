"""Which ports the server tries. The page's cache belongs to its origin, port included, so a launcher asks for the
same port every time and only takes a random one when all its ports are busy."""

from __future__ import annotations

from uewasm.lib import contract

_SERVE = contract.load().raw["serve"]
LAUNCHER_FIRST_PORT: int = _SERVE["portRange"][0]
LAUNCHER_PORT_COUNT: int = _SERVE["portRange"][1] - LAUNCHER_FIRST_PORT + 1
LAUNCHER_TRIES: int = 1 + _SERVE["portTries"]  # the launcher's own port, then the next portTries
ANY_FREE_PORT = 0
_FNV_OFFSET, _FNV_PRIME = 2166136261, 16777619


def ports_to_try(port: int, tries: int) -> list[int]:
    """`--port` and the next `tries - 1`; then, if more than one was asked for, any free port."""
    if port == ANY_FREE_PORT:
        return [ANY_FREE_PORT]
    asked = list(range(port, port + max(1, tries)))
    return [*asked, ANY_FREE_PORT] if tries > 1 else asked


def launcher_port(name: str) -> int:
    """The archive launcher's port for a game: FNV-1a of the lower-case name (game, cook flavor and page folder
    suffix, as UAT joins them) spread over the contract's port range."""
    value = _FNV_OFFSET
    for char in name.lower():
        value = ((value ^ ord(char)) * _FNV_PRIME) & 0xFFFFFFFF
    return LAUNCHER_FIRST_PORT + value % LAUNCHER_PORT_COUNT
