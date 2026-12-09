"""Where a stage keeps the game's binaries, and which build configuration a binary's name says."""

from __future__ import annotations

import re
from pathlib import PurePosixPath

from uewasm.lib import contract

_STAGE = contract.load().raw["stage"]
DEFAULT_CONFIG = "Development"
# "{project}/Binaries/Wasm/{game}{configSuffix}": the folder part, and "-Wasm-{config}" as a pattern on the file stem.
BINARIES_FOLDER: str = str(PurePosixPath(_STAGE["binaries"]).parent)
_SUFFIX: str = _STAGE["configSuffix"]["other"]
_CONFIG_SUFFIX = re.compile(re.escape(_SUFFIX).replace(re.escape("{config}"), r"(?P<config>[A-Za-z]+)") + r"$")
BINARY_SUFFIXES = (".wasm", ".js")


def binaries_folder(project: str) -> str:
    """The stage-relative folder of a project's game script and module."""
    return BINARIES_FOLDER.format(project=project)


def binary_config(file_name: str) -> str:
    """`Game.wasm` is Development; `Game-Wasm-Shipping.wasm` is Shipping."""
    match = _CONFIG_SUFFIX.search(PurePosixPath(file_name).stem)
    return match.group("config") if match else DEFAULT_CONFIG
