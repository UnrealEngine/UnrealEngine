"""The open pages of a `--exit-after-session` run, and when the server should stop because the last one closed.

A page opened with ?ue-session=1 holds one request to __ue/session open. A reload reconnects within the grace
period; a closed tab does not, and the server then exits.
"""

from __future__ import annotations

import secrets
import threading
from enum import Enum


class SessionState(Enum):
    WAITING = "no page has connected yet"
    OPEN = "at least one page is connected"
    EMPTY = "the last page left; waiting out the grace period"
    EXPIRED = "the grace period passed with no page"


class SessionTracker:
    """Thread-safe: each session request runs on its own thread, and a watcher polls `expired`."""

    def __init__(self, grace_s: float) -> None:
        # Pages reconnect naming this id, so a tab left open from an earlier run cannot keep this run alive.
        self.server_id = secrets.token_hex(8)
        self._grace_s = grace_s
        self._lock = threading.Lock()
        self._state = SessionState.WAITING
        self._live = 0
        self._empty_since = 0.0

    @property
    def state(self) -> SessionState:
        return self._state

    def opened(self) -> None:
        with self._lock:
            self._live += 1
            if self._state != SessionState.EXPIRED:  # the server is already stopping
                self._state = SessionState.OPEN

    def closed(self, now: float) -> None:
        with self._lock:
            self._live -= 1
            if self._live == 0 and self._state == SessionState.OPEN:
                self._state, self._empty_since = SessionState.EMPTY, now

    def expired(self, now: float) -> bool:
        with self._lock:
            if self._state == SessionState.EMPTY and now - self._empty_since >= self._grace_s:
                self._state = SessionState.EXPIRED
            return self._state == SessionState.EXPIRED

    def accepts(self, named_server: str) -> bool:
        """A reconnecting page names the server it first reached; a fresh page names none."""
        return named_server in ("", self.server_id)
