"""What one server's request threads share: the stage, the run's trackers and the in-flight counts."""

from __future__ import annotations

import threading
from dataclasses import dataclass, field
from pathlib import Path

from uewasm.serve.game_run import GameRun
from uewasm.serve.listed import StageListing
from uewasm.serve.net import Shaper
from uewasm.serve.sessions import SessionTracker


class InFlight:
    """File responses between their request and their last byte; a harness waits for zero before it measures."""

    def __init__(self) -> None:
        self._lock = threading.Lock()
        self.in_flight = self.started = self.ended = self.peak = 0

    def begin(self) -> None:
        with self._lock:
            self.in_flight += 1
            self.started += 1
            self.peak = max(self.peak, self.in_flight)

    def end(self) -> None:
        with self._lock:
            self.in_flight -= 1
            self.ended += 1

    def snapshot(self) -> dict[str, int]:
        with self._lock:
            return {"in_flight": self.in_flight, "started": self.started, "ended": self.ended, "peak": self.peak}


@dataclass
class ServeState:
    root: Path  # resolved
    bind: str
    own_names: frozenset[str]  # Host names besides IP addresses that this server answers
    shaper: Shaper | None = None
    sessions: SessionTracker | None = None
    game: GameRun | None = None
    in_flight: InFlight = field(default_factory=InFlight)
    listing: StageListing = field(init=False)

    def __post_init__(self) -> None:
        self.listing = StageListing(self.root)
