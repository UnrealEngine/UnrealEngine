"""Which bytes of a file a Range header asks for. Only one `bytes=` range is answered, as the engine's reads need."""

from __future__ import annotations

import re
from dataclasses import dataclass
from typing import Literal

_ONE_RANGE = re.compile(r"^bytes=(\d*)-(\d*)$")


@dataclass(frozen=True)
class Span:
    first: int
    last: int  # inclusive, as Content-Range writes it

    @property
    def length(self) -> int:
        return self.last - self.first + 1


Whole = Literal["whole"]
Unsatisfiable = Literal["unsatisfiable"]


def pick_span(header: str | None, size: int) -> Span | Whole | Unsatisfiable:
    """A span for one satisfiable range; "whole" when there is no range we answer (RFC 9110 lets a server ignore
    multi-range or unknown units); "unsatisfiable" for a range outside the file."""
    match = _ONE_RANGE.match((header or "").strip())
    if not match or match.groups() == ("", ""):
        return "whole"
    first_text, last_text = match.groups()
    try:
        if first_text == "":
            return _suffix(int(last_text), size)
        first = int(first_text)
        last = size - 1 if last_text == "" else min(int(last_text), size - 1)
    except ValueError:  # more digits than int() reads: no file is that large
        return "unsatisfiable"
    return Span(first, last) if first <= last else "unsatisfiable"


def _suffix(count: int, size: int) -> Span | Unsatisfiable:
    """`bytes=-N`: the last N bytes."""
    if count == 0 or size == 0:
        return "unsatisfiable"
    return Span(max(0, size - count), size - 1)
