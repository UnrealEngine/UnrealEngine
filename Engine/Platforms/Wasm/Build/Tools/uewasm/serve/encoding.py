"""Whether a request's Accept-Encoding takes Brotli (RFC 9110 12.5.3). The deploy worker applies the same rules."""

from __future__ import annotations

import re

# Browsers send tens of bytes; a longer header is refused unread rather than parsed.
MAX_ACCEPT_ENCODING = 4096
_QUALITY = re.compile(r"0(?:\.[0-9]{0,3})?|1(?:\.0{0,3})?")


def accepts_brotli(fields: list[str]) -> bool:
    """True if `br` (or `*` when br is not named) has a weight above zero. A coding named twice keeps its lowest
    weight, so a refusal is never overridden."""
    if sum(len(f) + 1 for f in fields) > MAX_ACCEPT_ENCODING + 1:
        return False
    weights: dict[str, float] = {}
    for item in ",".join(fields).split(","):
        coding, *parameters = item.split(";")
        coding = coding.strip().lower()
        if coding:
            weight = min([_quality(p) for p in parameters], default=1.0)
            weights[coding] = min(weight, weights.get(coding, weight))
    return weights.get("br", weights.get("*", 0.0)) > 0.0


def _quality(parameter: str) -> float:
    """A `q=` weight; a malformed one (NaN, above 1, negative) counts as a refusal. Other parameters weigh 1."""
    name, _, value = parameter.partition("=")
    if name.strip().lower() != "q":
        return 1.0
    value = value.strip()
    return float(value) if _QUALITY.fullmatch(value) else 0.0
