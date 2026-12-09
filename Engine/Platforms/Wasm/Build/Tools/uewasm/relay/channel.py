"""What every relay channel shares: the JSON event log and how a channel's end is named."""

from __future__ import annotations

import asyncio
import json
import time

from uewasm.relay.websocket import WebSocketClosed


def log_event(event: str, **fields: object) -> None:
    """One JSON line per event on stdout, so a harness can read the relay's traffic."""
    print(json.dumps({"t": round(time.time(), 3), "event": event, **fields}, default=str), flush=True)


def end_reason(error: BaseException) -> str:
    """Why a channel ended, for its close line."""
    if isinstance(error, WebSocketClosed):
        return str(error)
    if isinstance(error, (asyncio.IncompleteReadError, ConnectionError)):
        return type(error).__name__
    raise error


class Counts:
    """Messages and bytes each way, for the close line."""

    def __init__(self, target: str) -> None:
        self.values = {f"to_{target}": 0, "to_ws": 0, f"bytes_to_{target}": 0, "bytes_to_ws": 0}
        self._inward = target

    def to_target(self, nbytes: int) -> None:
        self.values[f"to_{self._inward}"] += 1
        self.values[f"bytes_to_{self._inward}"] += nbytes

    def to_page(self, nbytes: int) -> None:
        self.values["to_ws"] += 1
        self.values["bytes_to_ws"] += nbytes
