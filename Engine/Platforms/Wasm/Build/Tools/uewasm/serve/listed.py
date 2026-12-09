"""Which stage files the server sends: the page's own files and what the stage's lists name, nothing else.

A stage folder can hold notes, archives or old builds next to the game; on --bind 0.0.0.0 anything served is public, so
the server answers only for files the stage was built to publish.
"""

from __future__ import annotations

import json
import threading
from pathlib import Path, PurePosixPath
from typing import Any, cast

from uewasm.lib import contract


class StageListing:
    """The stage's publishable paths, re-read when a list file changes (update-binaries rewrites wasm-cache.json)."""

    def __init__(self, root: Path) -> None:
        self._root = root
        self._lock = threading.Lock()
        self._seen: tuple[float, ...] = ()
        self._listed: frozenset[str] = frozenset()
        stage = contract.load().raw["stage"]
        self._lists = tuple(stage["lists"].values())
        self._page_files = frozenset(stage["pageFiles"]) | frozenset(self._lists)
        self._page_folders = tuple(stage["pageFolders"])

    def allows(self, relative: str) -> bool:
        path = PurePosixPath(relative)
        if relative in self._page_files or (path.parts and path.parts[0] in self._page_folders):
            return True
        return relative in self._current()

    def _current(self) -> frozenset[str]:
        stamps = tuple(self._mtime(name) for name in self._lists)
        with self._lock:
            if stamps != self._seen:
                self._seen, self._listed = stamps, frozenset(self._read_urls())
            return self._listed

    def _mtime(self, name: str) -> float:
        try:
            return (self._root / name).stat().st_mtime
        except OSError:
            return -1.0

    def _read_urls(self) -> set[str]:
        """Every url the cache list and the mount list name; a list that is missing or the kill switch adds none."""
        urls: set[str] = set()
        for name in self._lists:
            try:
                entries = json.loads((self._root / name).read_text(encoding="utf-8"))
            except (OSError, ValueError):
                continue
            if isinstance(entries, list):
                urls |= {url for entry in cast("list[object]", entries) if isinstance(url := _url_of(entry), str)}
        return urls


def _url_of(entry: object) -> object:
    return cast("dict[str, Any]", entry).get("url") if isinstance(entry, dict) else None
