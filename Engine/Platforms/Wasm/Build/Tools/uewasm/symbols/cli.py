"""`uewasm symbols`: writes `<Game>.wasm.psym` after every link with crash symbols on (UBT's post-build step).

Without --debug-wasm (Shipping and Test keep no DWARF) the file has functions but no source lines.
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

from uewasm.lib import contract
from uewasm.lib.manifest import write_atomically
from uewasm.lib.wasm_binary import Module, parse_module
from uewasm.symbols.line_records import Lines, read_lines
from uewasm.symbols.names import demangle, find_cxxfilt, merge_names, read_symbol_map
from uewasm.symbols.psym import PsymInput, module_id, render_psym

EXIT = contract.load().exit_codes


def add_command(commands: argparse._SubParsersAction[argparse.ArgumentParser]) -> None:  # pyright: ignore[reportPrivateUsage]
    parser = commands.add_parser("symbols", help="write the crash backend's .psym for a linked .wasm")
    parser.add_argument("--wasm", required=True, type=Path, help="the shipped .wasm")
    parser.add_argument("--symbols", type=Path, help="the same link's <Game>.js.symbols")
    parser.add_argument("--debug-wasm", type=Path, help="the same link's debug .wasm, for source lines")
    parser.add_argument("-o", "--out", type=Path, help="the .psym to write (default: <wasm>.psym)")
    parser.set_defaults(run=run)


def run(args: argparse.Namespace) -> int:
    wasm: Path = args.wasm
    out: Path = args.out or wasm.with_name(wasm.name + ".psym")
    try:
        text, summary = build_psym(wasm, args.symbols, args.debug_wasm)
        write_atomically(out, text)
    except (OSError, ValueError, IndexError) as error:  # the error exit fails the build
        print(f"symbols: error: {error}", file=sys.stderr)
        return EXIT["error"]
    print(f"symbols: {summary} -> {out}")
    return EXIT["ok"]


def build_psym(wasm: Path, symbols: Path | None, debug_wasm: Path | None) -> tuple[str, str]:
    """The .psym text and a one-line summary."""
    shipped = parse_module(wasm.read_bytes())
    debug: Module | None = parse_module(debug_wasm.read_bytes()) if debug_wasm else None
    if symbols and not symbols.is_file():
        # A link whose extra arguments stopped em++ writing the map still gets names from a name section.
        print(f"symbols: warning: no symbol map {symbols}; naming functions from a name section", file=sys.stderr)
        symbols = None
    names = merge_names(debug, shipped, read_symbol_map(symbols) if symbols else {})
    lines = read_lines(debug, shipped) if debug else Lines()
    psym = PsymInput(
        module_name=wasm.name,
        memory64=shipped.memory64,
        module_id=module_id(shipped.data),
        imported_functions=shipped.imported_functions,
        bodies=shipped.bodies,
        names=demangle(names, find_cxxfilt()),
        lines=lines,
    )
    records = sum(len(r) for r in lines.by_function.values())
    summary = f"{len(shipped.bodies)} functions, {len(lines.files)} files, {records} line records"
    return render_psym(psym), summary
