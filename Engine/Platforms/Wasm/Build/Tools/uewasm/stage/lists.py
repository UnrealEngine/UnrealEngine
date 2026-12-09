"""Which staged files the stage's lists name: the engine mounts every data file, the data cache also keeps the game's
binaries. The page and its own scripts are left out of both: the page loads them itself."""

from __future__ import annotations

import fnmatch
from enum import Enum
from pathlib import PurePosixPath

from uewasm.lib import contract
from uewasm.lib.manifest import CacheEntry, FileHashes
from uewasm.lib.stage import BINARY_SUFFIXES

_STAGE = contract.load().raw["stage"]
_PAGE_FOLDERS = frozenset(_STAGE["pageFolders"])
_NOT_LISTED: tuple[str, ...] = (*_STAGE["notListed"], *_STAGE["lists"].values(), "*.tmp")


class Listed(Enum):
    NOT_LISTED = "not listed"
    BINARY = "binary"  # in the cache list only: the page loads the game's script and module itself
    MOUNT = "mount"  # in both lists


def classify(relative: str) -> Listed:
    """How one stage-relative path is listed. Files at the stage root are the page's or UAT's own."""
    path = PurePosixPath(relative)
    if len(path.parts) < 2 or path.parts[0] in _PAGE_FOLDERS:
        return Listed.NOT_LISTED
    if any(fnmatch.fnmatch(path.name, rule) for rule in _NOT_LISTED) or contract.never_public_reason(relative):
        return Listed.NOT_LISTED
    if "Binaries" in path.parts[:-1]:
        return Listed.BINARY if path.suffix in BINARY_SUFFIXES else Listed.NOT_LISTED
    return Listed.MOUNT


def mount_entry(relative: str, size: int) -> dict[str, object]:
    """The engine mounts each file at its stage path, from the root."""
    return {"path": "/" + relative, "url": relative, "size": size}


def cache_entry(relative: str, hashes: FileHashes, code: str | None) -> CacheEntry:
    entry: CacheEntry = {"url": relative, "size": hashes.size, "sha256": hashes.sha256, "pieces": list(hashes.pieces)}
    if code is not None:
        entry["code"] = code
    return entry
