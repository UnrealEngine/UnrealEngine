"""The code-only hot swap's decisions: which stage entries are the game's binaries, whether a build matches them, and
what a rebuilt binary's entry says."""

from __future__ import annotations

from pathlib import PurePosixPath

from uewasm.lib.manifest import CacheEntry, FileHashes
from uewasm.lib.stage import BINARY_SUFFIXES, binaries_folder, binary_config


def listed_binaries(entries: list[CacheEntry], project: str) -> dict[str, CacheEntry]:
    """The list's entries for the project's game scripts and modules, by file name."""
    folder = binaries_folder(project)
    found: dict[str, CacheEntry] = {}
    for entry in entries:
        url = PurePosixPath(str(entry["url"]))
        if str(url.parent) == folder and url.suffix in BINARY_SUFFIXES:
            found[url.name] = entry
    return found


def built_for_stage(built: list[str], listed: list[str]) -> list[str]:
    """The built binaries of the stage's own configurations; the folder may also hold other configurations' builds."""
    configs = {binary_config(name) for name in listed}
    return sorted(n for n in built if PurePosixPath(n).suffix in BINARY_SUFFIXES and binary_config(n) in configs)


def file_set_problems(built: list[str], listed: list[str]) -> list[str]:
    """Every mismatch between the build and the stage, checked before anything is copied: a refusal must never leave
    new bytes under old hashes."""
    new = [
        f"{name} was built but the stage does not list it: stage and package once"
        for name in built
        if name not in listed
    ]
    gone = [
        f"{name} is in the stage but was not built: build its configuration" for name in listed if name not in built
    ]
    return new + gone


def updated_entry(entry: CacheEntry, hashes: FileHashes, code: str | None) -> CacheEntry:
    """The entry for a rebuilt file: new size and hashes, its code hash if it is a module, and no `br`, since its
    .br sibling is now stale and removed."""
    fresh: CacheEntry = {k: v for k, v in entry.items() if k != "br"}
    fresh |= {"size": hashes.size, "sha256": hashes.sha256, "pieces": list(hashes.pieces)}
    if code is not None:
        fresh["code"] = code
    return fresh
