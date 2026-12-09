"""wasm-cache.json: reading and writing the list, and the size, sha256 and piece hashes of one file."""

from __future__ import annotations

import hashlib
import json
import os
from dataclasses import dataclass
from pathlib import Path
from typing import cast

from uewasm.lib import contract

_CACHE_ENTRY = contract.load().raw["manifests"]["cacheEntry"]
PIECE_BYTES: int = _CACHE_ENTRY["pieceBytes"]
KILL_SWITCH: dict[str, str] = dict(_CACHE_ENTRY["killSwitch"])

CacheEntry = dict[str, object]


class CacheListError(ValueError):
    """wasm-cache.json is missing a part the tools need."""


@dataclass(frozen=True)
class FileHashes:
    size: int
    sha256: str
    pieces: tuple[str, ...]  # sha256 of each PIECE_BYTES slice; an empty file has one empty piece


def hash_file(path: Path) -> FileHashes:
    whole = hashlib.sha256()
    pieces: list[str] = []
    size = 0
    with path.open("rb") as handle:
        while piece := handle.read(PIECE_BYTES):
            whole.update(piece)
            pieces.append(hashlib.sha256(piece).hexdigest())
            size += len(piece)
    return FileHashes(size, whole.hexdigest(), tuple(pieces) or (hashlib.sha256(b"").hexdigest(),))


def read_cache_list(path: Path) -> list[CacheEntry] | None:
    """The list's entries, or None for the kill switch."""
    value: object = json.loads(path.read_text(encoding="utf-8"))
    if value == KILL_SWITCH:
        return None
    if not isinstance(value, list):
        raise CacheListError(f"{path} is neither a list nor the kill switch")
    entries: list[CacheEntry] = []
    for item in cast(list[object], value):
        entry = cast(CacheEntry, item) if isinstance(item, dict) else {}
        if not isinstance(entry.get("url"), str):
            raise CacheListError(f"{path}: an entry without a url")
        entries.append(entry)
    return entries


def render_cache_list(entries: list[CacheEntry]) -> str:
    """One entry per line, so a diff of two stages shows one line per changed file."""
    lines = ",\n".join("  " + json.dumps(entry) for entry in entries)
    return f"[\n{lines}\n]\n"


def write_atomically(path: Path, text: str) -> None:
    """A reader sees the old file or the new one, never half of one."""
    temp = path.with_name(path.name + ".tmp")
    temp.write_text(text, encoding="utf-8", newline="\n")
    os.replace(temp, path)
