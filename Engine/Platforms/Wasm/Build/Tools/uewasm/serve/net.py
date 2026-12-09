"""`--net`: a slower network on the server side. The browser's own throttling misses the service worker's fetches,
which carry most of the game's bytes."""

from __future__ import annotations

import threading
import time
from dataclasses import dataclass

# Named profiles: (Mbit/s, round trip ms). 300mbit is a typical home connection, 10mbit a slow one.
NET_PROFILES: dict[str, tuple[float, float]] = {
    "300mbit": (300.0, 20.0),
    "50mbit": (50.0, 40.0),
    "10mbit": (10.0, 80.0),
}


@dataclass(frozen=True)
class NetShape:
    bytes_per_s: float
    round_trip_s: float


def parse_net(text: str) -> NetShape | None:
    """'none', a profile name, or '<Mbit>/<ms>' (UAT's -WasmNet also passes '<Mbit>:<ms>'). Raises ValueError."""
    if text == "none":
        return None
    if text in NET_PROFILES:
        mbit, rtt_ms = NET_PROFILES[text]
    else:
        mbit_text, _, rtt_text = text.replace(":", "/").partition("/")
        mbit, rtt_ms = float(mbit_text.lower().removesuffix("mbit")), float(rtt_text or 0)
    if mbit <= 0 or rtt_ms < 0:
        raise ValueError(f"--net {text}: the bandwidth must be above zero and the round trip not negative")
    return NetShape(mbit * 1e6 / 8, rtt_ms / 1000)


class Shaper:
    """One bandwidth shared by every connection: `wait` sleeps until the shared budget covers the bytes."""

    def __init__(self, shape: NetShape) -> None:
        self.shape = shape
        self._lock = threading.Lock()
        self._next_free = time.monotonic()

    def wait(self, nbytes: int) -> None:
        with self._lock:
            now = time.monotonic()
            self._next_free = max(now, self._next_free) + nbytes / self.shape.bytes_per_s
            delay = self._next_free - now
        time.sleep(delay)
