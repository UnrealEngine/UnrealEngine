"""Function names for the .psym: the link's name section, filled in from the symbol map, demangled."""

from __future__ import annotations

import os
import shutil
import subprocess
from pathlib import Path

from uewasm.lib.wasm_binary import Module, function_names

CXXFILT = "llvm-cxxfilt"
# emsdk roots that may hold llvm-cxxfilt, before PATH.
EMSDK_ROOT_VARIABLES = ("WASM_EMSDK_ROOT", "EMSDK")


class StaleSymbolMap(ValueError):
    """The symbol map is from another link."""


def read_symbol_map(path: Path) -> dict[int, str]:
    """Emscripten's `<Game>.js.symbols`: `index:name` lines, imported functions first."""
    names: dict[int, str] = {}
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        index, colon, name = line.partition(":")
        if colon and index.isdigit():
            names[int(index)] = name
    return names


def merge_names(debug: Module | None, shipped: Module, symbol_map: dict[int, str]) -> dict[int, str]:
    """The debug .wasm's name section, else the shipped one's; the symbol map names what they leave out."""
    names = function_names(debug) if debug else {}
    names = names or function_names(shipped)
    if symbol_map:
        total = shipped.imported_functions + len(shipped.bodies)
        if max(symbol_map) != total - 1:
            raise StaleSymbolMap(f"the symbol map names functions up to {max(symbol_map)}; the module has {total}")
    return {**symbol_map, **names}


def find_cxxfilt() -> str | None:
    for variable in EMSDK_ROOT_VARIABLES:
        root = os.environ.get(variable)
        for exe in (CXXFILT, CXXFILT + ".exe"):
            if root and (path := Path(root, "upstream", "bin", exe)).is_file():
                return str(path)
    return shutil.which(CXXFILT)


def demangle(names: dict[int, str], cxxfilt: str | None) -> dict[int, str]:
    """Names still mangled (`_Z...`) go through llvm-cxxfilt when there is one; the link demangles most already."""
    mangled = sorted({name for name in names.values() if name.startswith("_Z")})
    if not mangled or not cxxfilt:
        return names
    result = subprocess.run(
        [cxxfilt], input="\n".join(mangled) + "\n", capture_output=True, text=True, encoding="utf-8", check=False
    )
    plain = dict(zip(mangled, result.stdout.split("\n"), strict=False))
    return {index: plain.get(name) or name for index, name in names.items()}
