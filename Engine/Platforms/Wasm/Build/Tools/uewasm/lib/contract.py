"""The host contract (Build/Web/contract/host-contract.json) as typed Python values.

Every tool that serves, checks or deploys a stage reads its MIME types, headers and never-public rules from here.
"""

from __future__ import annotations

import fnmatch
import json
from dataclasses import dataclass
from functools import cache
from pathlib import Path, PurePosixPath
from typing import Any

CONTRACT_PATH = Path(__file__).resolve().parents[3] / "Web" / "contract" / "host-contract.json"


@dataclass(frozen=True)
class NeverPublic:
    glob: str
    why: str


@dataclass(frozen=True)
class Contract:
    raw: dict[str, Any]
    mime: dict[str, str]
    headers_all: dict[str, str]
    headers_revalidate: dict[str, str]
    always_revalidate: frozenset[str]
    never_public: tuple[NeverPublic, ...]
    exit_codes: dict[str, int]


@cache
def load(path: Path = CONTRACT_PATH) -> Contract:
    raw: dict[str, Any] = json.loads(path.read_text(encoding="utf-8"))
    http = raw["http"]
    return Contract(
        raw=raw,
        mime=dict(http["mime"]),
        headers_all=dict(http["headers"]["all"]),
        headers_revalidate=dict(http["headers"]["revalidate"]),
        always_revalidate=frozenset(http["alwaysRevalidate"]),
        never_public=tuple(NeverPublic(e["glob"], e["why"]) for e in http["neverPublic"]),
        exit_codes=dict(raw["exitCodes"]),
    )


def mime_type(path: str, contract: Contract | None = None) -> str:
    """The Content-Type for a file name; unknown suffixes are served as bytes."""
    suffix = PurePosixPath(path).suffix.lower()
    return (contract or load()).mime.get(suffix, "application/octet-stream")


def never_public_reason(path: str, contract: Contract | None = None) -> str | None:
    """Why a stage-relative path must never be published, or None if it may be."""
    posix = PurePosixPath(path)
    for rule in (contract or load()).never_public:
        if _matches(posix, rule.glob):
            return rule.why
    return None


def _matches(path: PurePosixPath, glob: str) -> bool:
    # A glob without a slash matches the file name at any depth; "**/x/**" matches a folder anywhere.
    if "/" not in glob:
        return fnmatch.fnmatch(path.name, glob)
    folder = glob.strip("*/")
    return folder in path.parts[:-1]
